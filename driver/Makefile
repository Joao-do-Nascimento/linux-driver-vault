obj-m += hello-world.o

LINUX_VERSION=6.18.65
KDIR := $(CURDIR)/../vm/linux-$(LINUX_VERSION)
PWD := $(CURDIR)
BUILD_DIR=./build

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
