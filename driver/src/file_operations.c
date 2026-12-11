#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/sched/signal.h>
#include <linux/tty.h>
#include <linux/uaccess.h>

#include "../common/vault_protocol.h"
#include "../include/file_operations.h"
#include "../include/hw_vault.h"

static atomic_t already_open = ATOMIC_INIT(0);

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

int device_open(struct inode *inode, struct file *file) {
  int ret;

  if (atomic_cmpxchg(&already_open, 0, 1))
    return -EBUSY;

  hw_vault.serial_file = filp_open(hw_vault.port, O_RDWR | O_NOCTTY | O_NONBLOCK, 0);
  if (IS_ERR(hw_vault.serial_file)) {
    int err = PTR_ERR(hw_vault.serial_file);
    pr_err("[HW VAULT]: impossivel abrir; Porta: %s; Codigo de erro: %d\n", hw_vault.port, err);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    return err;
  }

  reset_rx_state();
  ret = configure_serial(hw_vault.serial_file, hw_vault.baudrate);
  if (ret < 0) {
    pr_err("[HW VAULT]: impossivel abrir; Porta: %s; Codigo de erro: %d\n", hw_vault.port, ret);
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    return ret;
  };
  drain_serial_rx(hw_vault.serial_file);

  pr_info("[HW VAULT]: %s aberto\n", hw_vault.port);
  return 0;
}

int device_release(struct inode *inode, struct file *file) {
  if (hw_vault.serial_file != NULL && !IS_ERR(hw_vault.serial_file)) {
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
  }

  reset_rx_state();
  atomic_set(&already_open, 0);
  return 0;
}

ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset) {
  if (!hw_vault.serial_file)
    return -ENODEV;
  if (length == 0)
    return 0;

  if (hw_vault.rx_ready == 0) {
    int ret = vault_recv_packet((filp->f_flags & O_NONBLOCK) != 0);
    if (ret < 0)
      return ret;
    hw_vault.rx_ready = sizeof(struct vault_packet);
    hw_vault.rx_offset = 0;
  }

  size_t available = hw_vault.rx_ready - hw_vault.rx_offset;
  size_t to_copy = (length < available) ? length : available;
  if (copy_to_user(buffer, hw_vault.rx_buf + hw_vault.rx_offset, to_copy) != 0)
    return -EFAULT;
  hw_vault.rx_offset += to_copy;
  if (hw_vault.rx_offset >= hw_vault.rx_ready) {
    reset_rx_state();
  }
  return to_copy;
}

ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off) {
  struct vault_packet packet;
  int ret;
  if (!hw_vault.serial_file) {
    return -ENODEV;
  }
  if (len != sizeof(struct vault_packet)) {
    pr_err("[HW VAULT]: Tamanho invalido (%zu)\n", len);
    return -EINVAL;
  }
  if (copy_from_user(&packet, buff, sizeof(packet)) != 0) {
    memzero_explicit(&packet, sizeof(packet));
    return -EFAULT;
  }
  ret = vault_send_packet(&packet);
  memzero_explicit(&packet, sizeof(packet));

  return ret < 0 ? ret : (ssize_t)sizeof(packet);
}

const struct file_operations fops = {
    .owner = THIS_MODULE,
    .open = device_open,
    .read = device_read,
    .write = device_write,
    .release = device_release,
};
