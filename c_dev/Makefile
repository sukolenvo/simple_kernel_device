obj-m += cdev_mod.o
cdev_mod-y := cskull.o cpipe.o cbus.o cblk.o

all:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean
