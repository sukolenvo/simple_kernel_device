#include <linux/init.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/semaphore.h>
#include <linux/delay.h>
#include <linux/poll.h>
#include "cpipe.h"

struct ya_pipe {
    char *buffer, *buffer_end, *read_pos, *write_pos;
    struct semaphore lock;
    struct wait_queue_head read_q, write_q;
    struct miscdevice raw_dev;
    struct fasync_struct *async_queue;
};

static ssize_t ya_pipe_read(struct file *f, char __user *buf, size_t count, loff_t *f_pos) {
    struct ya_pipe *dev = f->private_data;
    if (down_interruptible(&dev->lock)) {
        return -ERESTARTSYS;
    }

    while (dev->read_pos == dev->write_pos) {
        up(&dev->lock);
        if (f->f_flags & O_NONBLOCK) {
            return -EAGAIN;
        }
        if (wait_event_interruptible(dev->read_q, (dev->read_pos != dev->write_pos))) {
            return -ERESTARTSYS;
        }
        if (down_interruptible(&dev->lock)) {
            return -ERESTARTSYS;
        }
    }

    if (dev->read_pos < dev->write_pos) {
        size_t available = dev->write_pos - dev->read_pos;
        count = min(count, available);

    } else if (dev->read_pos > dev->write_pos) {
        size_t available = dev->buffer_end - dev->read_pos;
        count = min(count, available);
    } else {
        count = 0;
    }

    if (count > 0) {
        unsigned long not_copied = copy_to_user(buf, dev->read_pos, count);
        if (not_copied) {
            up(&dev->lock);
            return -EFAULT;
        }
        dev->read_pos += count;
        if (dev->read_pos == dev->buffer_end) {
            dev->read_pos = dev->buffer;
        }
    }

    up(&dev->lock);

    if (count > 0) {
        wake_up_interruptible(&dev->write_q);
    }
    return count;
}

static size_t get_available(struct ya_pipe *dev) {
    if (dev->read_pos == dev->write_pos) {
        return dev->buffer_end - dev->buffer - 1;
    }
    if (dev->write_pos < dev->read_pos) {
        return dev->read_pos - dev->write_pos - 1;
    }
    return dev->buffer_end - dev->buffer - (dev->write_pos - dev->read_pos) - 1;
}

static ssize_t ya_pipe_write(struct file *f, const char __user *buffer, size_t count, loff_t *f_pos) {
    struct ya_pipe *dev = f->private_data;
    if (down_interruptible(&dev->lock)) {
        return -ERESTARTSYS;
    }

    size_t available = get_available(dev);
    while (available == 0) {
        char *current_read_pos = dev->read_pos;
        up(&dev->lock);
        if (f->f_flags & O_NONBLOCK) {
            return -EAGAIN;
        }
        if (wait_event_interruptible(dev->write_q, (current_read_pos != dev->read_pos))) {
            return -ERESTARTSYS;
        }
        if (down_interruptible(&dev->lock)) {
            return -ERESTARTSYS;
        }
        available = get_available(dev);
    }
    available = min(available, (size_t) (dev->buffer_end - dev->write_pos));
    count = min(count, available);

    if (count > 0) {
        unsigned long not_copied = copy_from_user(dev->write_pos, buffer, count);
        if (not_copied) {
            up(&dev->lock);
            return -EFAULT;
        }
        dev->write_pos += count;
        if (dev->write_pos == dev->buffer_end) {
            dev->write_pos = dev->buffer;
        }
    }

    up(&dev->lock);
    if (count > 0) {
        wake_up_interruptible(&dev->read_q);
        kill_fasync(&dev->async_queue, SIGIO, POLL_IN);
    }
    return count;
}

