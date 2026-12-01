#include <linux/atomic.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/uaccess.h>

#include "../include/file_operations.h"

static atomic_t already_open = ATOMIC_INIT(0);
static struct file *serial_file = NULL;

int device_open(struct inode *inode, struct file *file) {
  if (atomic_cmpxchg(&already_open, 0, 1))
    return -EBUSY;

  serial_file = filp_open("/dev/ttyUSB0", O_RDWR | O_NOCTTY, 0);
  if (IS_ERR(serial_file)) {
    int err = PTR_ERR(serial_file);
    serial_file = NULL;
    atomic_set(&already_open, 0);
    return err;
  }

  pr_info("[HW VAULT]: /dev/ttyUSB0 aberto\n");
  return 0;
}

int device_release(struct inode *inode, struct file *file) {
  if (serial_file != NULL && !IS_ERR(serial_file)) {
    filp_close(serial_file, NULL);
    serial_file = NULL;
  }

  atomic_set(&already_open, 0);
  return 0;
}

ssize_t device_read(struct file *filp,   /* see include/linux/fs.h   */
                    char __user *buffer, /* buffer to fill with data */
                    size_t length,       /* length of the buffer     */
                    loff_t *offset) {
  if (!serial_file)
    return -ENODEV;

  size_t to_read = length;
  char kbuf[128];
  if (length > sizeof(kbuf))
    to_read = sizeof(kbuf);
  loff_t pos = 0;
  ssize_t bytes_read = kernel_read(serial_file, kbuf, to_read, &pos);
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
