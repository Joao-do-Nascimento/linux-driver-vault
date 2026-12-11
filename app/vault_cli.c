/**
 * vault_cli.c - cliente de linha de comando do cofre (issue #14).
 *
 * Fala com o driver por /dev/hw_vault usando open, ioctl, read e close, e le
 * as estatisticas em /proc/hw_vault. A senha nunca e recebida por argumento
 * (apareceria no ps): vem do terminal sem eco ou do stdin.
 *
 * Codigos de saida: 0 sucesso | 1 falha na operacao | 2 uso incorreto.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "vault_ioctl.h"
#include "vault_protocol.h"

#define VAULT_DEVICE "/dev/hw_vault"
#define VAULT_PROC "/proc/hw_vault"

#define EXIT_FAIL 1
#define EXIT_USAGE 2

static const char *prog = "vault_cli";

/* ------------------------------------------------------------------------ */
/* Utilitarios                                                              */
/* ------------------------------------------------------------------------ */

/* Zera memoria sem o compilador poder remover a escrita (dados sensiveis). */
static void secure_zero(void *ptr, size_t len) {
  volatile unsigned char *p = ptr;
  while (len--)
    *p++ = 0;
}

static void usage(FILE *out) {
  fprintf(out,
          "Uso: %s <comando> [argumentos]\n"
          "\n"
          "Comandos:\n"
          "  handshake                       autentica com a ESP e mostra o resultado\n"
          "  slot <n>                        seleciona o slot ativo (0 a %d)\n"
          "  set <servico> <usuario> [slot]  grava uma credencial (pede a senha)\n"
          "  get <slot>                      mostra a credencial do slot\n"
          "  rm <slot>                       remove a credencial do slot\n"
          "  clear [--yes]                   apaga todos os slots\n"
          "  status                          conexao, sessao e slots ocupados\n"
          "  stats                           estatisticas do driver (%s)\n"
          "\n"
          "A senha do 'set' e lida do terminal sem eco ou, fora de um terminal,\n"
          "da primeira linha do stdin. Dispositivo: $VAULT_DEVICE ou %s.\n",
          prog, VAULT_SLOTS - 1, VAULT_PROC, VAULT_DEVICE);
}

/* Explica o errno de uma operacao no cofre em termos do projeto. */
static const char *explain(int err) {
  switch (err) {
  case EBUSY:
    return "dispositivo ocupado por outro processo";
  case ENODEV:
    return "ESP ausente: a porta serial nao esta aberta";
  case ETIMEDOUT:
    return "a ESP nao respondeu a tempo";
  case EIO:
    return "falha de comunicacao com a ESP";
  case EBADMSG:
    return "pacote corrompido (checksum invalido)";
  case EACCES:
    return "autenticacao recusada pela ESP";
  case ENOENT:
    return "slot vazio";
  case ENOSPC:
    return "sem espaco no cofre";
  case EINVAL:
    return "argumento invalido";
  case ENOTTY:
    return "ioctl nao suportado pelo driver";
  case EFAULT:
    return "endereco invalido passado ao driver";
  default:
    return NULL;
  }
}

static void report(const char *op, int err) {
  const char *why = explain(err);
  if (why)
    fprintf(stderr, "%s: %s: %s (%s)\n", prog, op, why, strerror(err));
  else
    fprintf(stderr, "%s: %s: %s\n", prog, op, strerror(err));
}

/* Le o indice de slot e confere a faixa 0..VAULT_SLOTS-1. */
static int parse_slot(const char *text, uint8_t *slot) {
  char *end;
  long value;

  errno = 0;
  value = strtol(text, &end, 10);
  if (errno || end == text || *end != '\0' || value < 0 || value >= VAULT_SLOTS) {
    fprintf(stderr, "%s: slot invalido '%s' (use 0 a %d)\n", prog, text, VAULT_SLOTS - 1);
    return -1;
  }
  *slot = (uint8_t)value;
  return 0;
}

/* Imprime um campo de tamanho fixo que pode nao ter '\0' no final. */
static void print_field(const char *name, const char *value, size_t size) {
  printf("%-8s: %.*s\n", name, (int)strnlen(value, size), value);
}

/* ------------------------------------------------------------------------ */
/* Leitura da senha                                                         */
/* ------------------------------------------------------------------------ */

static struct termios saved_termios;
static volatile sig_atomic_t echo_disabled = 0;

static void restore_echo(void) {
  if (echo_disabled) {
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_termios);
    echo_disabled = 0;
  }
}

