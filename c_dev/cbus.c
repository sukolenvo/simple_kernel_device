#include <linux/init.h>
#include <linux/device.h>
#include <linux/atomic.h>
#include "cbus.h"

static void cbus_hub_release(struct device *dev) {
    pr_alert("cbus hub released\n");
}

static int match(struct device *dev, const struct device_driver *driver);

static struct bus_type cbus_type = {
    .name = "cbus",
    .match = &match,
};

static struct device cbus_hub = {
    .init_name = "cbus_root",
    .bus = &cbus_type,
    .release = &cbus_hub_release,
};

static int match(struct device *dev, const struct device_driver *driver) {
    if (dev == &cbus_hub) {
        return 0;
    }
    struct cbus_device *cbus_dev = container_of(dev, struct cbus_device, kdev);
    struct cbus_driver *cbus_driver = container_of(driver, struct cbus_driver, kdriver);
    return !strcmp(cbus_dev->type, cbus_driver->name);
}

static struct cbus_state {
    bool bus_registered;
    bool hub_registered;
};

static struct cbus_state state = {};

int cbus_register(void) {
    int err = bus_register(&cbus_type);
    if (err) {
        goto cleanup;
    }
    state.bus_registered = true;

    err = device_register(&cbus_hub);
    if (err) {
        goto cleanup;
    }
    state.hub_registered = true;

    return err;
    
    cleanup:
        pr_alert("Failed to register cbus %d\n", err);
        cbus_release();
        return err;
}

void cbus_release(void) {
    if (state.hub_registered) {
        device_unregister(&cbus_hub);
        state.hub_registered = false;
    }
    if (state.bus_registered) {
        bus_unregister(&cbus_type);    
        state.bus_registered = false;
    }
}

static void cbus_device_release(struct device *dev) {
    pr_alert("cbus device released\n");
    kfree(dev->init_name);
}

static int cbus_device_probe(struct device *dev) {
    struct cbus_device *cbus_device = container_of(dev, struct cbus_device, kdev);
    struct cbus_driver *cbus_driver = container_of(dev->driver, struct cbus_driver, kdriver);
    return cbus_driver->probe(cbus_device);
}

static int cbus_device_remove(struct device *dev) {
    struct cbus_device *cbus_device = container_of(dev, struct cbus_device, kdev);
    struct cbus_driver *cbus_driver = container_of(dev->driver, struct cbus_driver, kdriver);
    return cbus_driver->remove(cbus_device);
}

static atomic_t device_counter = ATOMIC_INIT(0);

int register_cbus_device(struct cbus_device *dev) {
    dev->kdev.bus = &cbus_type;
    dev->kdev.parent = &cbus_hub;
    dev->kdev.release = &cbus_device_release;
    char *val = kasprintf(GFP_KERNEL, "%s%d", dev->type, atomic_inc_return(&device_counter) - 1);
    if (!val) {
        return -ENOMEM;
    }
    dev->kdev.init_name = val;
    return device_register(&dev->kdev);
}
EXPORT_SYMBOL(register_cbus_device);

void unregister_cbus_device(struct cbus_device *dev) {
    kfree(dev->kdev.init_name);
    device_unregister(&dev->kdev);
}
EXPORT_SYMBOL(unregister_cbus_device);

int register_cbus_driver(struct cbus_driver *drv) {
    drv->kdriver.bus = &cbus_type;
    drv->kdriver.owner = drv->module;
    drv->kdriver.probe = &cbus_device_probe;
    drv->kdriver.remove = &cbus_device_remove;
    char *buf = kasprintf(GFP_KERNEL, "%s_drv", drv->name);
    if (!buf) {
        return -ENOMEM;
    }
    drv->kdriver.name = buf;
    return driver_register(&drv->kdriver);
}
EXPORT_SYMBOL(register_cbus_driver);

void unregister_cbus_driver(struct cbus_driver *drv) {
    driver_unregister(&drv->kdriver);
    kfree(drv->kdriver.name);
}
EXPORT_SYMBOL(unregister_cbus_driver);