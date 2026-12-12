#include <linux/fs.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "../common/vault_ioctl.h"
#include "../common/vault_protocol.h"
#include "../include/hw_vault.h"
#include "../include/ioctl_operations.h"
#include "../include/vault_monitor.h"
#include "../include/vault_stats.h"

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
  if (ret == 0 && cmd == VAULT_CMD_DELETE)
    hw_vault.occupied_mask &= ~(1U << slot);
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
  if (ret == 0)
    hw_vault.occupied_mask |= 1U << req.slot;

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
  if (ret == 0)
    ret = vault_status_to_errno(resp.status);
  if (ret == 0) {
    hw_vault.occupied_mask = 0;
    hw_vault.occupied_known = 1;
  }
  return ret;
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
  st.active_slot = hw_vault.active_slot; /* o slot que o WRITE_ENTRY vai usar */
  memcpy(&st.occupied_mask, resp.payload, sizeof(st.occupied_mask));
  hw_vault.occupied_mask = st.occupied_mask;
  hw_vault.occupied_known = 1;

  if (copy_to_user((void __user *)arg, &st, sizeof(st)) != 0)
    return -EFAULT;
  return 0;
}

static long ioctl_dispatch(unsigned int cmd, unsigned long arg) {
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

long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg) {
  long ret;

  (void)filp;
  ret = ioctl_dispatch(cmd, arg);
  vault_stats_op(&hw_vault.stats.ioctls, ret);
  return ret;
}
