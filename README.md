## About

This repository contains my hands-on exercises and experiments based on the book (Linux Device Drivers)[https://lwn.net/Kernel/LDD3/].

C code from the book is heavily adopted to my style and goals. Its also modernised to target kernel 7.0 (instead of 2.6).

All devices are also written using Rust kernel api (if available) with fallback to raw bindings.

### Contents

* Char device (/dev/cskull, /dev/rskull) with data buffer (dynamically allocated linked list), supports [llseek](https://man7.org/linux/man-pages/man2/_llseek.2.html), [IOCTL](https://man7.org/linux/man-pages/man2/ioctl.2.html), [mmap](https://man7.org/linux/man-pages/man2/mmap.2.html) and [AIO read](https://man7.org/linux/man-pages/man2/io_setup.2.html);
* Proc endpoint (/proc/cskull, /proc/rskull) that prints state of the device storage;
* Pipe device (/dev/cpipe, /dev/rpipe) with support for Blocking and Non-Blocking read/writes, [fasync()](https://man7.org/linux/man-pages/man2/fsync.2.html) notifications, [poll()](https://man7.org/linux/man-pages/man2/poll.2.html)
* Block device /dev/cblk

```bash
fdisk -l /dev/cblk  
Disk /dev/cblk: 1 GiB, 1073741824 bytes, 262144 sectors
Units: sectors of 1 * 4096 = 4096 bytes
Sector size (logical/physical): 4096 bytes / 4096 bytes
I/O size (minimum/optimal): 4096 bytes / 4096 bytes
```
* New bus type (cbus) with root hub. All device and drivers belong to the hub (cskull devices have custom attribute mem_layout):

```bash
$ tree -I 'bind|unbind' /sys/bus/cbus/
/sys/bus/cbus/
├── devices
│   ├── cblk1 -> ../../../devices/cbus_root/cblk1
│   ├── cbus_root -> ../../../devices/cbus_root
│   ├── cpipe0 -> ../../../devices/cbus_root/cpipe0
│   ├── cskull2 -> ../../../devices/cbus_root/cskull2
│   ├── cskull3 -> ../../../devices/cbus_root/cskull3
│   ├── cskull4 -> ../../../devices/cbus_root/cskull4
│   └── cskull5 -> ../../../devices/cbus_root/cskull5
├── drivers
│   ├── cblk_drv
│   │   ├── cblk1 -> ../../../../devices/cbus_root/cblk1
│   │   ├── module -> ../../../../module/cdev_mod
│   │   └── uevent
│   ├── cpipe_drv
│   │   ├── cpipe0 -> ../../../../devices/cbus_root/cpipe0
│   │   ├── module -> ../../../../module/cdev_mod
│   │   └── uevent
│   └── cskull_drv
│       ├── cskull2 -> ../../../../devices/cbus_root/cskull2
│       ├── cskull3 -> ../../../../devices/cbus_root/cskull3
│       ├── cskull4 -> ../../../../devices/cbus_root/cskull4
│       ├── cskull5 -> ../../../../devices/cbus_root/cskull5
│       ├── module -> ../../../../module/cdev_mod
│       └── uevent
├── drivers_autoprobe
├── drivers_probe
└── uevent

$ tree -I power /sys/devices/cbus_root/
/sys/devices/cbus_root/
├── cblk1
│   ├── block
│   │   └── cblk
│   │       ├── bdi -> ../../../../virtual/bdi/259:0
│   │       ├── device -> ../../../cblk1
│   │       ├── mq
│   │       │   └── 0
│   │       │       ├── cpu0
│   │       │       ├── cpu1
│   │       │       ├── cpu2
│   │       │       ├── cpu3
│   │       │       ├── cpu_list
│   │       │       ├── nr_reserved_tags
│   │       │       └── nr_tags
│   │       ├── subsystem -> ../../../../../class/block
│   │       ...  
│   ├── driver -> ../../../bus/cbus/drivers/cblk_drv
│   ├── subsystem -> ../../../bus/cbus
│   └── uevent
├── cpipe0
│   ├── driver -> ../../../bus/cbus/drivers/cpipe_drv
│   ├── misc
│   │   └── cpipe
│   │       ├── dev
│   │       ├── device -> ../../../cpipe0
│   │       ├── subsystem -> ../../../../../class/misc
│   │       └── uevent
│   ├── subsystem -> ../../../bus/cbus
│   └── uevent
├── cskull1
│   ├── driver -> ../../../bus/cbus/drivers/cskull_drv
│   ├── mem_layout
│   ├── misc
│   │   └── cskull1
│   │       ├── dev
│   │       ├── device -> ../../../cskull1
│   │       ├── subsystem -> ../../../../../class/misc
│   │       └── uevent
│   ├── subsystem -> ../../../bus/cbus
│   └── uevent
├── cskull2
│   ├── driver -> ../../../bus/cbus/drivers/cskull_drv
│   ├── mem_layout
│   ├── misc
│   │   └── cskull2
│   │       ├── dev
│   │       ├── device -> ../../../cskull2
│   │       ├── subsystem -> ../../../../../class/misc
│   │       └── uevent
│   ├── subsystem -> ../../../bus/cbus
│   └── uevent
│   ...
```
