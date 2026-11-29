/**
 * hello-world.c - Olá mundo, kernel;
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>

static int __init hello_world_init(void) {
  pr_info("Hello World, kernel!!\n");

  return 0;
}

static void __exit hello_world_exit(void) {
  pr_info("Goodbye World, kernel!\n");
}

module_init(hello_world_init);
module_exit(hello_world_exit);

MODULE_LICENSE("GPL");
