#define KERNEL 1

#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/semaphore.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <asm/uaccess.h>
#include <linux/mm.h>
#include <linux/uio.h>
#include "dev_ioctl.h"
#include "cpipe.h"
#include "cbus.h"
#include "cblk.h"


static const int quantum = PAGE_SIZE;
static const int qset = 4;

struct scull_qset {
  void **data;
  struct scull_qset *next;
};

struct scull_dev {
  unsigned long size;
  struct semaphore lock;
  struct scull_qset *data;
  struct miscdevice miscdev;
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
  pr_alert("Performing plan read()\n");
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
    struct page* page = alloc_page(GFP_KERNEL | __GFP_ZERO);
    if (!page) {
      retval = -ENOMEM;
      goto out;
    }
    curr->data[chunk_idx] = page_to_virt(page);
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
        free_page((unsigned long) curr->data[i]);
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
  struct miscdevice *raw_dev = f->private_data;
  struct scull_dev *dev = container_of(raw_dev, struct scull_dev, miscdev);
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


static vm_fault_t scull_mmap_fault(struct vm_fault *vmf) {
  unsigned long start = vmf->pgoff << PAGE_SHIFT + vmf->address - vmf->vma->vm_start;
  struct scull_dev *dev = vmf->vma->vm_private_data;

  down(&dev->lock);
  if (start >= dev->size) {
    up(&dev->lock);
    return VM_FAULT_NOPAGE | VM_FAULT_SIGBUS;
  }

  struct scull_qset *it = dev->data;
  unsigned long pos = start / (quantum * qset);
  while (pos > 0) {
    if (it) {
      it = it->next;
    }
  }

  int qset_pos = start / quantum % qset;

  if (it && it ->data && it->data[qset_pos]) {
    struct page *page = virt_to_page(it->data[qset_pos]);
    if (page) {
      get_page(page);
      vmf->page = page;
      up(&dev->lock);
      return 0;
    }
  }

  up(&dev->lock);
  return VM_FAULT_NOPAGE | VM_FAULT_SIGBUS;
}

static struct vm_operations_struct mmap_ops = {
  .fault = &scull_mmap_fault,
};

static int scull_mmap(struct file *f, struct vm_area_struct *vmas) {
  vmas->vm_ops = &mmap_ops;
  vmas->vm_private_data = f->private_data;
  vm_flags_set(vmas, VM_DONTEXPAND);
  return 0;
}

static struct scull_aio_work {
  struct work_struct executor;
  struct kiocb *iocb;
  int count;
  struct iov_iter iov;
};

static void scull_do_read_iter_async(struct work_struct *executor) {
  pr_alert("Performing async AIO read\n");
  struct scull_aio_work *work = container_of(executor, struct scull_aio_work, executor);
  struct scull_dev *dev = work->iocb->ki_filp->private_data;
  size_t count = iov_iter_count(&work->iov);
  struct scull_qset *curr;
  int itemsize = quantum * qset;
  int item, s_pos, q_pos, rest;

  down(&dev->lock);
    loff_t pos = work->iocb->ki_pos;
    if (pos >= dev->size) {
      up(&dev->lock);
      work->iocb->ki_complete(work->iocb, 0);
      return;
    }
    if (pos + count > dev->size) {
      count = dev->size - pos;
    }

    item = (long) pos / itemsize;
    rest = (long) pos % itemsize;
    s_pos = rest / quantum;
    q_pos = rest % quantum;
    curr = scull_follow(dev, item);

    if (curr == NULL || !curr->data || !curr->data[s_pos]) {
      up(&dev->lock);
      return;
    }

    if (count > quantum - q_pos) {
      count = quantum - q_pos;
    }

    size_t copied = copy_to_iter(curr->data[s_pos], count, &work->iov);
    work->iocb->ki_pos += copied;
    work->iocb->ki_complete(work->iocb, copied);
    up(&dev->lock);
    kfree(executor);
    pr_alert("Completed async AIO read\n");
}

static ssize_t scull_read_iter(struct kiocb *iocb, struct iov_iter *iov) {
  size_t count = iov_iter_count(iov);
  struct scull_qset *curr;
  struct scull_aio_work *aio_work;
  struct scull_dev *dev = iocb->ki_filp->private_data;
  int itemsize = quantum * qset;
  int item, s_pos, q_pos, rest;
  pr_alert("Received AIO request to read %d bytes\n", count);

  if (count == 0) {
    return -EINVAL;
  }

  if (down_interruptible(&dev->lock)) {
    return -ERESTARTSYS;
  }

  if (is_sync_kiocb(iocb)) {
    pr_alert("Performing synchronous AIO read\n");
    loff_t pos = iocb->ki_pos;
    if (pos >= dev->size) {
      up(&dev->lock);
      return 0;
    }
    if (pos + count > dev->size) {
      count = dev->size - pos;
    }

    item = (long) pos / itemsize;
    rest = (long) pos % itemsize;
    s_pos = rest / quantum;
    q_pos = rest % quantum;
    curr = scull_follow(dev, item);

    if (curr == NULL || !curr->data || !curr->data[s_pos]) {
      up(&dev->lock);
      return 0;
    }

    if (count > quantum - q_pos) {
      count = quantum - q_pos;
    }

    size_t copied = copy_to_iter(curr->data[s_pos], count, iov);
    iocb->ki_pos += copied;
    up(&dev->lock);
    return copied;
  }
  up(&dev->lock);

  aio_work = kzalloc(sizeof(struct scull_aio_work), GFP_KERNEL);
  if (!aio_work) {
    return -ENOMEM;
  }

  aio_work->iocb = iocb;
  aio_work->count = count;
  aio_work->iov = *iov;
  INIT_WORK(&aio_work->executor, scull_do_read_iter_async);
  schedule_work(&aio_work->executor);
  return -EIOCBQUEUED;
}

static ssize_t scull_write_iter(struct kiocb *kiocb, struct iov_iter *iov) {
  return 0;
}

struct file_operations fops = {
  .owner = THIS_MODULE,
  .llseek = scull_llseek,
  .read = scull_read,
  .write = scull_write,
  .open = scull_open,
  .release = scull_release,
  .unlocked_ioctl = ya_ioctl,
  .mmap = scull_mmap,
  .read_iter = scull_read_iter,
  // .write_iter = scull_write_iter,
};

static struct proc_dir_entry* proc_entry = NULL;

static void *scull_seq_start(struct seq_file *s, loff_t *pos)
{
  if (*pos >= 10) {
    return NULL;
  }
  return (void *) *pos + 1;
}

static void *scull_seq_next(struct seq_file *s, void *data, loff_t *pos)
{
  (*pos)++;
  if (*pos >= 10) {
    return NULL;
  }
  return (void *) *pos;
}

static void scull_seq_stop(struct seq_file *s, void *data) {}

static int scull_seq_show(struct seq_file *s, void *data) {
  seq_printf(s, "Item %d\n", *(int *)data);
  return 0;
}

static struct seq_operations scull_seq_ops = {
  .start = scull_seq_start,
  .next = scull_seq_next,
  .stop = scull_seq_stop,
  .show = scull_seq_show
};

static void cskull_free(struct scull_dev *dev) {
  if (dev->miscdev.this_device) {
    misc_deregister(&dev->miscdev);
    memset(&dev->miscdev, 0, sizeof(struct miscdevice));
  }
  scull_trim(dev);
  kfree(dev);
}

static int cskull_probe(struct cbus_device *cbus_dev) {
  int err = 0;
  struct scull_dev *cdev = kmalloc(sizeof(struct scull_dev), GFP_KERNEL);
  if (!cdev) {
    pr_alert("Failed to allocate cskull device\n");
    return -ENOMEM;
  }
  memset(cdev, 0, sizeof(struct scull_dev));
  sema_init(&cdev->lock, 1);
  
  cdev->miscdev.minor = MISC_DYNAMIC_MINOR;
  cdev->miscdev.name = dev_name(&cbus_dev->kdev);
  cdev->miscdev.fops = &fops;
  cdev->miscdev.parent = &cbus_dev->kdev;
  err = misc_register(&cdev->miscdev);
  if (err) {
    pr_alert("Error %d adding cskull miscdevice\n", err);
    goto cleanup;
  }
  dev_set_drvdata(&cbus_dev->kdev, cdev);
  return 0;
  cleanup:
    cskull_free(cdev);
    return -EINVAL;
}


static int cskull_remove(struct cbus_device *dev) {
  struct scull_dev *cdev = dev_get_drvdata(&dev->kdev);
  if (cdev) {
    cskull_free(cdev);
    dev_set_drvdata(&dev->kdev, NULL);
  }
  return 0;
}

static struct cbus_driver driver = {
  .name = "cskull",
  .module = THIS_MODULE,
  .probe = &cskull_probe,
  .remove = &cskull_remove,
};

static int dev_count = 4;
static struct cbus_device **cbus_devs = NULL;

static struct cskull_state {
  bool driver_registered;
};

static struct cskull_state state = {};

static ssize_t mem_layout_show(struct device *raw_dev, struct device_attribute *, char *buf) {
  struct scull_dev *dev = dev_get_drvdata(raw_dev);
  if (!dev) {
    return 0;
  }
  struct scull_qset *it;
  int i;
  ssize_t len = 0;

  if (down_interruptible(&dev->lock)) {
    return -ERESTARTSYS;
  }
  len += snprintf(buf + len, PAGE_SIZE - len, "\nDevice size %li\n", dev->size);
  for (it = dev->data; it; it = it->next) {
    len += snprintf(buf + len, PAGE_SIZE - len, " node at %p, data at %p\n", it, it->data);
    if (it->data && !it->next) {
      for (i = 0; i < qset; ++i) {
        if (it->data[i]) {
          len += snprintf(buf + len, PAGE_SIZE - len, "    %4i: %8p\n", i, it->data[i]);
        }
      }
    }
  }

  up(&dev->lock);
  return len;
}

DEVICE_ATTR_ADMIN_RO(mem_layout);

static void cskull_cleanup(void) {

  if (proc_entry) {
      remove_proc_entry("cskull", NULL);
      proc_entry = NULL;
  }

  if (cbus_devs) {
    for (int i = 0; i < dev_count; ++i) {
      if (cbus_devs[i]) {
        device_remove_file(&cbus_devs[i]->kdev, &dev_attr_mem_layout);
        device_remove_file(&cbus_devs[i]->kdev, &dev_attr_mem_layout); // file registration may fail - remove it twice to ensure operation is safe to run when not registered
        unregister_cbus_device(cbus_devs[i]);
        kfree(cbus_devs[i]);
        cbus_devs[i] = NULL;
      }
    }
    kfree(cbus_devs);
    cbus_devs = NULL;
  }
  if (state.driver_registered) {
    unregister_cbus_driver(&driver);
    state.driver_registered = false;
  }
  cblk_cleanup();
  ya_pipe_cleanup();
  cbus_release();    
}

static int cskull_init(void) {
  int err = register_cbus_driver(&driver);
  if (err) {
    pr_alert("Failed to register cskull driver %d\n", err);
    return err;
  }
  state.driver_registered = true;
  cbus_devs = kmalloc(dev_count * sizeof(struct cbus_device *), GFP_KERNEL);
  if (!cbus_devs) {
    pr_alert("Failed to allocate cskull devices\n");
    return -ENOMEM;
  }
  memset(cbus_devs, 0, dev_count * sizeof(struct cbus_device*));
  for (int i = 0; i < dev_count; ++i) {
    cbus_devs[i] = kmalloc(sizeof(struct cbus_device), GFP_KERNEL);
    if (!cbus_devs[i]) {
      pr_alert("Failed to allocate cskull device\n");
      return -ENOMEM;
    }
    memset(cbus_devs[i], 0, sizeof(struct cbus_device));
    cbus_devs[i]->type = "cskull";
    err = register_cbus_device(cbus_devs[i]);
    if (err) {
      pr_alert("Failed to register cskull cbus device %d \n", err);
      kfree(cbus_devs[i]);
      cbus_devs[i] = NULL;
      return err;
    }
    int result = device_create_file(&cbus_devs[i]->kdev, &dev_attr_mem_layout);
    if (result != 0) {
      pr_warn("Failed to create cskull device attribute %d\n", result);
    }
  }
  return 0;
}

static int __init sample_init(void)
{
  pr_alert("cskull init\n");
  int err = 0;
  err = cbus_register();
  if (err) {
    goto out;
  }
  err = ya_pipe_init();
  if (err) {
    goto out;
  }
  err = cblk_init();
  if (err) {
    goto out;
  }
  err = cskull_init();
  if (err) {
    goto out;
  }

  proc_entry = proc_create_seq("cskull", 0, NULL, &scull_seq_ops);

  return 0;

  out:
    cskull_cleanup();
    return err;
}

static void __exit sample_exit(void)
{
  pr_alert("cskull exit\n");
  cskull_cleanup();
}

module_init(sample_init);
module_exit(sample_exit);

MODULE_LICENSE("GPL");
