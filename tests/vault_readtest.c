/*
 * Teste da leitura do driver (issue #3) com uma ESP falsa, sem precisar da placa.
 *
 * O teste cria um pseudo-terminal (pty), carrega o modulo apontando port= para o
 * lado escravo e faz o papel da ESP pelo lado mestre: manda lixo, pacotes em
 * pedacos, checksum errado ou silencio, e confere o que o read() devolve.
 *
 * Roda como root, dentro da VM do projeto ou em qualquer Linux com o modulo
 * compilado para o kernel em uso. Carrega e descarrega o modulo sozinho.
 *
 * Uso: vault_readtest <caminho do hw_vault.ko>
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "vault_protocol.h"

#define DEV "/dev/hw_vault"
#define SIZE ((int)sizeof(struct vault_packet))

static const char *ko;
static char slave_path[64];
static int master_fd = -1, pass, total;

static void check(const char *name, int ok, const char *detail) {
  total++;
  pass += ok != 0;
  printf("[%s] %s  (%s)\n", ok ? "OK " : "FALHA", name, detail);
  fflush(stdout);
}

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static void msleep(int ms) {
  usleep(ms * 1000);
}

/* Pacote valido com o payload todo preenchido com "fill". */
static void make_packet(struct vault_packet *p, uint8_t fill, int bad_crc) {
  build_packet(p, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  memset(p->payload, fill, sizeof(p->payload));
  p->checksum = vault_calc_checksum(p) ^ (bad_crc ? 1 : 0);
}

static void esp_send(const void *buf, size_t len) {
  if (write(master_fd, buf, len) != (ssize_t)len)
    perror("write no pty");
}

/* Le tudo o que o driver mandou para a ESP falsa ate agora (sem bloquear). */
static int esp_drain(uint8_t *buf, int size) {
  int have = 0, fl = fcntl(master_fd, F_GETFL);
  ssize_t r;
  fcntl(master_fd, F_SETFL, fl | O_NONBLOCK);
  while (have < size && (r = read(master_fd, buf + have, (size_t)(size - have))) > 0)
    have += (int)r;
  fcntl(master_fd, F_SETFL, fl);
  return have;
}

static void unload(void) {
  if (system("rmmod hw_vault 2>/dev/null")) {
    /* nao estava carregado */
  }
}

static int load(int timeout_ms) {
  char cmd[512];
  unload();
  snprintf(cmd, sizeof(cmd), "insmod %s port=%s timeout_ms=%d", ko, slave_path, timeout_ms);
  return system(cmd);
}

/* Le um pacote inteiro; devolve 0 ou o errno do primeiro read que falhar. */
static int read_packet(int fd, struct vault_packet *out, double *secs) {
  uint8_t *b = (uint8_t *)out;
  int have = 0;
  double t = now_s();
  while (have < SIZE) {
    ssize_t n = read(fd, b + have, (size_t)(SIZE - have));
    if (n <= 0) {
      if (secs)
        *secs = now_s() - t;
      return n < 0 ? errno : EIO;
    }
    have += (int)n;
  }
  if (secs)
    *secs = now_s() - t;
  return 0;
}

static const char *err_name(int e) {
  switch (e) {
  case 0:
    return "pacote lido";
  case EAGAIN:
    return "EAGAIN";
  case ETIMEDOUT:
    return "ETIMEDOUT";
  case EBADMSG:
    return "EBADMSG";
  case EINTR:
    return "EINTR";
  default:
    return strerror(e);
  }
}

static int same_packet(int err, const struct vault_packet *a, const struct vault_packet *b) {
  return err == 0 && memcmp(a, b, sizeof(*a)) == 0;
}

static int setup_pty(void) {
  struct termios t;
  int slave_fd;

  /* Na VM BusyBox o devpts nao vem montado. */
  mkdir("/dev/pts", 0755);
  mount("devpts", "/dev/pts", "devpts", 0, "ptmxmode=0666");

  master_fd = posix_openpt(O_RDWR | O_NOCTTY);
  if (master_fd < 0 || grantpt(master_fd) || unlockpt(master_fd))
    return -1;
  snprintf(slave_path, sizeof(slave_path), "%s", ptsname(master_fd));

  /* Deixa o escravo aberto e cru: o driver reconfigura ao abrir. */
  slave_fd = open(slave_path, O_RDWR | O_NOCTTY);
  if (slave_fd < 0)
    return -1;
  tcgetattr(slave_fd, &t);
  cfmakeraw(&t);
  tcsetattr(slave_fd, TCSANOW, &t);
  tcgetattr(master_fd, &t);
  cfmakeraw(&t);
  tcsetattr(master_fd, TCSANOW, &t);
  return 0;
}

static void on_alarm(int sig) {
  (void)sig;
}

int main(int argc, char **argv) {
  struct vault_packet p, q, got;
  struct sigaction sa;
  uint8_t buf[4096];
  char d[96];
  double secs;
  int fd, err, i;

  if (argc != 2) {
    fprintf(stderr, "uso: %s <caminho do hw_vault.ko>\n", argv[0]);
    return 2;
  }
  ko = argv[1];
  if (setup_pty() < 0) {
    perror("pty");
    return 1;
  }
  printf("ESP falsa em %s\n", slave_path);

  printf("\n-- montagem do pacote (timeout_ms=1000)\n");
  if (load(1000) != 0) {
    fprintf(stderr, "insmod falhou\n");
    return 1;
  }
  fd = open(DEV, O_RDWR);
  check("open /dev/hw_vault com a ESP falsa", fd >= 0, fd >= 0 ? slave_path : strerror(errno));
  if (fd < 0)
    return 1;
  {
    /* Ao abrir, o driver encerra qualquer sessao que tenha sobrado na ESP. */
    int n = esp_drain(buf, sizeof(buf));
    struct vault_packet *lp = (struct vault_packet *)buf;
    snprintf(d, sizeof(d), "%d bytes, cmd=%d", n, n >= SIZE ? lp->cmd : -1);
    check("open manda o logout (HANDSHAKE zerado) para a ESP",
          n == SIZE && lp->cmd == VAULT_CMD_HANDSHAKE && lp->payload[0] == 0, d);
  }

  make_packet(&p, 1, 0);
  esp_send("\x00\xff\x31\x54\x31lixo", 9); /* inclui um comeco falso do magic */
  esp_send(&p, sizeof(p));
  err = read_packet(fd, &got, NULL);
  check("lixo antes do magic e descartado", same_packet(err, &got, &p), err_name(err));

  make_packet(&p, 2, 0);
  for (i = 0; i < SIZE; i += 50) {
    esp_send((uint8_t *)&p + i, (size_t)(SIZE - i < 50 ? SIZE - i : 50));
    msleep(50);
  }
  err = read_packet(fd, &got, NULL);
  check("pacote chegando em pedacos e montado", same_packet(err, &got, &p), err_name(err));

  make_packet(&p, 3, 1);
  make_packet(&q, 4, 0);
  esp_send(&p, sizeof(p));
  esp_send(&q, sizeof(q));
  err = read_packet(fd, &got, NULL);
  check("checksum errado -> EBADMSG", err == EBADMSG, err_name(err));
  err = read_packet(fd, &got, NULL);
  check("pacote seguinte ao checksum errado chega certo", same_packet(err, &got, &q),
        err_name(err));

  make_packet(&p, 5, 0);
  esp_send(&p, sizeof(p));
  {
    ssize_t a = read(fd, buf, 100), b = read(fd, buf + 100, 100), c = read(fd, buf + 200, 100),
            e = read(fd, buf + 300, 100);
    snprintf(d, sizeof(d), "%zd+%zd+%zd+%zd bytes", a, b, c, e);
    check("read(100) x4 entrega o pacote sem perder bytes",
          a == 100 && b == 100 && c == 100 && e == SIZE - 300 && memcmp(buf, &p, sizeof(p)) == 0,
          d);
  }

  printf("\n-- ESP muda (timeout)\n");
  err = read_packet(fd, &got, &secs);
  snprintf(d, sizeof(d), "%s em %.2f s", err_name(err), secs);
  check("ESP em silencio -> ETIMEDOUT", err == ETIMEDOUT, d);
  check("timeout perto de timeout_ms=1000", secs >= 0.9 && secs <= 1.5, d);

  make_packet(&p, 6, 0);
  esp_send(&p, 100);
  err = read_packet(fd, &got, NULL);
  check("meio pacote e silencio -> ETIMEDOUT", err == ETIMEDOUT, err_name(err));
  make_packet(&p, 7, 0);
  esp_send(&p, sizeof(p));
  err = read_packet(fd, &got, NULL);
  check("o meio pacote nao se mistura com o proximo", same_packet(err, &got, &p), err_name(err));

  printf("\n-- resposta velha ao reabrir\n");
  make_packet(&p, 0xAA, 0);
  esp_send(&p, sizeof(p)); /* resposta que ninguem leu */
  msleep(100);
  close(fd);
  fd = open(DEV, O_RDWR);
  make_packet(&q, 0xBB, 0);
  esp_send(&q, sizeof(q));
  err = read_packet(fd, &got, NULL);
  check("ao reabrir, o driver descarta a resposta velha", same_packet(err, &got, &q),
        err == 0 && got.payload[0] == 0xAA ? "veio a resposta velha" : err_name(err));

  printf("\n-- write\n");
  esp_drain(buf, sizeof(buf)); /* descarta os logouts do open/close acima */
  make_packet(&p, 0, 0);
  {
    ssize_t n = write(fd, &p, sizeof(p));
    int have = 0;
    double end = now_s() + 1.0;
    int fl = fcntl(master_fd, F_GETFL);
    fcntl(master_fd, F_SETFL, fl | O_NONBLOCK);
    while (have < SIZE && now_s() < end) {
      ssize_t r = read(master_fd, buf + have, sizeof(buf) - (size_t)have);
      if (r > 0)
        have += (int)r;
      else
        msleep(10);
    }
    fcntl(master_fd, F_SETFL, fl);
    snprintf(d, sizeof(d), "write=%zd, ESP recebeu %d", n, have);
    check("write entrega os 346 bytes na ESP",
          n == SIZE && have == SIZE && memcmp(buf, &p, sizeof(p)) == 0, d);
  }
  close(fd);

  printf("\n-- sinal (timeout_ms=10000)\n");
  load(10000);
  fd = open(DEV, O_RDWR);
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_alarm; /* sem SA_RESTART: o read volta com EINTR */
  sigaction(SIGALRM, &sa, NULL);
  ualarm(300 * 1000, 0);
  err = read_packet(fd, &got, &secs);
  ualarm(0, 0);
  snprintf(d, sizeof(d), "%s em %.2f s", err_name(err), secs);
  check("sinal interrompe a leitura", err == EINTR && secs < 1.0, d);
  close(fd);

  printf("\n-- O_NONBLOCK\n");
  fd = open(DEV, O_RDWR | O_NONBLOCK);
  err = read_packet(fd, &got, &secs);
  snprintf(d, sizeof(d), "%s em %.3f s", err_name(err), secs);
  check("sem dados -> EAGAIN na hora", err == EAGAIN && secs < 0.1, d);
  make_packet(&p, 8, 0);
  esp_send(&p, 200);
  msleep(100);
  err = read_packet(fd, &got, NULL);
  check("meio pacote -> EAGAIN", err == EAGAIN, err_name(err));
  esp_send((uint8_t *)&p + 200, sizeof(p) - 200);
  msleep(100);
  err = read_packet(fd, &got, NULL);
  check("o resto chega e o pacote sai inteiro", same_packet(err, &got, &p), err_name(err));
  close(fd);

  unload();
  printf("\n%d/%d passaram\n", pass, total);
  return pass == total ? 0 : 1;
}