/* Ctrl+C no meio da senha nao pode deixar o terminal sem eco. */
static void on_signal(int sig) {
  restore_echo();
  signal(sig, SIG_DFL);
  raise(sig);
}

/*
 * Le uma linha para 'buf' sem o '\n'. Em um terminal, desliga o eco.
 * Retorna 0, ou -1 se a linha for vazia ou nao couber em 'size - 1' bytes.
 */
static int read_password(char *buf, size_t size) {
  int tty = isatty(STDIN_FILENO);
  size_t len;
  int ret = 0;

  if (tty) {
    struct termios noecho;

    if (tcgetattr(STDIN_FILENO, &saved_termios) < 0) {
      report("terminal", errno);
      return -1;
    }
    noecho = saved_termios;
    noecho.c_lflag &= ~(tcflag_t)ECHO;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    echo_disabled = 1;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &noecho);
    fprintf(stderr, "Senha: ");
  }

  if (!fgets(buf, (int)size, stdin)) {
    buf[0] = '\0';
    ret = -1;
  }

  if (tty) {
    restore_echo();
    fputc('\n', stderr);
  }

  if (ret < 0) {
    fprintf(stderr, "%s: nenhuma senha recebida\n", prog);
    return -1;
  }

  len = strlen(buf);
  if (len > 0 && buf[len - 1] == '\n') {
    buf[--len] = '\0';
  } else if (len == size - 1) {
    /* Linha maior que o buffer: descarta o resto para nao sobrar no stdin. */
    int c;
    while ((c = getchar()) != '\n' && c != EOF)
      ;
    secure_zero(buf, size);
    fprintf(stderr, "%s: senha maior que %zu caracteres\n", prog, size - 2);
    return -1;
  }

  if (len == 0) {
    fprintf(stderr, "%s: a senha nao pode ser vazia\n", prog);
    return -1;
  }
  return 0;
}

/* ------------------------------------------------------------------------ */
/* Operacoes no dispositivo                                                 */
/* ------------------------------------------------------------------------ */

static int open_device(void) {
  const char *path = getenv("VAULT_DEVICE");
  int fd;

  if (!path || path[0] == '\0')
    path = VAULT_DEVICE;

  fd = open(path, O_RDWR);
  if (fd < 0) {
    int err = errno;
    /*
     * O driver abre a porta serial dentro do open() e repassa o erro dela.
     * Se o /dev/hw_vault existe e e acessivel, o erro veio da porta da ESP.
     */
    int dev_ok = access(path, R_OK | W_OK) == 0;

    if ((err == ENOENT || err == ENODEV) && dev_ok)
      fprintf(stderr, "%s: porta serial da ESP nao encontrada: a placa esta conectada?\n", prog);
    else if (err == ENOENT)
      fprintf(stderr, "%s: %s nao existe: o modulo hw_vault esta carregado?\n", prog, path);
    else if (err == EACCES && dev_ok)
      fprintf(stderr,
              "%s: sem permissao na porta serial da ESP (o usuario esta no grupo dialout?)\n",
              prog);
    else if (err == EACCES)
      fprintf(stderr, "%s: sem permissao para abrir %s\n", prog, path);
    else
      report(path, err);
  }
  return fd;
}

/*
 * O CLI nao sabe se a ESP ja tem sessao aberta (ela continua entre aberturas
 * da porta e cai se a placa reiniciar). Por isso os comandos protegidos sempre
 * autenticam antes; um handshake novo tambem substitui a sessao anterior.
 */
static int do_handshake(int fd) {
  if (ioctl(fd, VAULT_IOC_HANDSHAKE) < 0) {
    report("handshake", errno);
    return -1;
  }
  return 0;
}

static int do_set_slot(int fd, uint8_t slot) {
  if (ioctl(fd, VAULT_IOC_SET_SLOT, &slot) < 0) {
    report("selecionar slot", errno);
    return -1;
  }
  return 0;
}

/* ------------------------------------------------------------------------ */
/* Validacao (antes de abrir o dispositivo e tocar na ESP)                 */
/* ------------------------------------------------------------------------ */

static int check_slot_arg(int argc, char **argv) {
  uint8_t slot;

  (void)argc;
  return parse_slot(argv[0], &slot);
}

