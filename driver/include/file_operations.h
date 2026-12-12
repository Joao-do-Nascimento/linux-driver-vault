#ifndef HW_VAULT_FILE_OPERATIONS
#define HW_VAULT_FILE_OPERATIONS

#include <linux/fs.h>

int device_open(struct inode *, struct file *);
int device_release(struct inode *, struct file *);
ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset);
ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off);
long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);

extern const struct file_operations fops;
#endif
