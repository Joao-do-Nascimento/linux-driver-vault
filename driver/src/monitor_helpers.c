#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/jiffies.h>
#include <linux/printk.h>
#include <linux/sched/signal.h>
#include <linux/string.h>
#include <linux/tty.h>

#include "../common/vault_protocol.h"
#include "../include/hw_vault.h"
#include "../include/monitor_helpers.h"

int configure_serial(struct file *filp, unsigned int baudrate) {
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

void reset_rx_state(void) {
  memset(hw_vault.rx_buf, 0, sizeof(hw_vault.rx_buf));
  hw_vault.rx_idx = 0;
  hw_vault.rx_ready = 0;
  hw_vault.rx_offset = 0;
}

void drain_serial_rx(struct file *filp) {
  uint8_t trash[64];
  loff_t pos = 0;
  int max_loops = 64;
  while (max_loops-- > 0 && kernel_read(filp, trash, sizeof(trash), &pos) > 0)
    ;
  memzero_explicit(trash, sizeof(trash));
}

int vault_send_packet(const struct vault_packet *packet) {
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
    atomic64_add(written, &hw_vault.stats.tx_bytes);
  }

  hw_vault.tx_packets++;
  return 0;
}

int vault_recv_packet(bool nonblock) {
  unsigned long deadline = jiffies + msecs_to_jiffies(hw_vault.timeout_ms);
  loff_t pos = 0;

  while (hw_vault.rx_idx < sizeof(struct vault_packet)) {
    uint8_t byte;
    ssize_t n;
    if (hw_vault.rx_idx < sizeof(uint32_t)) {
      n = kernel_read(hw_vault.serial_file, &byte, 1, &pos);
      if (n > 0)
        atomic64_add(n, &hw_vault.stats.rx_bytes);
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
        atomic64_add(n, &hw_vault.stats.rx_bytes);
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
        atomic64_inc(&hw_vault.stats.timeouts);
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

/* O slot ativo continua entre uma abertura e outra, como na ESP: assim
 * "vault_cli slot 7" seguido de "vault_cli set ..." grava no slot 7. */
int logout(void) {
  hw_vault.authenticated = 0;
  return 0;
}

int transact_locked(const struct vault_packet *req, struct vault_packet *res) {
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
