/**
 * hw_vault.c - modulo rodando no nucleo;
 */
#define HW_VAULT

#include "../common/vault_ioctl.h"
#include "../common/vault_protocol.h"
#include "../include/file_operations.h"
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>

static dev_t dev_num;
static struct cdev vault_cdev;
static struct class *vault_class = NULL;

static int __init hw_vault_init(void) {
  int ret;
  struct device *dev;

  ret = alloc_chrdev_region(&dev_num, 0, 1, "hw_vault");
  if (ret < 0) {
    pr_err("[HW VAULT]: Deu ruim patrão\n");
    return ret;
  }

  cdev_init(&vault_cdev, &fops);
  ret = cdev_add(&vault_cdev, dev_num, 1);
  if (ret < 0) {
    pr_err("[HW VAULT]: Deu ruim patrão\n");
    goto err_chrdev;
  }

  vault_class = class_create("hw_vault");
  if (IS_ERR(vault_class)) {
    ret = PTR_ERR(vault_class);
    vault_class = NULL;
    goto err_cdev;
  }

  dev = device_create(vault_class, NULL, dev_num, NULL, "hw_vault");
  if (IS_ERR(dev)) {
    ret = PTR_ERR(dev);
    dev = NULL;
    goto err_class;
  }

  pr_info("[HW VAULT]: MAJOR %d, MINOR %d\n", MAJOR(dev_num), MINOR(dev_num));
  pr_info("[HW VAULT]: MAGIC %d\n", VAULT_MAGIC);
  return 0;

err_class:
  class_destroy(vault_class);
err_cdev:
  cdev_del(&vault_cdev);
err_chrdev:
  unregister_chrdev_region(dev_num, 1);

  return ret;
}

static void __exit hw_vault_exit(void) {
  device_destroy(vault_class, dev_num);
  class_destroy(vault_class);
  cdev_del(&vault_cdev);
  unregister_chrdev_region(dev_num, 1);
  pr_info("[HW VAULT]: Goodbye!!\n");
}

module_init(hw_vault_init);
module_exit(hw_vault_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Walancy Heleonai Ferreira dos Santos");
MODULE_AUTHOR("Joao Augusto do Nascimento");
MODULE_DESCRIPTION("Password Hardware Vault Driver");
