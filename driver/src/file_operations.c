#define FILE_OPERATIONS

#include <linux/fs.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "../common/vault_protocol.h"
#include "../include/file_operations.h"
#include "../include/hw_vault.h"
#include "../include/ioctl_operations.h"
#include "../include/vault_monitor.h"

int device_open(struct inode *inode, struct file *file) {
  int ret = vault_monitor_acquire();
  if (ret < 0) {
    pr_err("[HW VAULT]: impossivel abrir; Porta: %s; Codigo de erro: %d\n", hw_vault.port, ret);
    return ret;
  }
  pr_info("[HW VAULT]: %s aberto\n", hw_vault.port);
  return 0;
}

int device_release(struct inode *inode, struct file *file) {
  vault_monitor_release();
  return 0;
}

ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset) {
  if (length == 0)
    return 0;

  uint8_t kbuff[sizeof(struct vault_packet)];
  size_t to_read = sizeof(kbuff) < length ? sizeof(kbuff) : length;
  ssize_t n = vault_monitor_recv_bytes(kbuff, to_read, (filp->f_flags & O_NONBLOCK) != 0);
  if (n <= 0)
    return n;

  int bad = (copy_to_user(buffer, kbuff, (size_t)n) != 0);
  memzero_explicit(kbuff, sizeof(kbuff));

  return bad ? -EFAULT : n;
}

ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off) {
  struct vault_packet packet;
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
  int ret = vault_monitor_send(&packet);
  memzero_explicit(&packet, sizeof(packet));

  return ret < 0 ? ret : (ssize_t)sizeof(packet);
}

const struct file_operations fops = {
    .owner = THIS_MODULE,
    .open = device_open,
    .read = device_read,
    .write = device_write,
    .release = device_release,
    .unlocked_ioctl = device_ioctl,
    .compat_ioctl = compat_ptr_ioctl,
};
