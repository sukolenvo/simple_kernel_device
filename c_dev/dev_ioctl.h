#include <linux/ioctl.h>

#define YA_IOC_MAGIC 'x'

#define YA_IOC_S_QUANTUM _IOW(YA_IOC_MAGIC, 1, int)
#define YA_IOC_S_QSET _IOW(YA_IOC_MAGIC, 2, int)
#define YA_IOC_T_QUANTUM _IOW(YA_IOC_MAGIC, 3, int)
#define YA_IOC_T_QSET _IOW(YA_IOC_MAGIC, 4, int)
#define YA_IOC_Q_QUANTUM _IOW(YA_IOC_MAGIC, 5, int)
#define YA_IOC_Q_QSET _IOW(YA_IOC_MAGIC, 6, int)
#define YA_IOC_G_QUANTUM _IOW(YA_IOC_MAGIC, 7, int)
#define YA_IOC_G_QSET _IOW(YA_IOC_MAGIC, 8, int)
#define YA_IOC_X_QUANTUM _IOW(YA_IOC_MAGIC, 9, int)
#define YA_IOC_X_QSET _IOW(YA_IOC_MAGIC, 10, int)
#define YA_IOC_H_QUANTUM _IOW(YA_IOC_MAGIC, 11, int)
#define YA_IOC_H_QSET _IOW(YA_IOC_MAGIC, 12, int)
#define YA_IOC_RESET _IO(YA_IOC_MAGIC, 13)

#define YA_IOC_MAX_NR 14

#ifdef KERNEL
static long ya_ioctl(struct file *f, unsigned int cmd, unsigned long arg) {
    int err = 0;
    int retval = 0;
    int invalue = 33;

    if (_IOC_TYPE(cmd) != YA_IOC_MAGIC) {
        return -ENOTTY;
    }
    if (_IOC_NR(cmd) >= YA_IOC_MAX_NR) {
        return -ENOTTY;
    }

    switch(cmd) {
        case YA_IOC_RESET:
            pr_alert("IOC reset\n");
            break;
        case YA_IOC_S_QUANTUM:
            if (! capable(CAP_SYS_ADMIN)) {
                return -EPERM;
            }
            retval = get_user(invalue, (int __user *) arg);
            pr_alert("IOC Set %d, (op result %d)\n", invalue, retval);
            break;
        case YA_IOC_T_QUANTUM:
            if (! capable(CAP_SYS_ADMIN)) {
                return -EPERM;
            }
            pr_alert("IOC Tell %ld\n", arg);
            break;
        case YA_IOC_G_QUANTUM:
            retval = put_user(invalue, (int __user *) arg);
            pr_alert("IOC Get, op result %d\n", retval);
            break;
        case YA_IOC_Q_QUANTUM:
            pr_alert("IOC Query\n");
            return 55;
            break;
        case YA_IOC_X_QUANTUM:
            if (! capable(CAP_SYS_ADMIN)) {
                return -EPERM;
            }
            retval = get_user(invalue, (int __user *) arg);
            pr_alert("IOC Exchange. Recived %d, op result %d", invalue, retval);
            invalue = 33;
            retval = put_user(invalue, (int __user *) arg);
            pr_alert(", send op result %d\n", retval);
            break;
        default:
            return -ENOTTY;
    }
    return 0;
}
#endif