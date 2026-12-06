#ifndef HW_VAULT_H
#define HW_VAULT_H

#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>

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
};

extern struct hw_vault_dev hw_vault;
#endif
