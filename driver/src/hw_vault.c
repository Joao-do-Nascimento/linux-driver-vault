/**
 * hw_vault.c - modulo rodando no nucleo;
 */
#define HW_VAULT

#include "../include/hw_vault.h"
#include "../common/vault_ioctl.h"
#include "../include/file_operations.h"
#include "../include/vault_monitor.h"
#include "../include/vault_proc.h"
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/printk.h>

static char *port = "/dev/ttyUSB0";
static char *secret = "troque-este-segredo";
static unsigned int timeout_ms = 2000;

struct hw_vault_dev hw_vault;

module_param(secret, charp, 0400);
MODULE_PARM_DESC(secret, "Segredo");

module_param(port, charp, 0444);
MODULE_PARM_DESC(port, "Caminho onde o dispositivo irá se comunicar. Ex: /dev/ttyUSB0");

module_param(timeout_ms, uint, 0444);
MODULE_PARM_DESC(timeout_ms, "Tempo para timeout em milissegundos");

static int init_hw_vault_dev(struct hw_vault_dev *vault_dev) {
  if (!secret || secret[0] == '\0') {
    pr_err("[HW VAULT]: parametro 'secret' vazio (%d)\n", -EINVAL);
    return -EINVAL;
  }

  if (!port || port[0] == '\0') {
    pr_err("[HW VAULT]: parametro 'port' vazio (%d)\n", -EINVAL);
    return -EINVAL;
  }

  if (timeout_ms == 0) {
    pr_err("[HW VAULT]: parametro 'timeout_ms' invalido: 0 (%d)\n", -EINVAL);
    return -EINVAL;
  }

  vault_dev->baudrate = BAUDRATE;
  vault_dev->port = port;
  vault_dev->timeout_ms = timeout_ms;
  vault_dev->secret = secret;
  return 0;
}

static int __init hw_vault_init(void) {
  int ret;

  ret = init_hw_vault_dev(&hw_vault);
  if (ret < 0)
    return ret;

  ret = alloc_chrdev_region(&hw_vault.num, 0, 1, "hw_vault");
  if (ret < 0) {
    pr_err("[HW VAULT]: falha ao alocar regiao de chrdev (%d)\n", ret);
    return ret;
  }

  vault_monitor_init();

  cdev_init(&hw_vault.cdev, &fops);
  ret = cdev_add(&hw_vault.cdev, hw_vault.num, 1);
  if (ret < 0) {
    pr_err("[HW VAULT]: falha ao registrar cdev (%d)\n", ret);
    goto err_monitor;
  }

  hw_vault.class = class_create("hw_vault");
  if (IS_ERR(hw_vault.class)) {
    ret = PTR_ERR(hw_vault.class);
    hw_vault.class = NULL;
    pr_err("[HW VAULT]: falha ao criar classe hw_vault (%d)\n", ret);
    goto err_cdev;
  }

  hw_vault.dev = device_create(hw_vault.class, NULL, hw_vault.num, NULL, "hw_vault");
  if (IS_ERR(hw_vault.dev)) {
    ret = PTR_ERR(hw_vault.dev);
    hw_vault.dev = NULL;
    pr_err("[HW VAULT]: falha ao criar /dev/hw_vault (%d)\n", ret);
    goto err_class;
  }

  ret = vault_proc_init();
  if (ret < 0) {
    pr_err("[HW VAULT]: falha ao criar /proc/hw_vault (%d)\n", ret);
    goto err_device;
  }

  pr_info("[HW VAULT]: modulo carregado (major=%d, minor=%d, port=%s, baud=%u, timeout_ms=%u, magic=0x%08X)\n",
          MAJOR(hw_vault.num), MINOR(hw_vault.num), hw_vault.port, hw_vault.baudrate,
          hw_vault.timeout_ms, VAULT_MAGIC);
  return 0;

err_device:
  device_destroy(hw_vault.class, hw_vault.num);
  hw_vault.dev = NULL;
err_class:
  class_destroy(hw_vault.class);
  hw_vault.class = NULL;
err_cdev:
  cdev_del(&hw_vault.cdev);
err_monitor:
  vault_monitor_release();
  vault_monitor_destroy();
  unregister_chrdev_region(hw_vault.num, 1);

  return ret;
}

static void __exit hw_vault_exit(void) {
  vault_proc_exit();
  if (hw_vault.class) {
    device_destroy(hw_vault.class, hw_vault.num);
    hw_vault.dev = NULL;
    class_destroy(hw_vault.class);
    hw_vault.class = NULL;
  }
  cdev_del(&hw_vault.cdev);
  unregister_chrdev_region(hw_vault.num, 1);
  vault_monitor_release();
  vault_monitor_destroy();
  pr_info("[HW VAULT]: modulo descarregado com sucesso\n");
}

module_init(hw_vault_init);
module_exit(hw_vault_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Walancy Heleonai Ferreira dos Santos");
MODULE_AUTHOR("Joao Augusto do Nascimento");
MODULE_DESCRIPTION("Password Hardware Vault Driver");
