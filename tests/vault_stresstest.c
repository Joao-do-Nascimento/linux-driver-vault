/*
 * Teste de estresse concorrente para /dev/hw_vault e /proc/hw_vault (issue #5).
 *
 * Cria uma ESP falsa em um pty (nao exige placa fisica), carrega o modulo
 * apontando para ela e dispara multiplas threads simultaneas executando:
 *
 *   - Fase 1 (open exclusivo): 4 threads disputando open()/close() em paralelo,
 *     verificando que nunca ha dois descritores abertos ao mesmo tempo (-EBUSY).
 *   - Fase 2 (I/O + /proc concorrentes): threads chamando read(), write(),
 *     ioctl() no mesmo descritor enquanto outra thread le e configura
 *     /proc/hw_vault (slot, timeout_ms, reset).
 *
 * Uso (na VM, como root):
 *   ./vault_stresstest <caminho-do-hw_vault.ko>                   (ESP falsa)
 *   ./vault_stresstest <caminho-do-hw_vault.ko> --real [ttyUSB0]  (ESP real)
 */
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

#include "vault_ioctl.h"
#include "vault_protocol.h"

#define DEV_PATH "/dev/hw_vault"
#define PROC_PATH "/proc/hw_vault"

#define OPEN_THREADS 4
#define OPEN_ITERS 40
#define IO_ITERS 100

static atomic_int g_stop = 0;
static atomic_int g_open_now = 0;
static atomic_int g_double_open = 0;
static atomic_int g_open_ok = 0;
static atomic_int g_open_ebusy = 0;
static atomic_int g_open_other_err = 0;

static atomic_int g_io_errors = 0;
static atomic_int g_proc_errors = 0;
static atomic_int g_status_ok = 0;

struct fake_esp_ctx {
  int master_fd;
};

static int load_module(const char *ko, const char *params) {
  int fd = open(ko, O_RDONLY);
  int ret;

  if (fd < 0)
    return -1;
  ret = (int)syscall(SYS_finit_module, fd, params, 0);
  close(fd);
  return ret;
}

static int unload_module(void) {
  return (int)syscall(SYS_delete_module, "hw_vault", O_NONBLOCK);
}

/* Thread que responde pacotes VAULT_CMD_HANDSHAKE e VAULT_CMD_STATUS no pty. */
static void *fake_esp_loop(void *arg) {
  struct fake_esp_ctx *ctx = arg;
  uint8_t buf[sizeof(struct vault_packet)];
  size_t have = 0;

  while (!atomic_load(&g_stop)) {
    ssize_t n = read(ctx->master_fd, buf + have, sizeof(buf) - have);
    if (n > 0) {
      have += (size_t)n;
      if (have == sizeof(struct vault_packet)) {
        struct vault_packet req, resp;

        memcpy(&req, buf, sizeof(req));
        have = 0;
        if (req.magic == VAULT_MAGIC) {
          build_packet(&resp, (enum VAULT_COMMAND)req.cmd, VAULT_OK, req.slot, NULL);
          if (write(ctx->master_fd, &resp, sizeof(resp)) < 0)
            break;
        }
      }
    } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
      break;
    } else {
      usleep(1000);
    }
  }
  return NULL;
}

static int g_open_iters = OPEN_ITERS;

/* Fase 1: varias threads disputando abertura exclusiva de /dev/hw_vault. */
static void *open_race_worker(void *arg) {
  (void)arg;
  for (int i = 0; i < g_open_iters; i++) {
    int fd = open(DEV_PATH, O_RDWR | O_NONBLOCK);
    if (fd >= 0) {
      int cur = atomic_fetch_add(&g_open_now, 1) + 1;
      if (cur > 1)
        atomic_fetch_add(&g_double_open, 1);
      atomic_fetch_add(&g_open_ok, 1);
      usleep(1000);
      atomic_fetch_sub(&g_open_now, 1);
      close(fd);
    } else if (errno == EBUSY) {
      atomic_fetch_add(&g_open_ebusy, 1);
    } else {
      atomic_fetch_add(&g_open_other_err, 1);
    }
  }
  return NULL;
}

