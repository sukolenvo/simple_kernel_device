#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/hdreg.h>
#include "cblk.h"
#include "cbus.h"

static const u64 CAPACITY = 1024 * 1024 * 1024;

struct cblk_dev {
    struct gendisk *_kdisk;
    void *storage;
};

static int cblk_getgeo(struct gendisk *disk, struct hd_geometry *geometry) {
    geometry->cylinders = (CAPACITY / PAGE_SIZE) >> 6;
    geometry->heads = 4;
    geometry->sectors = 16;
    return 0;
}

static void cblk_submit_bio(struct bio *bio) {
    struct cblk_dev *dev = bio->bi_bdev->bd_disk->private_data;
    struct bio_vec bvec;
    struct bvec_iter iter;
    sector_t current_storage_sector = bio->bi_iter.bi_sector;
    int len;

    bio_for_each_segment(bvec, bio, iter) {
        len = bvec.bv_len;
        if (bio_data_dir(bio)) {
            memcpy(dev->storage + current_storage_sector * SECTOR_SIZE, bvec_virt(&bvec), len);
        } else {
            memcpy(bvec_virt(&bvec), dev->storage + current_storage_sector * SECTOR_SIZE, len);
        }
        current_storage_sector += len >> SECTOR_SHIFT;
    }
    bio_endio(bio);
}

static const struct block_device_operations cblk_fops = {
    .owner = THIS_MODULE,
    .getgeo = &cblk_getgeo,
    // .submit_bio = &cblk_submit_bio,
};

static blk_status_t cblk_queue_request(struct blk_mq_hw_ctx *ctx, const struct blk_mq_queue_data *data) {
    struct request *req = data->rq;
    struct cblk_dev *dev = ctx->queue->queuedata;
    blk_mq_start_request(req);

    if (rq_data_dir(req)) {
        struct bio_vec bvec;
        struct req_iterator iter;
        int len;
        sector_t current_sector = blk_rq_pos(req);
        rq_for_each_segment(bvec, req, iter) {
            len = bvec.bv_len;
            memcpy(dev->storage + current_sector * SECTOR_SIZE, bvec_virt(&bvec), len);
            current_sector += len >> SECTOR_SHIFT;
        }
    } else {
        struct bio_vec bvec;
        struct req_iterator iter;
        int len;
        sector_t current_sector = blk_rq_pos(req);
        rq_for_each_segment(bvec, req, iter) {
            len = bvec.bv_len;
            memcpy(bvec_virt(&bvec), dev->storage + current_sector * SECTOR_SIZE, len);
            current_sector += len >> SECTOR_SHIFT;
        }
    }
    blk_mq_end_request(req, BLK_STS_OK);
    return BLK_STS_OK;
}

static const struct blk_mq_ops cblk_queue_ops = {
    .queue_rq = &cblk_queue_request,
};

static struct blk_mq_tag_set cblk_tag_set = {
    .ops = &cblk_queue_ops,
    .nr_hw_queues = 1,
    .queue_depth = 64,
    .numa_node = NUMA_NO_NODE,
};

static struct cbus_device cblk_cbus_device = {
    .type = "cblk",
};

static int cblk_cbus_probe(struct cbus_device *cbus_dev) {
    struct cblk_dev *dev = kzalloc(sizeof(struct cblk_dev), GFP_KERNEL);
    if (!dev) {
        return -ENOMEM;
    }
    dev->storage = kvmalloc(CAPACITY, GFP_KERNEL);
    if (!dev->storage) {
        pr_alert("Failed to allocate storage memory for block device\n");
        kfree(dev);
        return -ENOMEM;
    }
    struct queue_limits limits = {
        .physical_block_size = PAGE_SIZE,
        .logical_block_size = PAGE_SIZE,
    };
    int err = blk_mq_alloc_tag_set(&cblk_tag_set);
    if (err) {
        pr_alert("Failed to allocate block tag set: %d\n", err);
        kvfree(dev->storage);
        kfree(dev);
        return err;
    }
    struct gendisk *disk = blk_mq_alloc_disk(&cblk_tag_set, &limits, dev);
    if (IS_ERR(disk)) {
        int err = PTR_ERR(disk);
        pr_alert("Failed to allocate block disk structure: %d\n", err);
        blk_mq_free_tag_set(&cblk_tag_set);
        kvfree(dev->storage);
        kfree(dev);
        return err;
    }
    disk->fops = &cblk_fops;
    disk->private_data = dev;
    strscpy(disk->disk_name, "cblk");
    set_capacity(disk, CAPACITY / SECTOR_SIZE);

    dev->_kdisk = disk;
    dev_set_drvdata(&cbus_dev->kdev, dev);

    err = device_add_disk(&cbus_dev->kdev, disk, NULL);
    if (err) {
        pr_alert("Failed to add disk: %d\n", err);
        cblk_cleanup();
        return err;
    }
    dev_set_drvdata(&cbus_dev->kdev, dev);
    return 0;
}

static int cblk_cbus_remove(struct cbus_device *dev) {
    struct cblk_dev *instance = dev->kdev.driver_data;
    if (instance) {
        del_gendisk(instance->_kdisk);
        put_disk(instance->_kdisk);
        blk_mq_free_tag_set(&cblk_tag_set);
        kvfree(instance->storage);
        kfree(instance);
        dev_set_drvdata(&dev->kdev, NULL);
    }
    return 0;
}

static struct cbus_driver cblk_cbus_driver = {
    .name = "cblk",
    .module = THIS_MODULE,
    .probe = &cblk_cbus_probe,
    .remove = &cblk_cbus_remove,
};

static bool cblk_init_completed = false;

int cblk_init(void) {
    int err = register_cbus_driver(&cblk_cbus_driver);
    if (err) {
        return err;
    }
    err = register_cbus_device(&cblk_cbus_device);
    if (err) {
        unregister_cbus_driver(&cblk_cbus_driver);
        return err;
    }
    cblk_init_completed = true;
    return 0;
}

void cblk_cleanup(void) {
    if (cblk_init_completed) {
        unregister_cbus_device(&cblk_cbus_device);
        unregister_cbus_driver(&cblk_cbus_driver);
        cblk_init_completed = false;
    }
}