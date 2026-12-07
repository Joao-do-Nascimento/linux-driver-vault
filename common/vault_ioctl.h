#ifndef VAULT_IOCTL
#define VAULT_IOCTL

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#include "vault_protocol.h"

#define VAULT_IOC_MAGIC 0xE0

// IOC Methods
#define VAULT_IOC_HANDSHAKE _IO(VAULT_IOC_MAGIC, 1)
#define VAULT_IOC_SET_SLOT _IOW(VAULT_IOC_MAGIC, 2, uint8_t)
#define VAULT_IOC_WRITE_ENTRY _IOW(VAULT_IOC_MAGIC, 3, struct vault_entry)
#define VAULT_IOC_READ_ENTRY _IOWR(VAULT_IOC_MAGIC, 4, struct vault_read_req)
#define VAULT_IOC_DELETE_SLOT _IOW(VAULT_IOC_MAGIC, 5, uint8_t)
#define VAULT_IOC_CLEAR _IO(VAULT_IOC_MAGIC, 6)
#define VAULT_IOC_STATUS _IOR(VAULT_IOC_MAGIC, 7, struct vault_status)
#define VAULT_IOC_MAXNR 7

struct vault_status {
  uint8_t connected;
  uint8_t authenticated;
  uint8_t active_slot;
  uint8_t reserved;
  uint16_t occupied_mask;
};

struct vault_read_req {
  uint8_t slot;
  struct vault_entry entry;
};

#endif
