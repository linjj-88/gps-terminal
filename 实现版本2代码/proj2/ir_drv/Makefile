ifeq ($(KERNELRELEASE),)
KERNELDIR ?= /home/linux/workdir/linux-3.4.39/
CROSS_COMPILE = arm-linux-
PWD := $(shell pwd)
modules:
	$(MAKE) CROSS_COMPILE=$(CROSS_COMPILE) -C $(KERNELDIR) M=$(PWD) modules
clean:
	rm -rf *.o *~ core .depend .*.cmd *.ko *.mod.c .tmp_versions Module* modules*
.PHONY: modules clean
else
	obj-m := xx18_infrared.o
endif
