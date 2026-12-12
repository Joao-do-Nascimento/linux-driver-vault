#ifndef HW_VAULT_H
#define HW_VAULT_H

#include "../common/vault_protocol.h"
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/mutex.h>

struct hw_vault_dev {
  unsigned int baudrate;
  char *port;
  struct file *serial_file;
  struct device *dev;
  struct class *class;
  struct cdev cdev;
  dev_t num;

  // Contadores
  unsigned long tx_packets, tx_errors, rx_packets, rx_errors;

  // Leitura
  unsigned int timeout_ms;
  uint8_t rx_buf[sizeof(struct vault_packet)];
  size_t rx_idx;
  size_t rx_ready;
  size_t rx_offset;

  // Sessão
  char *secret;
  uint8_t authenticated;
  uint8_t active_slot;
};

extern struct hw_vault_dev hw_vault;
#endif