static __poll_t ya_pipe_poll(struct file *f, struct poll_table_struct *wait) {
    struct ya_pipe *dev = f->private_data;
    unsigned int mask = 0;

    if (down_interruptible(&dev->lock)) {
        return -ERESTARTSYS;
    }

    poll_wait(f, &dev->read_q, wait);
    poll_wait(f, &dev->write_q, wait);

    if (dev->read_pos != dev->write_pos) {
        mask |= POLLIN;
    }
    if (get_available(dev)) {
        mask |= POLLOUT;
    }

    up(&dev->lock);
    return mask;
}

static int ya_pipe_fasync(int fd, struct file *f, int mode) {
    struct ya_pipe *dev = f->private_data;

    return fasync_helper(fd, f, mode, &dev->async_queue);
}

static int ya_pipe_open(struct inode *f_node, struct file *f) {
    struct miscdevice *dev = f->private_data;
    struct ya_pipe *ya_dev = container_of(dev, struct ya_pipe, raw_dev);
    f->private_data = ya_dev;
    return 0;
}

static int ya_pipe_release(struct inode* f_node, struct file *f) {
    struct ya_pipe *dev = f->private_data;
    if (dev->async_queue) {
        if (down_interruptible(&dev->lock)) {
            return -ERESTARTSYS;
        }
        fasync_helper(-1, f, 0, &dev->async_queue);
        up(&dev->lock);
    }
    return 0;
}

static struct file_operations ya_pipe_fops = {
    .read = ya_pipe_read,
    .write = ya_pipe_write,
    .open = ya_pipe_open,
    .release = ya_pipe_release,
    .poll = ya_pipe_poll,
    .fasync = ya_pipe_fasync,
};

static struct ya_pipe **devs = NULL;

void ya_pipe_cleanup(void) {
    if (devs) {
        if (devs[0]) {
            wake_up_all(&devs[0]->read_q);
            wake_up_all(&devs[0]->write_q);
            while (waitqueue_active(&devs[0]->read_q)) {
                msleep(1);
            }
            while (waitqueue_active(&devs[0]->write_q)) {
                msleep(1);
            }
            if (devs[0]->buffer) {
                kfree(devs[0]->buffer);
                devs[0]->buffer = NULL;
            }
            if (devs[0]->raw_dev.this_device) {
                misc_deregister(&devs[0]->raw_dev);
                memset(&devs[0]->raw_dev, 0, sizeof(struct miscdevice));
            }
            kfree(devs[0]);
            devs[0] = NULL;
        }
        kfree(devs);
        devs = NULL;
    }
}

int __init ya_pipe_init(struct module *this_module) {
    int err = 0;
    ya_pipe_fops.owner = this_module;
    devs = kmalloc(sizeof(struct ya_pipe *), GFP_KERNEL);
    if (!devs) {
        err = -ENOMEM;
        goto out;
    }
    memset(devs, 0, sizeof(struct ya_pipe *));
    devs[0] = kmalloc(sizeof(struct ya_pipe), GFP_KERNEL);
    if (!devs[0]) {
        err = -ENOMEM;
        goto out;
    }
    memset(devs[0], 0, sizeof(struct ya_pipe));
    sema_init(&devs[0]->lock, 1);
    init_waitqueue_head(&devs[0]->read_q);
    init_waitqueue_head(&devs[0]->write_q);
    size_t buffer_size = 100;
    devs[0]->buffer = kmalloc(buffer_size, GFP_KERNEL);
    if (!devs[0]->buffer) {
        err = -ENOMEM;
        goto out;
    }
    devs[0]->buffer_end = devs[0]->buffer + buffer_size;
    devs[0]->read_pos = devs[0]->write_pos = devs[0]->buffer;
    devs[0]->raw_dev.minor = MISC_DYNAMIC_MINOR;
    devs[0]->raw_dev.name = "cpipe";
    devs[0]->raw_dev.fops = &ya_pipe_fops;

    err = misc_register(&devs[0]->raw_dev);
    if (err) {
        goto out;
    }
    return 0;
    out:
      ya_pipe_cleanup();
      return err;
}