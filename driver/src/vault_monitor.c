#define VAULT_MONITOR
#define VAULT_NONCE_SIZE 16
#define VAULT_HMAC_SIZE 32

#include <crypto/hash.h>
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/jiffies.h>
#include <linux/printk.h>
#include <linux/sched/signal.h>
#include <linux/tty.h>

#include "../common/vault_protocol.h"
#include "../include/hw_vault.h"
#include "../include/vault_monitor.h"

static struct mutex monitor_lock;
static atomic_t already_open = ATOMIC_INIT(0);

// Helpers
static int configure_serial(struct file *filp, unsigned int baudrate) {
  struct tty_file_private *priv;
  struct tty_struct *tty;
  struct ktermios kt;

  if (!filp || !S_ISCHR(file_inode(filp)->i_mode) || !filp->private_data)
    return -ENOTTY;
  priv = filp->private_data;
  tty = priv->tty;
  if (!tty)
    return -ENOTTY;

  // Olha o semáforo aparecendo
  down_read(&tty->termios_rwsem);
  kt = tty->termios;
  up_read(&tty->termios_rwsem);

  /* Modo RAW: desliga traducao de \r/\n, eco, modo canonico e XON/XOFF */
  kt.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF | IXANY);
  kt.c_oflag &= ~OPOST;
  kt.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);

  /* Camada fisica: 8N1 sem controle de fluxo por hardware */
  kt.c_cflag &= ~(CSIZE | PARENB | CSTOPB | CRTSCTS);
  kt.c_cflag |= (CS8 | CREAD | CLOCAL);

  /* Leitura nao-canonica: retorna assim que chegar >= 1 byte */
  kt.c_cc[VMIN] = 1;
  kt.c_cc[VTIME] = 0;

  tty_termios_encode_baud_rate(&kt, baudrate, baudrate);
  return tty_set_termios(tty, &kt);
}

static int vault_validate_packet(const struct vault_packet *packet) {

  if (packet->magic != VAULT_MAGIC) {
    pr_err("[HW VAULT]: Assinatura diferente do permintido\n");
    return -EINVAL;
  }

  if (packet->cmd > VAULT_CMD_STATUS) {
    pr_err("[HW VAULT]: CMD nao existe\n");
    return -EINVAL;
  }

  if (packet->slot >= VAULT_SLOTS) {
    pr_err("[HW VAULT]: Slot nao existe\n");
    return -EINVAL;
  }

  if (packet->checksum != vault_calc_checksum(packet)) {
    pr_err("[HW VAULT]: Checksum invalido\n");
    return -EINVAL;
  }

  return 0;
}

static void reset_rx_state(void) {
  memset(hw_vault.rx_buf, 0, sizeof(hw_vault.rx_buf));
  hw_vault.rx_idx = 0;
  hw_vault.rx_ready = 0;
  hw_vault.rx_offset = 0;
}

static void drain_serial_rx(struct file *filp) {
  uint8_t trash[64];
  loff_t pos = 0;
  int max_loops = 64;
  while (max_loops-- > 0 && kernel_read(filp, trash, sizeof(trash), &pos) > 0)
    ;
  memzero_explicit(trash, sizeof(trash));
}

static int vault_send_packet(const struct vault_packet *packet) {
  int ret;
  if (!hw_vault.serial_file)
    return -ENODEV;

  ret = vault_validate_packet(packet);
  if (ret < 0)
    return ret;
  const uint8_t *buf = (const uint8_t *)packet;
  size_t total = sizeof(*packet);
  size_t sent = 0;
  loff_t pos = 0;

  while (sent < total) {
    // Aritmética de ponteiro
    ssize_t written = kernel_write(hw_vault.serial_file, buf + sent, total - sent, &pos);

    if (written == -EAGAIN) {
      if (signal_pending(current))
        return -ERESTARTSYS;
      msleep_interruptible(5);
      continue;
    }

    if (written <= 0) {
      hw_vault.tx_errors++;
      pr_err("[HW VAULT]: Erro de envio no pacote\n");
      return -EIO;
    }
    sent += written;
  }

  hw_vault.tx_packets++;
  return 0;
}

