#define KERNEL 1

#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/slab.h>
#include <linux/semaphore.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <asm/uaccess.h>
#include "dev_ioctl.h"
#include "cpipe.h"


static const int dev_count = 4;
static const int quantum = 128;
static const int qset = 4;

static int dev_major = 0;
module_param(dev_major, int, S_IRUGO);

struct scull_qset {
  void **data;
  struct scull_qset *next;
};

struct scull_dev {
  unsigned long size;
  struct semaphore lock;
  struct scull_qset *data;
  struct cdev cdev;
};


static struct scull_qset* scull_follow(struct scull_dev *dev, int i)
{
  struct scull_qset *it = dev->data;
  while (it && i > 0) {
    it = it->next;
    --i;
  }
  return it;
}

static ssize_t scull_read(struct file *f, char __user *buffer, size_t count, loff_t *f_pos)
{
  struct scull_dev *dev = f->private_data;
  struct scull_qset *curr;
  int itemsize = quantum * qset;
  int item, s_pos, q_pos, rest;
  ssize_t retval = 0;
  if (down_interruptible(&dev->lock)) {
    return -ERESTARTSYS;
  }
  if (*f_pos >= dev->size) 
    goto out;
  if (*f_pos + count > dev->size)
    count = dev->size - *f_pos;
  
  item = (long) *f_pos / itemsize;
  rest = (long) *f_pos % itemsize;
  s_pos = rest / quantum;
  q_pos = rest % quantum;

  curr = scull_follow(dev, item);

  if (curr == NULL || !curr->data || !curr->data[s_pos])
    goto out;

  if (count > quantum - q_pos)
    count = quantum - q_pos;

  if (copy_to_user(buffer, curr->data[s_pos] + q_pos, count)) {
    retval = -EFAULT;
    goto out;
  }

  *f_pos += count;
  retval = count;

  out:
    up(&dev->lock);
    return retval;
}

static ssize_t scull_write(struct file *f, const char __user *buffer, size_t count, loff_t *f_pos)
{
  struct scull_dev *dev = f->private_data;
  int setsize = quantum * qset;
  ssize_t retval = -ENOMEM;
  struct scull_qset *curr;
  int idx, chunk_idx, chunk_pos;

  if (*f_pos > dev->size) {
    return -EFAULT;
  }

  if (down_interruptible(&dev->lock)) {
    return -ERESTARTSYS;
  }

  if (f->f_flags & O_APPEND) {
    *f_pos = dev->size;
  }

  if (!dev->data) {
    dev->data = kmalloc(sizeof(struct scull_qset), GFP_KERNEL);
    if (!dev->data) {
      retval = -ENOMEM;
      goto out;
    }
    memset(dev->data, 0, sizeof(struct scull_qset));
  }

  curr = dev->data;
  for (idx = *f_pos / setsize; idx > 0; --idx) {
    if (!curr->next) {
      curr->next = kmalloc(sizeof(struct scull_qset), GFP_KERNEL);
      if (!curr->next) {
        retval = -ENOMEM;
        goto out;
      }
      memset(curr->next, 0, sizeof(struct scull_qset));
    }
    curr = curr->next;
  }

  if (!curr->data) {
    curr->data = kmalloc(qset * sizeof(void*), GFP_KERNEL);
    if (!curr->data) {
      retval = -ENOMEM;
      goto out;
    }
    memset(curr->data, 0, qset * sizeof(void*));
  }

  chunk_idx = (*f_pos % setsize) / quantum;

  if (!curr->data[chunk_idx]) {
    curr->data[chunk_idx] = kmalloc(quantum, GFP_KERNEL);
    if (!curr->data[chunk_idx]) {
      retval = -ENOMEM;
      goto out;
    }
    memset(curr->data[chunk_idx], 0, quantum);
  }

  chunk_pos = *f_pos % quantum;
  if (count > quantum - chunk_pos) {
    count = quantum - chunk_pos;
  }

  if (copy_from_user(curr->data[chunk_idx] + chunk_pos, buffer, count)) {
    retval = -EFAULT;
    goto out;
  }
  *f_pos += count;
  retval = count;

  if (dev->size < *f_pos) {
    dev->size = *f_pos;
  }

  out:
    up(&dev->lock);
    return retval;
}

static void scull_trim(struct scull_dev *dev)
{
  struct scull_qset *next, *curr;
  int i;
  for (curr = dev->data; curr; curr = next)
  {
    if (curr->data) {
      for (i = 0; i < qset; ++i) 
        kfree(curr->data[i]);
      kfree(curr->data);
      curr->data = NULL;
    }
    next = curr->next;
    kfree(curr);
  }
  dev->size = 0;
  dev->data = NULL;
}

static int scull_open(struct inode *file_node, struct file* f)
{
  struct scull_dev *dev;
  dev = container_of(file_node->i_cdev, struct scull_dev, cdev);
  f->private_data = dev;
  if (f->f_flags & O_TRUNC) {
    if (down_interruptible(&dev->lock)) {
      return -ERESTARTSYS;
    }
    scull_trim(dev);
    up(&dev->lock);
  }
  return 0;
}

