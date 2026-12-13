/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_IOCTL_OPERATIONS
#define HW_VAULT_IOCTL_OPERATIONS

#include <linux/fs.h>

/* Handler de unlocked_ioctl para os comandos definidos em vault_ioctl.h. */
long device_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);

#endif
