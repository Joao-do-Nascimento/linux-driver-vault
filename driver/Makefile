obj-m += hw_vault.o
ccflags-y += -I$(src)/../common
hw_vault-y := src/hw_vault.o src/file_operations.o src/ioctl_operations.o src/vault_monitor.o src/monitor_helpers.o src/vault_proc.o

KDIR := $(CURDIR)/../vm/linux-6.18.65
PWD := $(CURDIR)
BUILD_DIR := $(PWD)/build

all:
	mkdir -p $(BUILD_DIR)
	$(MAKE) -C $(KDIR) M=$(PWD) MO=$(BUILD_DIR) modules

clean:
	rm -rf $(BUILD_DIR)
