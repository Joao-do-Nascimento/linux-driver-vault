/*
 * Teste do driver com a ESP de verdade, via /dev/hw_vault (write/read de pacotes).
 *
 * Roda dentro da VM do projeto (BusyBox, sem Python), como root, com o modulo
 * carregado e a placa em /dev/ttyUSB0. O firmware precisa estar com o segredo de
 * exemplo (include/vault_secret.example.h) e o cofre vazio: o teste aborta se
 * houver dados, para nao apagar nada.
 *
 * Uso: vault_fulltest [tty da ESP, padrao /dev/ttyUSB0]
 *
 * Saida: uma linha por caso, [OK ], [FALHA] ou [PEND] (falha conhecida que
 * depende de uma issue aberta). Sai com 0 se nao houver [FALHA].
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "vault_ioctl.h"
#include "vault_protocol.h"

#define SECRET "troque-este-segredo"

/* ---------------- SHA-256 / HMAC (FIPS 180-4, RFC 2104) ---------------- */
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256(const uint8_t *msg, size_t len, uint8_t out[32]) {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  uint8_t block[128];
  size_t total = len + 9, nblocks = (total + 63) / 64, b, i;
  uint64_t bits = (uint64_t)len * 8;

  for (b = 0; b < nblocks; b++) {
    uint32_t w[64], a, bb, c, d, e, f, g, hh;
    for (i = 0; i < 64; i++) {
      size_t pos = b * 64 + i;
      if (pos < len)
        block[i] = msg[pos];
      else if (pos == len)
        block[i] = 0x80;
      else if (pos >= nblocks * 64 - 8)
        block[i] = (uint8_t)(bits >> (8 * (nblocks * 64 - 1 - pos)));
      else
        block[i] = 0;
    }
    for (i = 0; i < 16; i++)
      w[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 |
             (uint32_t)block[4 * i + 2] << 8 | block[4 * i + 3];
    for (i = 16; i < 64; i++) {
      uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (i = 0; i < 64; i++) {
      uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
      hh = g, g = f, f = e, e = d + t1, d = c, c = bb, bb = a, a = t1 + t2;
    }
    h[0] += a, h[1] += bb, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
  }
  for (i = 0; i < 8; i++) {
    out[4 * i] = (uint8_t)(h[i] >> 24);
    out[4 * i + 1] = (uint8_t)(h[i] >> 16);
    out[4 * i + 2] = (uint8_t)(h[i] >> 8);
    out[4 * i + 3] = (uint8_t)h[i];
  }
}

static void hmac_sha256(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen,
                        uint8_t out[32]) {
  uint8_t k[64] = {0}, buf[64 + 64], inner[32];
  size_t i;
  memcpy(k, key, klen); /* segredo < 64 bytes */
  for (i = 0; i < 64; i++)
    buf[i] = k[i] ^ 0x36;
  memcpy(buf + 64, msg, mlen);
  sha256(buf, 64 + mlen, inner);
  for (i = 0; i < 64; i++)
    buf[i] = k[i] ^ 0x5c;
  memcpy(buf + 64, inner, 32);
  sha256(buf, 64 + 32, out);
}

/* ------------------------------ E/S ----------------------------------- */
static int pass, pend, total;

static void check(const char *name, int ok, const char *detail) {
  total++;
  pass += ok != 0;
  printf("[%s] %s  (%s)\n", ok ? "OK " : "FALHA", name, detail);
  fflush(stdout);
}

/* Caso que ainda falha por uma issue aberta: aparece, mas nao reprova o teste.
 * Sem uso no momento; fica para a proxima pendencia. */
__attribute__((unused)) static void pending(const char *name, int ok, const char *detail,
                                            const char *issue) {
  total++;
  if (ok) {
    pass++;
    printf("[OK ] %s  (%s)\n", name, detail);
  } else {
    pend++;
    printf("[PEND] %s  (%s; aguarda %s)\n", name, detail, issue);
  }
  fflush(stdout);
}

static void on_alarm(int sig) {
  (void)sig;
}

static ssize_t read_timeout(int fd, void *buf, size_t len, unsigned ms) {
  ssize_t n;
  ualarm(ms * 1000, 0);
  n = read(fd, buf, len);
  ualarm(0, 0);
  return n;
}

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

/* O driver ja descarta o que estava parado na serial ao abrir. */
static int open_vault(void) {
  return open("/dev/hw_vault", O_RDWR);
}

/*
 * Reinicia a ESP pelo pino EN, como o esptool faz no "hard reset": na DevKit,
 * RTS ligado com DTR desligado puxa o EN para baixo. So abrir e fechar a serial
 * nao reinicia a placa (os dois sinais sobem e descem juntos).
 */
static int esp_reset(const char *tty) {
  int fd = open(tty, O_RDWR | O_NOCTTY | O_NONBLOCK), rts = TIOCM_RTS, dtr = TIOCM_DTR;
  if (fd < 0)
    return -1;
  ioctl(fd, TIOCMBIC, &dtr);
  ioctl(fd, TIOCMBIS, &rts);
  usleep(100 * 1000);
  ioctl(fd, TIOCMBIC, &rts);
  close(fd);
  sleep(2); /* boot do firmware */
  return 0;
}

static int recv_packet(int fd, struct vault_packet *out) {
  static unsigned char buf[4096];
  size_t have = 0, i;
  uint32_t m = VAULT_MAGIC;
  double end = now_s() + 3.0;

  while (now_s() < end) {
    ssize_t n = read_timeout(fd, buf + have, sizeof(buf) - have, 100);
    if (n > 0)
      have += (size_t)n;
    for (i = 0; i + sizeof(*out) <= have; i++) {
      if (memcmp(buf + i, &m, 4) == 0) {
        memcpy(out, buf + i, sizeof(*out));
        return out->checksum == vault_calc_checksum(out) ? 0 : -2;
      }
    }
  }
  return -1;
}

/* Envia e recebe; devolve o status da ESP ou -1 (sem resposta) / -2 (crc). */
static int tx(int fd, uint8_t cmd, uint8_t slot, const void *payload, size_t len,
              struct vault_packet *resp) {
  struct vault_packet p;
  int rc;
  clear_packet(&p);
  p.magic = VAULT_MAGIC;
  p.cmd = cmd;
  p.slot = slot;
  if (payload)
    memcpy(p.payload, payload, len);
  p.checksum = vault_calc_checksum(&p);
  if (write(fd, &p, sizeof(p)) != (ssize_t)sizeof(p))
    return -3;
  rc = recv_packet(fd, resp);
  return rc < 0 ? rc : resp->status;
}

static const char *st(int rc) {
  static const char *names[] = {"OK",       "ERR_AUTH",     "ERR_SLOT",   "ERR_EMPTY",
                                "ERR_FULL", "ERR_CHECKSUM", "ERR_INVALID"};
  if (rc == -1)
    return "sem resposta";
  if (rc == -2)
    return "crc da resposta invalido";
  if (rc < 0)
    return "write falhou";
  return rc <= 6 ? names[rc] : "?";
}

static uint16_t get_mask(int fd) {
  struct vault_packet r;
  uint16_t m = 0xFFFF;
  if (tx(fd, VAULT_CMD_STATUS, 0, NULL, 0, &r) == VAULT_OK)
    memcpy(&m, r.payload, 2);
  return m;
}

static const char *mask_str(uint16_t m) {
  static char s[64];
  int i, n = 0;
  s[0] = 0;
  for (i = 0; i < 16; i++)
    if (m >> i & 1)
      n += snprintf(s + n, sizeof(s) - (size_t)n, "%s%d", n ? "," : "", i);
  if (!n)
    snprintf(s, sizeof(s), "vazio");
  return s;
}

static int authenticate(int fd) {
  struct vault_packet r;
  uint8_t mac[32];
  if (tx(fd, VAULT_CMD_HANDSHAKE, 0, NULL, 0, &r) != VAULT_OK)
    return -1;
  hmac_sha256((const uint8_t *)SECRET, strlen(SECRET), r.payload, 16, mac);
  return tx(fd, VAULT_CMD_HANDSHAKE, 0, mac, sizeof(mac), &r);
}

static void make_entry(struct vault_entry *e, const char *label, const char *pass_) {
  memset(e, 0, sizeof(*e));
  build_entry(e, (char *)label, "walancy", (char *)pass_);
}

static void expect_einval(int fd, const char *name, const void *p, size_t len) {
  ssize_t n = write(fd, p, len);
  check(name, n < 0 && errno == EINVAL, n < 0 ? strerror(errno) : "write aceitou");
}

int main(int argc, char **argv) {
  const char *esp_tty = argc > 1 ? argv[1] : "/dev/ttyUSB0";
  struct sigaction sa;
  struct vault_packet p, r;
  struct vault_entry e, e14;
  uint8_t junk[32];
  int fd, fd2, rc;
  uint16_t m;
  char d[96];

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_alarm;
  sigaction(SIGALRM, &sa, NULL);

  /* Autoteste do HMAC (RFC 4231, caso 2). */
  {
    uint8_t mac[32];
    static const uint8_t want[4] = {0x5b, 0xdc, 0xc1, 0x46};
    hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28,
                mac);
    check("HMAC-SHA256 local confere com RFC 4231", memcmp(mac, want, 4) == 0, "caso 2");
  }

  /* Comeca de uma placa limpa, mesmo que algo tenha dado errado antes. */
  /* VAULT_SKIP_RESET=1 pula este reset, para conferir se quem usou a placa antes
   * deixou a sessao fechada. */
  if (!getenv("VAULT_SKIP_RESET")) {
    rc = esp_reset(esp_tty);
    check("reiniciar a ESP pelo EN antes de comecar", rc == 0, rc == 0 ? esp_tty : strerror(errno));
  }

  printf("\n-- abertura\n");
  fd = open_vault();
  check("open /dev/hw_vault", fd >= 0, fd >= 0 ? "ok" : strerror(errno));
  if (fd < 0)
    return 1;
  fd2 = open("/dev/hw_vault", O_RDWR);
  check("segundo open -> EBUSY", fd2 < 0 && errno == EBUSY, fd2 < 0 ? strerror(errno) : "abriu");

  printf("\n-- validacoes do write no driver\n");
  build_packet(&p, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  expect_einval(fd, "tamanho errado -> EINVAL", &p, 10);
  p.checksum ^= 0xFFFF;
  expect_einval(fd, "checksum errado -> EINVAL", &p, sizeof(p));
  build_packet(&p, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  p.magic = 0x12345678;
  p.checksum = vault_calc_checksum(&p);
  expect_einval(fd, "magic errado -> EINVAL", &p, sizeof(p));
  build_packet(&p, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  p.slot = 20;
  p.checksum = vault_calc_checksum(&p);
  expect_einval(fd, "slot 20 -> EINVAL", &p, sizeof(p));
  build_packet(&p, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  p.cmd = 9;
  p.checksum = vault_calc_checksum(&p);
  expect_einval(fd, "cmd 9 -> EINVAL", &p, sizeof(p));

  printf("\n-- status e autenticacao\n");
  m = get_mask(fd);
  check("STATUS responde", m != 0xFFFF, mask_str(m));
  if (m != 0) {
    printf("cofre nao esta vazio (%s): abortando para nao apagar dados\n", mask_str(m));
    return 1;
  }
  rc = tx(fd, VAULT_CMD_READ, 0, NULL, 0, &r);
  check("READ sem handshake -> ERR_AUTH", rc == VAULT_ERR_AUTH, st(rc));
  rc = tx(fd, VAULT_CMD_SET_SLOT, 3, NULL, 0, &r);
  check("SET_SLOT sem handshake -> ERR_AUTH", rc == VAULT_ERR_AUTH, st(rc));
  memset(junk, 1, sizeof(junk));
  rc = tx(fd, VAULT_CMD_HANDSHAKE, 0, junk, sizeof(junk), &r);
  check("resposta sem desafio pendente -> ERR_AUTH", rc == VAULT_ERR_AUTH, st(rc));
  rc = tx(fd, VAULT_CMD_HANDSHAKE, 0, NULL, 0, &r);
  check("HANDSHAKE passo 1 devolve nonce", rc == VAULT_OK, st(rc));
  rc = tx(fd, VAULT_CMD_HANDSHAKE, 0, junk, sizeof(junk), &r);
  check("HMAC errado -> ERR_AUTH", rc == VAULT_ERR_AUTH, st(rc));
  rc = authenticate(fd);
  check("HMAC certo -> OK (sessao autenticada)", rc == VAULT_OK, st(rc));

  printf("\n-- operacoes\n");
  rc = tx(fd, VAULT_CMD_SET_SLOT, 3, NULL, 0, &r);
  check("SET_SLOT 3", rc == VAULT_OK && r.slot == 3, st(rc));
  rc = tx(fd, VAULT_CMD_SET_SLOT, 16, NULL, 0, &r);
  check("SET_SLOT 16 barrado pelo driver", rc == -3 && errno == EINVAL, strerror(errno));
  make_entry(&e, "github", "senha-0");
  tx(fd, VAULT_CMD_WRITE, 0, &e, sizeof(e), &r);
  make_entry(&e, "email", "senha-5");
  rc = tx(fd, VAULT_CMD_WRITE, 5, &e, sizeof(e), &r);
  check("WRITE slot 5", rc == VAULT_OK, st(rc));
  make_entry(&e, "banco", "senha-9");
  tx(fd, VAULT_CMD_WRITE, 9, &e, sizeof(e), &r);
  m = get_mask(fd);
  check("ocupacao depois de gravar 0, 5 e 9", m == ((1 << 0) | (1 << 5) | (1 << 9)), mask_str(m));
  make_entry(&e, "email", "senha-5");
  rc = tx(fd, VAULT_CMD_READ, 5, NULL, 0, &r);
  check("READ slot 5 devolve exatamente o gravado",
        rc == VAULT_OK && memcmp(r.payload, &e, sizeof(e)) == 0, st(rc));
  make_entry(&e, "email-novo", "senha-5b");
  tx(fd, VAULT_CMD_WRITE, 5, &e, sizeof(e), &r);
  rc = tx(fd, VAULT_CMD_READ, 5, NULL, 0, &r);
  check("WRITE sobrescreve o slot", rc == VAULT_OK && memcmp(r.payload, &e, sizeof(e)) == 0,
        st(rc));
  {
    struct vault_entry big;
    memset(&big, 'x', sizeof(big));
    big.label[39] = big.username[39] = big.password[255] = 0;
    rc = tx(fd, VAULT_CMD_WRITE, 1, &big, sizeof(big), &r);
    tx(fd, VAULT_CMD_READ, 1, NULL, 0, &r);
    check("campos no tamanho maximo (39/39/255)",
          rc == VAULT_OK && memcmp(r.payload, &big, sizeof(big)) == 0, st(rc));
    tx(fd, VAULT_CMD_DELETE, 1, NULL, 0, &r);
  }
  rc = tx(fd, VAULT_CMD_DELETE, 5, NULL, 0, &r);
  m = get_mask(fd);
  snprintf(d, sizeof(d), "%s; ocupacao %s", st(rc), mask_str(m));
  check("DELETE 5 atualiza a ocupacao", rc == VAULT_OK && m == ((1 << 0) | (1 << 9)), d);
  rc = tx(fd, VAULT_CMD_DELETE, 5, NULL, 0, &r);
  check("DELETE de slot vazio -> ERR_EMPTY", rc == VAULT_ERR_EMPTY, st(rc));
  rc = tx(fd, VAULT_CMD_READ, 5, NULL, 0, &r);
  check("READ de slot vazio -> ERR_EMPTY", rc == VAULT_ERR_EMPTY, st(rc));

  printf("\n-- sessao\n");
  tx(fd, VAULT_CMD_HANDSHAKE, 0, NULL, 0, &r);
  rc = tx(fd, VAULT_CMD_READ, 0, NULL, 0, &r);
  check("novo HANDSHAKE derruba a sessao", rc == VAULT_ERR_AUTH, st(rc));

  authenticate(fd);
  make_entry(&e14, "persistencia", "sobrevive-ao-reset");
  tx(fd, VAULT_CMD_WRITE, 14, &e14, sizeof(e14), &r);
  close(fd);
  fd = open_vault();
  rc = tx(fd, VAULT_CMD_READ, 14, NULL, 0, &r);
  check("fechar e reabrir derruba a sessao", rc == VAULT_ERR_AUTH, st(rc));
  close(fd);

  printf("\n-- persistencia (reinicio pelo pino EN)\n");
  rc = esp_reset(esp_tty);
  check("reiniciar a ESP pelo EN", rc == 0, rc == 0 ? esp_tty : strerror(errno));
  fd = open_vault();
  m = get_mask(fd);
  check("ocupacao preservada depois do reset", m == ((1 << 0) | (1 << 9) | (1 << 14)), mask_str(m));
  rc = tx(fd, VAULT_CMD_READ, 14, NULL, 0, &r);
  check("sessao zerada depois do reset", rc == VAULT_ERR_AUTH, st(rc));
  authenticate(fd);
  rc = tx(fd, VAULT_CMD_READ, 14, NULL, 0, &r);
  check("slot 14 lido igual depois do reset",
        rc == VAULT_OK && memcmp(r.payload, &e14, sizeof(e14)) == 0, st(rc));

  printf("\n-- limpar\n");
  rc = tx(fd, VAULT_CMD_CLEAR, 0, NULL, 0, &r);
  m = get_mask(fd);
  snprintf(d, sizeof(d), "%s; ocupacao %s", st(rc), mask_str(m));
  check("CLEAR esvazia o cofre", rc == VAULT_OK && m == 0, d);
  rc = tx(fd, VAULT_CMD_READ, 0, NULL, 0, &r);
  check("READ depois do CLEAR -> ERR_EMPTY", rc == VAULT_ERR_EMPTY, st(rc));

  printf("\n-- ioctl\n");
  {
    struct vault_read_req rq;
    struct vault_status vs;
    uint8_t sl;
    int r;

    r = ioctl(fd, _IO(VAULT_IOC_MAGIC, 99));
    check("ioctl com numero inexistente -> ENOTTY", r < 0 && errno == ENOTTY,
          r < 0 ? strerror(errno) : "aceitou");
    r = ioctl(fd, _IO('x', 1));
    check("ioctl de outro driver (magic errado) -> ENOTTY", r < 0 && errno == ENOTTY,
          r < 0 ? strerror(errno) : "aceitou");

    /* O login acima foi por write/read: o driver so libera ioctl depois do
     * VAULT_IOC_HANDSHAKE. */
    memset(&rq, 0, sizeof(rq));
    r = ioctl(fd, VAULT_IOC_READ_ENTRY, &rq);
    check("READ_ENTRY antes do VAULT_IOC_HANDSHAKE -> EACCES", r < 0 && errno == EACCES,
          r < 0 ? strerror(errno) : "aceitou");

    r = ioctl(fd, VAULT_IOC_HANDSHAKE);
    check("VAULT_IOC_HANDSHAKE", r == 0, r == 0 ? "ok" : strerror(errno));

    sl = 16;
    r = ioctl(fd, VAULT_IOC_SET_SLOT, &sl);
    check("SET_SLOT 16 por ioctl -> EINVAL", r < 0 && errno == EINVAL,
          r < 0 ? strerror(errno) : "aceitou");
    r = ioctl(fd, VAULT_IOC_READ_ENTRY, NULL);
    check("READ_ENTRY com ponteiro invalido -> EFAULT", r < 0 && errno == EFAULT,
          r < 0 ? strerror(errno) : "aceitou");

    make_entry(&e, "ioctl", "senha-ioctl");
    sl = 2;
    r = ioctl(fd, VAULT_IOC_SET_SLOT, &sl);
    if (r == 0)
      r = ioctl(fd, VAULT_IOC_WRITE_ENTRY, &e);
    check("SET_SLOT 2 + WRITE_ENTRY", r == 0, r == 0 ? "ok" : strerror(errno));

    memset(&rq, 0, sizeof(rq));
    rq.slot = 2;
    r = ioctl(fd, VAULT_IOC_READ_ENTRY, &rq);
    check("READ_ENTRY devolve o que foi gravado", r == 0 && memcmp(&rq.entry, &e, sizeof(e)) == 0,
          r == 0 ? "ok" : strerror(errno));

    memset(&vs, 0, sizeof(vs));
    r = ioctl(fd, VAULT_IOC_STATUS, &vs);
    snprintf(d, sizeof(d), "autenticado=%u slot=%u ocupacao %s", vs.authenticated, vs.active_slot,
             mask_str(vs.occupied_mask));
    check("STATUS por ioctl",
          r == 0 && vs.connected && vs.authenticated && vs.active_slot == 2 &&
              vs.occupied_mask == (1 << 2),
          d);

    sl = 2;
    r = ioctl(fd, VAULT_IOC_DELETE_SLOT, &sl);
    check("DELETE_SLOT 2", r == 0, r == 0 ? "ok" : strerror(errno));
    rq.slot = 2;
    r = ioctl(fd, VAULT_IOC_READ_ENTRY, &rq);
    check("READ_ENTRY de slot vazio -> ENOENT", r < 0 && errno == ENOENT,
          r < 0 ? strerror(errno) : "aceitou");
    r = ioctl(fd, VAULT_IOC_CLEAR);
    check("CLEAR por ioctl", r == 0, r == 0 ? "ok" : strerror(errno));
    /* deixa o slot ativo do driver como estava no comeco */
    sl = 0;
    ioctl(fd, VAULT_IOC_SET_SLOT, &sl);
  }

  close(fd);
  fd = open("/dev/hw_vault", O_RDWR);
  check("reabrir depois de fechar", fd >= 0, fd >= 0 ? "ok" : strerror(errno));
  if (fd >= 0)
    close(fd);

  printf("\n%d/%d passaram", pass, total);
  if (pend)
    printf(", %d pendente(s) de issue aberta", pend);
  printf("\n");
  return pass + pend == total ? 0 : 1;
}