static int scull_release(struct inode* file_node, struct file *f)
{
  return 0;
}

static loff_t scull_llseek(struct file *f, loff_t f_pos, int whence)
{
  struct scull_dev * dev = f->private_data;
  loff_t pos = f_pos;
  if (whence == SEEK_SET) {
    pos = f_pos;
  } else if (whence == SEEK_CUR) {
    pos = f->f_pos + f_pos;
  } else if (whence == SEEK_END) {
    pos = dev->size + f_pos;
  }
  if (pos < 0) {
    pos = 0;
  }
  if (pos > dev->size) {
    pos = dev->size;
  }
  f->f_pos = pos;
  return pos;
}

struct file_operations fops = {
  .owner = THIS_MODULE,
  .llseek = scull_llseek,
  .read = scull_read,
  .write = scull_write,
  .open = scull_open,
  .release = scull_release,
  .unlocked_ioctl = ya_ioctl,
};

static int scull_setup_cdev(struct scull_dev *dev, dev_t dev_base, int index)
{
  int err, devno = MKDEV(MAJOR(dev_base), index);
  cdev_init(&dev->cdev, &fops);
  dev->cdev.owner = THIS_MODULE;
  dev->cdev.ops = &fops;
  err = cdev_add(&dev->cdev, devno, 1);
  if (err)
    pr_alert("Error %d adding device %d", err, index);
  return err;
}

static struct scull_dev **devs = NULL;
static dev_t dev_no = 0;
static struct proc_dir_entry* proc_entry = NULL;

static void scull_cleanup(void) {
  if (devs) {
    for (int i = 0; i < dev_count; ++i) {
      if (devs[i]) {
        cdev_del(&devs[i]->cdev);
        kfree(devs[i]);
        devs[i] = NULL;
      }
    }
    kfree(devs);
    devs = NULL;
  }
  if (dev_no) {
    unregister_chrdev_region(dev_no, dev_count);
    dev_no = 0;
  }
  if (proc_entry) {
    remove_proc_entry("cskull", proc_entry);
    proc_entry = NULL;
  }
  ya_pipe_cleanup();
}

static void *scull_seq_start(struct seq_file *s, loff_t *pos)
{
  if (*pos >= dev_count) {
    return NULL;
  }
  return devs + *pos;
}

static void *scull_seq_next(struct seq_file *s, void *data, loff_t *pos)
{
  (*pos)++;
  if (*pos >= dev_count) {
    return NULL;
  }
  return devs + *pos;
}

static void scull_seq_stop(struct seq_file *s, void *data) {}

static int scull_seq_show(struct seq_file *s, void *data) {
  struct scull_dev *dev = *(struct scull_dev **) data;
  struct scull_qset *it;
  int i;

  if (down_interruptible(&dev->lock)) {
    return -ERESTARTSYS;
  }
  seq_printf(s, "\nDevice %i: size %li\n", (int) ((struct scull_dev **)data - devs), dev->size);
  for (it = dev->data; it; it = it->next) {
    seq_printf(s, " node at %p, data at %p\n", it, it->data);
    if (it->data && !it->next) {
      for (i = 0; i < qset; ++i) {
        if (it->data[i]) {
          seq_printf(s, "    %4i: %8p\n", i, it->data[i]);
        }
      }
    }
  }

  up(&dev->lock);
  return 0;
}

static struct seq_operations scull_seq_ops = {
  .start = scull_seq_start,
  .next = scull_seq_next,
  .stop = scull_seq_stop,
  .show = scull_seq_show
};


static int __init sample_init(void)
{
  pr_alert("cskull init\n");
  ya_pipe_init(THIS_MODULE);
  int err = 0, i;
  if (dev_major) {
    dev_t dev_request = MKDEV(dev_major, 0);
    err = register_chrdev_region(dev_request, dev_count, "cskull");
    if (!err) {
      dev_no = dev_request;
    }
  } else {
    err = alloc_chrdev_region(&dev_no, 0, dev_count, "cskull");
  }
  if (err) {
    goto out;
  }
  pr_alert("Registered device number %d\n", MAJOR(dev_no));
  devs = kmalloc(dev_count * sizeof(struct scull_dev*), GFP_KERNEL);
  if (!devs) {
    err = -ENOMEM;
    goto out;
  }
  memset(devs, 0, dev_count * sizeof(struct scull_dev*));
  for (i = 0; i < dev_count; ++i) {
    struct scull_dev *dev = kmalloc(sizeof(struct scull_dev), GFP_KERNEL);
    if (!dev) {
      err = -ENOMEM;
      goto out;
    }
    memset(dev, 0, sizeof(struct scull_dev));
    sema_init(&dev->lock, 1);
    err = scull_setup_cdev(dev, dev_no, i);
    if (err) {
      goto out;
    }
    devs[i] = dev;
  }
  proc_entry = proc_create_seq("cskull", 0, NULL, &scull_seq_ops);

  return 0;

  out:
    scull_cleanup();
    return err;
}

static void __exit sample_exit(void)
{
  pr_alert("cskull exit\n");
  scull_cleanup();

}

module_init(sample_init);
module_exit(sample_exit);

MODULE_LICENSE("GPL");
