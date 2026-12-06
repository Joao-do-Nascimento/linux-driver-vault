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
};

extern struct hw_vault_dev hw_vault;
