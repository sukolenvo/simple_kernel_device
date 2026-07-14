#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/semaphore.h>
#include <linux/delay.h>
#include <linux/poll.h>
#include "cpipe.h"
#include "cbus.h"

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
    .owner = THIS_MODULE,
    .read = ya_pipe_read,
    .write = ya_pipe_write,
    .open = ya_pipe_open,
    .release = ya_pipe_release,
    .poll = ya_pipe_poll,
    .fasync = ya_pipe_fasync,
};

static struct ya_pipe_state {
    bool driver_registered;
    bool device_registered;
};

static struct ya_pipe_state state = {};

static int ya_pipe_probe(struct cbus_device *dev) {
    int err = 0;
    struct ya_pipe *pipe_dev = kmalloc(sizeof(struct ya_pipe), GFP_KERNEL);
    if (!pipe_dev) {
        pr_alert("Failed to allocate memory for pipe device\n");
        return -ENOMEM;
    }
    memset(pipe_dev, 0, sizeof(struct ya_pipe));
    sema_init(&pipe_dev->lock, 1);
    init_waitqueue_head(&pipe_dev->read_q);
    init_waitqueue_head(&pipe_dev->write_q);
    size_t buffer_size = 100;
    pipe_dev->buffer = kmalloc(buffer_size, GFP_KERNEL);
    if (!pipe_dev->buffer) {
        kfree(pipe_dev);
        return -ENOMEM;
    }
    pipe_dev->buffer_end = pipe_dev->buffer + buffer_size;
    pipe_dev->read_pos = pipe_dev->write_pos = pipe_dev->buffer;
    pipe_dev->raw_dev.minor = MISC_DYNAMIC_MINOR;
    pipe_dev->raw_dev.name = "cpipe";
    pipe_dev->raw_dev.fops = &ya_pipe_fops;
    pipe_dev->raw_dev.parent = &dev->kdev;

    err = misc_register(&pipe_dev->raw_dev);
    if (err) {
        kfree(pipe_dev->buffer);
        kfree(pipe_dev);
        return -EINVAL;
    }
    dev_set_drvdata(&dev->kdev, pipe_dev);
    return 0;
}

static int ya_pipe_remove(struct cbus_device *dev) {
    struct ya_pipe *pipe_dev = dev_get_drvdata(&dev->kdev);
    if (pipe_dev) {
        wake_up_all(&pipe_dev->read_q);
        wake_up_all(&pipe_dev->write_q);
        while (waitqueue_active(&pipe_dev->read_q)) {
            msleep(1);
        }
        while (waitqueue_active(&pipe_dev->write_q)) {
            msleep(1);
        }
        kfree(pipe_dev->buffer);
        misc_deregister(&pipe_dev->raw_dev);
        kfree(pipe_dev);
        dev_set_drvdata(&dev->kdev, NULL);
    }
    return 0;
}

static struct cbus_driver driver = {
    .name = "cpipe",
    .module = THIS_MODULE,
    .probe = &ya_pipe_probe,
    .remove = &ya_pipe_remove,
};

static struct cbus_device cbus_device = {
    .type = "cpipe",
};

void ya_pipe_cleanup(void) {
    if (state.device_registered) {
        unregister_cbus_device(&cbus_device);
        state.device_registered = false;
    }
    if (state.driver_registered) {
        unregister_cbus_driver(&driver);
        state.driver_registered = false;
    }
}

int ya_pipe_init(void) {
    int err = register_cbus_driver(&driver);
    if (err) {
        pr_alert("Failed to register pipe driver %d\n", err);
        return err;
    }
    err = register_cbus_device(&cbus_device);
    if (err) {
        pr_alert("Failed to register pipe cbus device %d\n", err);
        ya_pipe_cleanup();
        return err;
    }
    state.device_registered = true;
    return err;
}