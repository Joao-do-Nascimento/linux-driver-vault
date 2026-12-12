#define FILE_OPERATIONS

#include <linux/fs.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/tty.h>
#include <linux/uaccess.h>

#include "../common/vault_ioctl.h"
#include "../common/vault_protocol.h"
#include "../include/file_operations.h"
#include "../include/hw_vault.h"
#include "../include/vault_monitor.h"

static int vault_status_to_errno(uint8_t st) {
  switch (st) {
  case VAULT_OK:
    return 0;
  case VAULT_ERR_AUTH:
    return -EACCES;
  case VAULT_ERR_SLOT:
    return -EINVAL;
  case VAULT_ERR_EMPTY:
    return -ENOENT;
  case VAULT_ERR_FULL:
    return -ENOSPC;
  case VAULT_ERR_CHECKSUM:
    return -EBADMSG;
  default:
    return -EINVAL;
  }
}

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
static bool valid_entry_strings(const struct vault_entry *e) {
  return strnlen(e->label, sizeof(e->label)) < sizeof(e->label) &&
         strnlen(e->username, sizeof(e->username)) < sizeof(e->username) &&
         strnlen(e->password, sizeof(e->password)) < sizeof(e->password);
}

static int ioctl_simple_slot_cmd(enum VAULT_COMMAND cmd, unsigned long arg, bool update_active) {
  struct vault_packet req, resp;
  uint8_t slot;
  int ret;

  if (copy_from_user(&slot, (const void __user *)arg, sizeof(slot)) != 0)
    return -EFAULT;
  if (slot >= VAULT_SLOTS)
    return -EINVAL;

  build_packet(&req, cmd, VAULT_OK, slot, NULL);
  ret = vault_monitor_transact(&req, &resp);
  if (ret < 0)
    return ret;

  ret = vault_status_to_errno(resp.status);
  if (ret == 0 && update_active)
    hw_vault.active_slot = slot;
  return ret;
}

static int ioctl_write_entry(unsigned long arg) {
  struct vault_packet req, resp;
  struct vault_entry entry;
  int ret;

  if (copy_from_user(&entry, (const void __user *)arg, sizeof(entry)) != 0) {
    memzero_explicit(&entry, sizeof(entry));
    return -EFAULT;
  }
  if (!valid_entry_strings(&entry)) {
    memzero_explicit(&entry, sizeof(entry));
    return -EINVAL;
  }

  build_packet(&req, VAULT_CMD_WRITE, VAULT_OK, hw_vault.active_slot, &entry);
  ret = vault_monitor_transact(&req, &resp);
  if (ret == 0)
    ret = vault_status_to_errno(resp.status);

  memzero_explicit(&entry, sizeof(entry));
  memzero_explicit(&req, sizeof(req));
  memzero_explicit(&resp, sizeof(resp));
  return ret;
}

static int ioctl_read_entry(unsigned long arg) {
  struct vault_packet req, resp;
  struct vault_read_req rreq;
  int ret;

  if (copy_from_user(&rreq, (const void __user *)arg, sizeof(rreq)) != 0)
    return -EFAULT;
  if (rreq.slot >= VAULT_SLOTS)
    return -EINVAL;

  build_packet(&req, VAULT_CMD_READ, VAULT_OK, rreq.slot, NULL);
  ret = vault_monitor_transact(&req, &resp);
  if (ret == 0)
    ret = vault_status_to_errno(resp.status);
  if (ret == 0) {
    transform_payload_to_entry(&rreq.entry, resp.payload);
    if (copy_to_user((void __user *)arg, &rreq, sizeof(rreq)) != 0)
      ret = -EFAULT;
  }

  memzero_explicit(&rreq, sizeof(rreq));
  memzero_explicit(&resp, sizeof(resp));
  return ret;
}

static int ioctl_clear(void) {
  struct vault_packet req, resp;
  int ret;

  build_packet(&req, VAULT_CMD_CLEAR, VAULT_OK, 0, NULL);
  ret = vault_monitor_transact(&req, &resp);
  return ret < 0 ? ret : vault_status_to_errno(resp.status);
}

static int ioctl_status(unsigned long arg) {
  struct vault_packet req, resp;
  struct vault_status st;
  int ret;

  build_packet(&req, VAULT_CMD_STATUS, VAULT_OK, 0, NULL);
  ret = vault_monitor_transact(&req, &resp);
  if (ret < 0)
    return ret;
  ret = vault_status_to_errno(resp.status);
  if (ret < 0)
    return ret;

  memset(&st, 0, sizeof(st));
  st.connected = 1;
  st.authenticated = hw_vault.authenticated;
  st.active_slot = resp.slot;
  memcpy(&st.occupied_mask, resp.payload, sizeof(st.occupied_mask));

  if (copy_to_user((void __user *)arg, &st, sizeof(st)) != 0)
    return -EFAULT;
  return 0;
}

long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg) {
  (void)filp;

  if (_IOC_TYPE(cmd) != VAULT_IOC_MAGIC || _IOC_NR(cmd) == 0 || _IOC_NR(cmd) > VAULT_IOC_MAXNR)
    return -ENOTTY;

  switch (cmd) {
  case VAULT_IOC_HANDSHAKE:
    return vault_monitor_authenticate();
  case VAULT_IOC_SET_SLOT:
    return ioctl_simple_slot_cmd(VAULT_CMD_SET_SLOT, arg, true);
  case VAULT_IOC_WRITE_ENTRY:
    return ioctl_write_entry(arg);
  case VAULT_IOC_READ_ENTRY:
    return ioctl_read_entry(arg);
  case VAULT_IOC_DELETE_SLOT:
    return ioctl_simple_slot_cmd(VAULT_CMD_DELETE, arg, false);
  case VAULT_IOC_CLEAR:
    return ioctl_clear();
  case VAULT_IOC_STATUS:
    return ioctl_status(arg);
  default:
    return -ENOTTY;
  }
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
