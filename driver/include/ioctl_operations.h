#ifndef HW_VAULT_IOCTL_OPERATIONS
#define HW_VAULT_IOCTL_OPERATIONS

#include <linux/fs.h>

long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);

#endif
