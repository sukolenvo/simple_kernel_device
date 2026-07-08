## About

This repository contains my hands-on exercises and experiments based on the book (Linux Device Drivers)[https://lwn.net/Kernel/LDD3/].

C code from the book is heavily adopted to my style and goals. Its also modernised to target kernel 7.0 (instead of 2.6).

All devices are also written using Rust kernel api (if available) with fallback to raw bindings.

### Contents

* Simple device (/dev/cskull, /dev/rskull) based on SCULL (Simple Kernel Utility for Loading Localities). Data is stored in dynamically allocated linked list, supports [llseek](https://man7.org/linux/man-pages/man2/_llseek.2.html) and [IOCTL](https://man7.org/linux/man-pages/man2/ioctl.2.html);
* Proc endpoint (/proc/cskull, /proc/rskull) that prints state of the device storage;
* Pipe device (/dev/cpipe, /dev/rpipe) with support for Blocking and Non-Blocking read/writes, [fasync()](https://man7.org/linux/man-pages/man2/fsync.2.html) notifications, [poll()](https://man7.org/linux/man-pages/man2/poll.2.html)