static int check_set(int argc, char **argv) {
  uint8_t slot;

  if (strlen(argv[0]) >= VAULT_ENTRY_LABEL_SIZE) {
    fprintf(stderr, "%s: servico maior que %d caracteres\n", prog, VAULT_ENTRY_LABEL_SIZE - 1);
    return -1;
  }
  if (strlen(argv[1]) >= VAULT_ENTRY_USERNAME_SIZE) {
    fprintf(stderr, "%s: usuario maior que %d caracteres\n", prog, VAULT_ENTRY_USERNAME_SIZE - 1);
    return -1;
  }
  return argc == 3 ? parse_slot(argv[2], &slot) : 0;
}

/* ------------------------------------------------------------------------ */
/* Subcomandos (argumentos ja validados, fd aberto; retornam 0 ou -1)       */
/* ------------------------------------------------------------------------ */

static int cmd_handshake(int fd, int argc, char **argv) {
  (void)argc;
  (void)argv;
  if (do_handshake(fd) < 0)
    return -1;
  printf("Handshake concluido: sessao autenticada.\n");
  return 0;
}

static int cmd_slot(int fd, int argc, char **argv) {
  uint8_t slot;

  (void)argc;
  if (parse_slot(argv[0], &slot) < 0)
    return -1;
  if (do_handshake(fd) < 0 || do_set_slot(fd, slot) < 0)
    return -1;
  printf("Slot ativo: %u\n", slot);
  return 0;
}

static int cmd_set(int fd, int argc, char **argv) {
  struct vault_entry entry;
  char password[VAULT_ENTRY_PASSWORD_SIZE + 1];
  uint8_t slot = 0;
  int has_slot = argc == 3;
  int ret = -1;

  if (has_slot && parse_slot(argv[2], &slot) < 0)
    return -1;

  /* +1 no buffer: cabe a senha maxima (255) mais o '\n' e o '\0'. */
  if (read_password(password, sizeof(password)) < 0)
    goto out;

  memset(&entry, 0, sizeof(entry));
  build_entry(&entry, argv[0], argv[1], password);

  if (do_handshake(fd) < 0)
    goto out;
  if (has_slot && do_set_slot(fd, slot) < 0)
    goto out;

  if (ioctl(fd, VAULT_IOC_WRITE_ENTRY, &entry) < 0) {
    report("gravar", errno);
    goto out;
  }

  if (has_slot)
    printf("Credencial de '%s' gravada no slot %u.\n", argv[0], slot);
  else
    printf("Credencial de '%s' gravada no slot ativo.\n", argv[0]);
  ret = 0;

out:
  secure_zero(password, sizeof(password));
  secure_zero(&entry, sizeof(entry));
  return ret;
}

static int cmd_get(int fd, int argc, char **argv) {
  struct vault_read_req req;
  int ret = -1;

  (void)argc;
  memset(&req, 0, sizeof(req));
  if (parse_slot(argv[0], &req.slot) < 0)
    return -1;
  if (do_handshake(fd) < 0)
    return -1;

  if (ioctl(fd, VAULT_IOC_READ_ENTRY, &req) < 0) {
    report("ler", errno);
    goto out;
  }

  printf("slot    : %u\n", req.slot);
  print_field("servico", req.entry.label, sizeof(req.entry.label));
  print_field("usuario", req.entry.username, sizeof(req.entry.username));
  print_field("senha", req.entry.password, sizeof(req.entry.password));
  ret = 0;

out:
  secure_zero(&req, sizeof(req));
  return ret;
}

static int cmd_rm(int fd, int argc, char **argv) {
  uint8_t slot;

  (void)argc;
  if (parse_slot(argv[0], &slot) < 0)
    return -1;
  if (do_handshake(fd) < 0)
    return -1;
  if (ioctl(fd, VAULT_IOC_DELETE_SLOT, &slot) < 0) {
    report("remover", errno);
    return -1;
  }
  printf("Slot %u removido.\n", slot);
  return 0;
}

/* Pede confirmacao no terminal. Fora de um terminal, exige --yes. */
static int confirm_clear(int argc, char **argv) {
  char answer[8];

  if (argc == 1 && strcmp(argv[0], "--yes") == 0)
    return 0;
  if (argc != 0) {
    fprintf(stderr, "%s: argumento desconhecido '%s'\n", prog, argv[0]);
    return -1;
  }
  if (!isatty(STDIN_FILENO)) {
    fprintf(stderr, "%s: use 'clear --yes' fora de um terminal\n", prog);
    return -1;
  }

  fprintf(stderr, "Apagar todos os %d slots? [s/N] ", VAULT_SLOTS);
  if (!fgets(answer, sizeof(answer), stdin) || (answer[0] != 's' && answer[0] != 'S')) {
    fprintf(stderr, "Cancelado.\n");
    return -1;
  }
  return 0;
}

