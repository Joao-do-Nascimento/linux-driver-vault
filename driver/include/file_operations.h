/* SPDX-License-Identifier: GPL-2.0 */
#ifndef HW_VAULT_FILE_OPERATIONS
#define HW_VAULT_FILE_OPERATIONS

#include <linux/fs.h>

/* Callbacks registrados na tabela de operacoes de /dev/hw_vault. */
int device_open(struct inode *, struct file *);
int device_release(struct inode *, struct file *);
ssize_t device_read(struct file *filp, char __user *buffer, size_t length, loff_t *offset);
ssize_t device_write(struct file *filp, const char __user *buff, size_t len, loff_t *off);

/* Tabela de operacoes do character device registrada via cdev_init(). */
extern const struct file_operations fops;
#endif