/* Fase 2a: read(), write() e ioctl() concorrentes no mesmo fd. */
static void *io_worker(void *arg) {
  int fd = *(int *)arg;
  uint8_t rbuf[64];
  struct vault_status st;
  uint8_t bad_slot = VAULT_SLOTS + 4;

  for (int i = 0; i < IO_ITERS; i++) {
    /* Leitura nao-bloqueante: deve retornar bytes ou EAGAIN/ETIMEDOUT/EIO. */
    ssize_t rn = read(fd, rbuf, sizeof(rbuf));
    if (rn < 0 && errno != EAGAIN && errno != ETIMEDOUT && errno != EBADMSG && errno != EINTR &&
        errno != EIO) {
      atomic_fetch_add(&g_io_errors, 1);
    }

    /* Escrita de tamanho invalido deve ser barrada com EINVAL. */
    if (write(fd, rbuf, 12) >= 0 || errno != EINVAL)
      atomic_fetch_add(&g_io_errors, 1);

    /* ioctl invalido deve retornar ENOTTY. */
    if (ioctl(fd, _IO(0xAA, 1)) >= 0 || errno != ENOTTY)
      atomic_fetch_add(&g_io_errors, 1);

    /* SET_SLOT fora do limite deve retornar EINVAL. */
    if (ioctl(fd, VAULT_IOC_SET_SLOT, &bad_slot) >= 0 || errno != EINVAL)
      atomic_fetch_add(&g_io_errors, 1);

    /* STATUS concorrente com /proc. */
    memset(&st, 0, sizeof(st));
    if (ioctl(fd, VAULT_IOC_STATUS, &st) == 0) {
      atomic_fetch_add(&g_status_ok, 1);
      if (st.active_slot >= VAULT_SLOTS)
        atomic_fetch_add(&g_io_errors, 1);
    }
  }
  return NULL;
}

/* Fase 2b: leitura e configuracao concorrente em /proc/hw_vault. */
static void *proc_worker(void *arg) {
  (void)arg;
  char buf[1024];
  char cmd[32];

  for (int i = 0; i < IO_ITERS; i++) {
    int pfd = open(PROC_PATH, O_RDONLY);
    if (pfd < 0) {
      atomic_fetch_add(&g_proc_errors, 1);
      continue;
    }
    while (read(pfd, buf, sizeof(buf)) > 0)
      ;
    close(pfd);

    pfd = open(PROC_PATH, O_WRONLY);
    if (pfd < 0) {
      atomic_fetch_add(&g_proc_errors, 1);
      continue;
    }
    if (i % 3 == 0) {
      snprintf(cmd, sizeof(cmd), "slot=%d\n", i % VAULT_SLOTS);
    } else if (i % 3 == 1) {
      snprintf(cmd, sizeof(cmd), "timeout_ms=%d\n", 200 + (i % 5) * 100);
    } else {
      snprintf(cmd, sizeof(cmd), "reset\n");
    }
    if (write(pfd, cmd, strlen(cmd)) < 0)
      atomic_fetch_add(&g_proc_errors, 1);
    close(pfd);
  }
  return NULL;
}

