#ifndef CBUS_H
#define CBUS_H
#include <linux/device.h>
#include <linux/module.h>

int cbus_register(void);

void cbus_release(void);

struct cbus_device {
    char *type;
    struct device kdev;
};

struct cbus_driver {
    char *name;
    struct module *module;
    int (*probe)(struct cbus_device *);
    int (*remove)(struct cbus_device *);
    struct device_driver kdriver;
};

int register_cbus_device(struct cbus_device *dev);

void unregister_cbus_device(struct cbus_device *dev);

int register_cbus_driver(struct cbus_driver *drv);

void unregister_cbus_driver(struct cbus_driver *drv);

#define to_cbus_device(_ptr) ({ \
    static_assert(__same_type(_ptr, struct device*)); \
    container_of(_ptr, struct cbus_device, kdev); \
    })

#endif