static int vault_recv_packet(bool nonblock) {
  unsigned long deadline = jiffies + msecs_to_jiffies(hw_vault.timeout_ms);
  loff_t pos = 0;

  while (hw_vault.rx_idx < sizeof(struct vault_packet)) {
    uint8_t byte;
    ssize_t n;
    if (hw_vault.rx_idx < sizeof(uint32_t)) {
      n = kernel_read(hw_vault.serial_file, &byte, 1, &pos);
      uint8_t expected = (uint8_t)((VAULT_MAGIC >> (8 * hw_vault.rx_idx)) & 0xFFU);
      if (n > 0) {
        if (byte == expected) {
          hw_vault.rx_buf[hw_vault.rx_idx++] = byte;
        } else if (byte == (uint8_t)(VAULT_MAGIC & 0xFFU)) {
          hw_vault.rx_buf[0] = byte;
          hw_vault.rx_idx = 1;
        } else {
          hw_vault.rx_idx = 0;
        }
        continue;
      }
    } else {
      n = kernel_read(hw_vault.serial_file, hw_vault.rx_buf + hw_vault.rx_idx,
                      sizeof(struct vault_packet) - hw_vault.rx_idx, &pos);
      if (n > 0) {
        hw_vault.rx_idx += n;
        continue;
      }
    }

    // Tratativas de erro
    if (n == -EAGAIN) {
      if (nonblock)
        return -EAGAIN;
      if (signal_pending(current))
        return -ERESTARTSYS;
      if (time_after_eq(jiffies, deadline)) {
        reset_rx_state();
        hw_vault.rx_errors++;
        return -ETIMEDOUT;
      }
      msleep_interruptible(5);
    } else if (n == -ERESTARTSYS || n == -EINTR)
      return n;
    else {
      reset_rx_state();
      hw_vault.rx_errors++;
      return -EIO;
    }
  }

  hw_vault.rx_idx = 0;
  const struct vault_packet *pkt = (const struct vault_packet *)hw_vault.rx_buf;
  if (pkt->checksum != vault_calc_checksum(pkt)) {
    reset_rx_state();
    hw_vault.rx_errors++;
    return -EBADMSG;
  }
  hw_vault.rx_packets++;
  return 0;
}

static int logout(void) {
  hw_vault.authenticated = 0;
  hw_vault.active_slot = 0;
  return 0;
}

static int transact_locked(const struct vault_packet *req, struct vault_packet *res) {
  if (!hw_vault.serial_file)
    return -ENODEV;
  drain_serial_rx(hw_vault.serial_file);
  reset_rx_state();
  int ret = vault_send_packet(req);
  if (ret < 0)
    return ret;
  ret = vault_recv_packet(false);
  if (ret < 0)
    return ret;
  memcpy(res, hw_vault.rx_buf, sizeof(*res));
  reset_rx_state();
  if (res->cmd != req->cmd) {
    memzero_explicit(res, sizeof(*res));
    return -EIO;
  }
  return 0;
}

void vault_monitor_init(void) {
  mutex_init(&monitor_lock);
}

void vault_monitor_destroy(void) {
  mutex_destroy(&monitor_lock);
}

int vault_monitor_acquire(void) {
  int ret;

  if (atomic_cmpxchg(&already_open, 0, 1))
    return -EBUSY;

  mutex_lock(&monitor_lock);

  hw_vault.serial_file = filp_open(hw_vault.port, O_RDWR | O_NOCTTY | O_NONBLOCK, 0);
  if (IS_ERR(hw_vault.serial_file)) {
    int err = PTR_ERR(hw_vault.serial_file);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    mutex_unlock(&monitor_lock);
    return err;
  }

  ret = configure_serial(hw_vault.serial_file, BAUDRATE);
  if (ret < 0) {
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    mutex_unlock(&monitor_lock);
    return ret;
  };

  drain_serial_rx(hw_vault.serial_file);
  reset_rx_state();
  logout();

  mutex_unlock(&monitor_lock);
  return 0;
}