int main(int argc, char **argv) {
  const char *ko = argc > 1 ? argv[1] : "/mnt/driver-vault/driver/build/hw_vault.ko";
  bool use_real = argc > 2 && strcmp(argv[2], "--real") == 0;
  const char *real_port = argc > 3 ? argv[3] : "/dev/ttyUSB0";
  int master_fd = -1, slave_fd = -1, flags, ret = 1;
  char slave_name[128];
  char params[256];
  pthread_t esp_tid, open_tids[OPEN_THREADS], io_tids[2], proc_tid;
  struct fake_esp_ctx ctx;
  struct termios t;
  bool mod_loaded = false, esp_thread = false;
  int shared_fd = -1;

  (void)unload_module();

  if (use_real) {
    g_open_iters = 20;
    snprintf(params, sizeof(params), "port=%s timeout_ms=2000", real_port);
    printf("== Modo ESP real (%s)\n", real_port);
  } else {
    /* Na VM BusyBox o devpts nao vem montado. */
    mkdir("/dev/pts", 0755);
    mount("devpts", "/dev/pts", "devpts", 0, "ptmxmode=0666");

    master_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (master_fd < 0 || grantpt(master_fd) < 0 || unlockpt(master_fd) < 0 ||
        ptsname_r(master_fd, slave_name, sizeof(slave_name)) != 0) {
      perror("pty");
      return 1;
    }
    /* Mantem o escravo aberto em modo raw para o pty nao enviar EIO ao fechar. */
    slave_fd = open(slave_name, O_RDWR | O_NOCTTY);
    if (slave_fd < 0) {
      perror("open slave pty");
      close(master_fd);
      return 1;
    }
    if (tcgetattr(slave_fd, &t) == 0) {
      cfmakeraw(&t);
      tcsetattr(slave_fd, TCSANOW, &t);
    }
    flags = fcntl(master_fd, F_GETFL, 0);
    fcntl(master_fd, F_SETFL, flags | O_NONBLOCK);
    snprintf(params, sizeof(params), "port=%s timeout_ms=250", slave_name);
    printf("== Modo ESP falsa (%s)\n", slave_name);
  }

  if (load_module(ko, params) < 0) {
    perror("finit_module");
    if (slave_fd >= 0)
      close(slave_fd);
    if (master_fd >= 0)
      close(master_fd);
    return 1;
  }
  mod_loaded = true;

  if (!use_real) {
    ctx.master_fd = master_fd;
    pthread_create(&esp_tid, NULL, fake_esp_loop, &ctx);
    esp_thread = true;
  }

  printf("-- Fase 1: corrida de open()/close() com %d threads x %d iteracoes\n", OPEN_THREADS,
         g_open_iters);
  for (int i = 0; i < OPEN_THREADS; i++)
    pthread_create(&open_tids[i], NULL, open_race_worker, NULL);
  for (int i = 0; i < OPEN_THREADS; i++)
    pthread_join(open_tids[i], NULL);

  printf("   ok=%d ebusy=%d outros_erros=%d aberturas_simultaneas=%d\n", atomic_load(&g_open_ok),
         atomic_load(&g_open_ebusy), atomic_load(&g_open_other_err), atomic_load(&g_double_open));

  if (atomic_load(&g_double_open) != 0 || atomic_load(&g_open_other_err) != 0 ||
      atomic_load(&g_open_ok) == 0) {
    printf("[FALHA] exclusividade de open() violada ou erro inesperado\n");
    goto cleanup;
  }
  printf("[OK ] exclusividade de open() mantida (-EBUSY)\n");

  printf("-- Fase 2: read/write/ioctl + /proc/hw_vault concorrentes\n");
  shared_fd = open(DEV_PATH, O_RDWR | O_NONBLOCK);
  if (shared_fd < 0) {
    perror("open shared_fd");
    goto cleanup;
  }

  for (int i = 0; i < 2; i++)
    pthread_create(&io_tids[i], NULL, io_worker, &shared_fd);
  pthread_create(&proc_tid, NULL, proc_worker, NULL);

  for (int i = 0; i < 2; i++)
    pthread_join(io_tids[i], NULL);
  pthread_join(proc_tid, NULL);

  close(shared_fd);
  shared_fd = -1;

  printf("   status_ok=%d io_errors=%d proc_errors=%d\n", atomic_load(&g_status_ok),
         atomic_load(&g_io_errors), atomic_load(&g_proc_errors));
  if (atomic_load(&g_io_errors) != 0 || atomic_load(&g_proc_errors) != 0) {
    printf("[FALHA] erros detectados no estresse concorrente\n");
    goto cleanup;
  }
  printf("[OK ] read/write/ioctl e /proc/hw_vault sob concorrencia sem erros\n");

  /* Garante que already_open nao ficou travado apos o estresse. */
  shared_fd = open(DEV_PATH, O_RDWR | O_NONBLOCK);
  if (shared_fd < 0) {
    printf("[FALHA] /dev/hw_vault ficou travado apos o teste (%s)\n", strerror(errno));
    goto cleanup;
  }
  close(shared_fd);
  shared_fd = -1;
  printf("[OK ] /dev/hw_vault reaberto normalmente apos o estresse\n");
  ret = 0;

cleanup:
  if (shared_fd >= 0)
    close(shared_fd);
  atomic_store(&g_stop, 1);
  if (esp_thread)
    pthread_join(esp_tid, NULL);
  if (mod_loaded)
    unload_module();
  if (slave_fd >= 0)
    close(slave_fd);
  if (master_fd >= 0)
    close(master_fd);
  return ret;
}