static int cmd_clear(int fd, int argc, char **argv) {
  (void)argc;
  (void)argv;
  if (do_handshake(fd) < 0)
    return -1;
  if (ioctl(fd, VAULT_IOC_CLEAR) < 0) {
    report("limpar", errno);
    return -1;
  }
  printf("Cofre limpo.\n");
  return 0;
}

static int cmd_status(int fd, int argc, char **argv) {
  struct vault_status st;
  int count = 0;
  int i;

  (void)argc;
  (void)argv;
  memset(&st, 0, sizeof(st));
  if (ioctl(fd, VAULT_IOC_STATUS, &st) < 0) {
    report("status", errno);
    return -1;
  }

  printf("conectado     : %s\n", st.connected ? "sim" : "nao");
  printf("autenticado   : %s\n", st.authenticated ? "sim" : "nao");
  printf("slot ativo    : %u\n", st.active_slot);
  printf("slots ocupados:");
  for (i = 0; i < VAULT_SLOTS; i++) {
    if (st.occupied_mask & (1U << i)) {
      printf(" %d", i);
      count++;
    }
  }
  printf("%s (%d de %d)\n", count ? "" : " nenhum", count, VAULT_SLOTS);
  return 0;
}

/* Nao usa o /dev: so copia o /proc/hw_vault para a saida. */
static int cmd_stats(void) {
  char buf[512];
  ssize_t n;
  int fd = open(VAULT_PROC, O_RDONLY);

  if (fd < 0) {
    if (errno == ENOENT)
      fprintf(stderr, "%s: %s nao existe: o modulo hw_vault esta carregado?\n", prog, VAULT_PROC);
    else
      report(VAULT_PROC, errno);
    return -1;
  }

  while ((n = read(fd, buf, sizeof(buf))) > 0) {
    if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n) {
      report("stdout", errno);
      close(fd);
      return -1;
    }
  }
  if (n < 0)
    report(VAULT_PROC, errno);
  close(fd);
  return n < 0 ? -1 : 0;
}

/* ------------------------------------------------------------------------ */
/* Tabela de comandos                                                       */
/* ------------------------------------------------------------------------ */

struct command {
  const char *name;
  int min_args;
  int max_args;
  int (*check)(int argc, char **argv); /* opcional, roda antes do open */
  int (*run)(int fd, int argc, char **argv);
};

static const struct command commands[] = {
    {"handshake", 0, 0, NULL, cmd_handshake}, {"slot", 1, 1, check_slot_arg, cmd_slot},
    {"set", 2, 3, check_set, cmd_set},        {"get", 1, 1, check_slot_arg, cmd_get},
    {"rm", 1, 1, check_slot_arg, cmd_rm},     {"clear", 0, 1, confirm_clear, cmd_clear},
    {"status", 0, 0, NULL, cmd_status},
};

int main(int argc, char **argv) {
  const struct command *cmd = NULL;
  int nargs;
  size_t i;
  int fd;
  int ret;

  if (argc < 2) {
    usage(stderr);
    return EXIT_USAGE;
  }
  if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 ||
      strcmp(argv[1], "help") == 0) {
    usage(stdout);
    return 0;
  }
  if (strcmp(argv[1], "stats") == 0) {
    if (argc != 2) {
      usage(stderr);
      return EXIT_USAGE;
    }
    return cmd_stats() < 0 ? EXIT_FAIL : 0;
  }

  for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
    if (strcmp(argv[1], commands[i].name) == 0) {
      cmd = &commands[i];
      break;
    }
  }
  if (!cmd) {
    fprintf(stderr, "%s: comando desconhecido '%s'\n\n", prog, argv[1]);
    usage(stderr);
    return EXIT_USAGE;
  }

  nargs = argc - 2;
  if (nargs < cmd->min_args || nargs > cmd->max_args) {
    fprintf(stderr, "%s: numero de argumentos errado para '%s'\n\n", prog, cmd->name);
    usage(stderr);
    return EXIT_USAGE;
  }

  /* So abre o dispositivo (e fala com a ESP) com argumentos validos. */
  if (cmd->check && cmd->check(nargs, argv + 2) < 0)
    return EXIT_FAIL;

  fd = open_device();
  if (fd < 0)
    return EXIT_FAIL;

  ret = cmd->run(fd, nargs, argv + 2);

  if (close(fd) < 0) {
    report("fechar", errno);
    ret = -1;
  }
  return ret < 0 ? EXIT_FAIL : 0;
}