void vault_monitor_release(void) {
  mutex_lock(&monitor_lock);

  if (hw_vault.serial_file != NULL && !IS_ERR(hw_vault.serial_file)) {
    if (hw_vault.authenticated) {
      struct vault_packet pkt;
      build_packet(&pkt, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
      vault_send_packet(&pkt);
      vault_recv_packet(false);
    }

    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
  }
  reset_rx_state();
  logout();
  mutex_unlock(&monitor_lock);
  atomic_set(&already_open, 0);
}

int vault_monitor_send(const struct vault_packet *pkt) {
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  int ret = vault_send_packet(pkt);
  mutex_unlock(&monitor_lock);
  return ret;
}

ssize_t vault_monitor_recv_bytes(uint8_t *kbuf, size_t max_len, bool nonblock) {
  if (max_len == 0)
    return 0;

  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;

  if (!hw_vault.serial_file) {
    mutex_unlock(&monitor_lock);
    return -ENODEV;
  }

  if (hw_vault.rx_ready == 0) {
    int ret = vault_recv_packet(nonblock);
    if (ret < 0) {
      mutex_unlock(&monitor_lock);
      return ret;
    }
    hw_vault.rx_ready = sizeof(struct vault_packet);
    hw_vault.rx_offset = 0;
  }

  size_t available = hw_vault.rx_ready - hw_vault.rx_offset;
  size_t to_copy = (max_len < available) ? max_len : available;
  memcpy(kbuf, hw_vault.rx_buf + hw_vault.rx_offset, to_copy);
  hw_vault.rx_offset += to_copy;
  if (hw_vault.rx_offset >= hw_vault.rx_ready) {
    reset_rx_state();
  }
  mutex_unlock(&monitor_lock);
  return (ssize_t)to_copy;
}

int vault_monitor_transact(struct vault_packet *req, struct vault_packet *res) {
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  if (req->cmd != VAULT_CMD_STATUS && !hw_vault.authenticated) {
    mutex_unlock(&monitor_lock);
    return -EACCES;
  }
  int ret = transact_locked(req, res);
  mutex_unlock(&monitor_lock);
  return ret;
}

int vault_monitor_authenticate(void) {
  struct vault_packet tx, rx;
  struct crypto_shash *tfm;
  uint8_t nonce[VAULT_NONCE_SIZE];
  uint8_t hmac[VAULT_HMAC_SIZE];
  int ret;
  if (mutex_lock_interruptible(&monitor_lock))
    return -ERESTARTSYS;
  hw_vault.authenticated = 0;
  build_packet(&tx, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
  ret = transact_locked(&tx, &rx);
  if (ret < 0)
    goto out_unlock;
  if (rx.status != VAULT_OK) {
    ret = -EACCES;
    goto out_unlock;
  }
  memcpy(nonce, rx.payload, VAULT_NONCE_SIZE);
  tfm = crypto_alloc_shash("hmac(sha256)", 0, 0);

  if (IS_ERR(tfm)) {
    ret = PTR_ERR(tfm);
    goto out_unlock;
  }

  ret = crypto_shash_setkey(tfm, (const u8 *)hw_vault.secret, strlen(hw_vault.secret));
  if (ret == 0) {
    ret = crypto_shash_tfm_digest(tfm, nonce, VAULT_NONCE_SIZE, hmac);
  }
  crypto_free_shash(tfm);
  if (ret < 0)
    goto out_unlock;

  build_packet(&tx, VAULT_CMD_HANDSHAKE, VAULT_OK, 0, NULL);
  memcpy(tx.payload, hmac, VAULT_HMAC_SIZE);
  tx.checksum = vault_calc_checksum(&tx);
  ret = transact_locked(&tx, &rx);
  if (ret == 0) {
    if (rx.status == VAULT_OK)
      hw_vault.authenticated = 1;
    else
      ret = -EACCES;
  }

out_unlock:
  memzero_explicit(&tx, sizeof(tx));
  memzero_explicit(&rx, sizeof(rx));
  memzero_explicit(nonce, sizeof(nonce));
  memzero_explicit(hmac, sizeof(hmac));
  mutex_unlock(&monitor_lock);
  return ret;
}
