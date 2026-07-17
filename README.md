## About

This repository contains my hands-on exercises and experiments based on the book (Linux Device Drivers)[https://lwn.net/Kernel/LDD3/].

C code from the book is heavily adopted to my style and goals. Its also modernised to target kernel 7.0 (instead of 2.6).

All devices are also written using Rust kernel api (if available) with fallback to raw bindings.

### Contents

* Char device (/dev/cskull, /dev/rskull) with data buffe (dynamically allocated linked list), supports [llseek](https://man7.org/linux/man-pages/man2/_llseek.2.html), [IOCTL](https://man7.org/linux/man-pages/man2/ioctl.2.html), [mmap](https://man7.org/linux/man-pages/man2/mmap.2.html) and [AIO read](https://man7.org/linux/man-pages/man2/io_setup.2.html);
* Proc endpoint (/proc/cskull, /proc/rskull) that prints state of the device storage;
* Pipe device (/dev/cpipe, /dev/rpipe) with support for Blocking and Non-Blocking read/writes, [fasync()](https://man7.org/linux/man-pages/man2/fsync.2.html) notifications, [poll()](https://man7.org/linux/man-pages/man2/poll.2.html)
* New bus type (cbus) with root hub. All device and drivers belong to the hub (cskull devices have custom attribute mem_layout):

```bash
$ tree /sys/bus/cbus/
/sys/bus/cbus/
├── devices
│   ├── cbus_root -> ../../../devices/cbus_root
│   ├── cpipe0 -> ../../../devices/cbus_root/cpipe0
│   ├── cskull1 -> ../../../devices/cbus_root/cskull1
│   ├── cskull2 -> ../../../devices/cbus_root/cskull2
│   ├── cskull3 -> ../../../devices/cbus_root/cskull3
│   └── cskull4 -> ../../../devices/cbus_root/cskull4
├── drivers
│   ├── cpipe_drv
│   │   ├── bind
│   │   ├── cpipe0 -> ../../../../devices/cbus_root/cpipe0
│   │   ├── module -> ../../../../module/cskull_mod
│   │   ├── uevent
│   │   └── unbind
│   └── cskull_drv
│       ├── bind
│       ├── cskull1 -> ../../../../devices/cbus_root/cskull1
│       ├── cskull2 -> ../../../../devices/cbus_root/cskull2
│       ├── cskull3 -> ../../../../devices/cbus_root/cskull3
│       ├── cskull4 -> ../../../../devices/cbus_root/cskull4
│       ├── module -> ../../../../module/cskull_mod
│       ├── uevent
│       └── unbind
├── drivers_autoprobe
├── drivers_probe
└── uevent

$ tree -I power /sys/devices/cbus_root/
/sys/devices/cbus_root/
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