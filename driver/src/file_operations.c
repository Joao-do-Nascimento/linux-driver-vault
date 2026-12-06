#include <linux/atomic.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/tty.h>
#include <linux/uaccess.h>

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

int device_open(struct inode *inode, struct file *file) {
  int ret;

  if (atomic_cmpxchg(&already_open, 0, 1))
    return -EBUSY;

  hw_vault.serial_file = filp_open(hw_vault.port, O_RDWR | O_NOCTTY, 0);
  if (IS_ERR(hw_vault.serial_file)) {
    int err = PTR_ERR(hw_vault.serial_file);
    pr_err("[HW VAULT]: impossivel abrir; Porta: %s; Codigo de erro: %d\n", hw_vault.port, err);
    hw_vault.serial_file = NULL;
    atomic_set(&already_open, 0);
    return err;
  }

  ret = configure_serial(hw_vault.serial_file, hw_vault.baudrate);
  if (ret < 0) {
    pr_err("[HW VAULT]: impossivel abrir; Porta: %s; Codigo de erro: %d\n", hw_vault.port, ret);
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
    return ret;
  };

  pr_info("[HW VAULT]: %s aberto\n", hw_vault.port);
  return 0;
}

int device_release(struct inode *inode, struct file *file) {
  if (hw_vault.serial_file != NULL && !IS_ERR(hw_vault.serial_file)) {
    filp_close(hw_vault.serial_file, NULL);
    hw_vault.serial_file = NULL;
  }

  atomic_set(&already_open, 0);
  return 0;
}

ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset) {
  if (!hw_vault.serial_file)
    return -ENODEV;

  size_t to_read = length;
  char kbuf[128];
  if (length > sizeof(kbuf))
    to_read = sizeof(kbuf);
  loff_t pos = 0;
  ssize_t bytes_read = kernel_read(hw_vault.serial_file, kbuf, to_read, &pos);
  if (bytes_read <= 0)
    return bytes_read;
  if (copy_to_user(buffer, kbuf, bytes_read) != 0)
    return -EFAULT;
  return bytes_read;
}

ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off) {
  pr_alert("Sorry, this operation is not supported.\n");
  return -EINVAL;
}

const struct file_operations fops = {
    .owner = THIS_MODULE,
    .open = device_open,
    .read = device_read,
    .write = device_write,
    .release = device_release,
};
