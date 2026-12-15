/*
 * osal_cdev.c
 *
 * osal driver
 *
 * Copyright (c) 2020-2021 Huawei Device Co., Ltd.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 */
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/module.h>
#include <linux/version.h>
#include "osal_cdev.h"
#include "hdf_core_log.h"
#include "osal_file.h"
#include "osal_mem.h"
#include "osal_uaccess.h"

#define HDF_LOG_TAG osal_cdev

#define HDF_MAJOR 231
#define HDF_MINOR_START 0
#define HDF_MAX_CHAR_DEVICES 1024

static DEFINE_IDA(hdf_vnode_ids);

struct OsalCdev {
    struct device dev;
    struct cdev cdev;
    const struct OsalCdevOps* opsImpl;
    const struct file_operations *fops;
    void* priv;
    void (*privRelease)(struct OsalCdev *cdev);
    bool registered;
};

#define OSAL_CDEV_FOPS_COUNT 8
#define OSAL_CDEV_SEEK_FLAG 1U
#define OSAL_CDEV_READ_FLAG 2U
#define OSAL_CDEV_WRITE_FLAG 4U
static const struct file_operations g_hdfFileOps[OSAL_CDEV_FOPS_COUNT];

static const char* StringRfindChar(const char* str, char chr)
{
    const char* p = NULL;
    if (str == NULL) {
        return NULL;
    }

    p = str + strlen(str);
    while (p >= str) {
        if (*p == chr) {
            return p;
        }
        p--;
    }

    return NULL;
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 6, 0)
static char* hdfDevnode(struct device* dev, umode_t* mode)
#else
static char* hdfDevnode(const struct device* dev, unsigned short* mode)
#endif
{
    (void)mode;
    return kasprintf(GFP_KERNEL, "hdf/%s", dev_name(dev));
}

static bool g_hdfClassInitted = false;
static DEFINE_MUTEX(g_hdfClassMutex);

struct class g_hdfClass = {
    .name = "hdf",
    .devnode = hdfDevnode,
};

static dev_t g_hdfDevt = 0;

static int HdfClassInit(void)
{
    int ret;

    mutex_lock(&g_hdfClassMutex);
    if (g_hdfClassInitted) {
        mutex_unlock(&g_hdfClassMutex);
        return HDF_SUCCESS;
    }

    ret = class_register(&g_hdfClass);
    if (ret) {
        HDF_LOGE("failed to register hdf class");
        mutex_unlock(&g_hdfClassMutex);
        return ret;
    }
    HDF_LOGI("register hdf class success");

    ret = alloc_chrdev_region(&g_hdfDevt, HDF_MINOR_START, HDF_MAX_CHAR_DEVICES, "hdf");
    if (ret) {
        HDF_LOGE("failed to alloc hdf char major");
        class_unregister(&g_hdfClass);
        mutex_unlock(&g_hdfClassMutex);
        return ret;
    }

    g_hdfClassInitted = true;
    mutex_unlock(&g_hdfClassMutex);
    return HDF_SUCCESS;
}

static void HdfVnodeDevRelease(struct device* dev)
{
    struct OsalCdev *cdev = container_of(dev, struct OsalCdev, dev);

    if (cdev->privRelease != NULL) {
        cdev->privRelease(cdev);
    }
    OsalMemFree(cdev);
}

static int RegisterDev(struct OsalCdev* cdev, const char* devName)
{
    int devMinor;
    int ret;

    ret = HdfClassInit();
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    devMinor = ida_simple_get(&hdf_vnode_ids, HDF_MINOR_START, HDF_MAX_CHAR_DEVICES, GFP_KERNEL);
    if (devMinor < 0) {
        HDF_LOGE("failed to get hdf dev minor");
        return HDF_DEV_ERR_NO_DEVICE;
    }

    ret = dev_set_name(&cdev->dev, "%s", devName);
    if (ret != 0) {
        ida_simple_remove(&hdf_vnode_ids, (unsigned int)devMinor);
        return ret;
    }
    cdev->dev.devt = MKDEV(MAJOR(g_hdfDevt), devMinor);
    cdev->dev.class = &g_hdfClass;
    cdev->dev.parent = NULL;

    cdev_init(&cdev->cdev, cdev->fops);
    cdev->cdev.owner = THIS_MODULE;

    ret = cdev_device_add(&cdev->cdev, &cdev->dev);
    if (ret) {
        ida_simple_remove(&hdf_vnode_ids, devMinor);
        HDF_LOGE("failed to add hdf cdev(%s)\n", devName);
        return ret;
    }

    cdev->registered = true;
    HDF_LOGI("add cdev %s success\n", devName);
    return 0;
}

static loff_t OsalCdevSeek(struct file* filep, loff_t offset, int whence)
{
    struct OsalCdev* dev = container_of(filep->f_inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->seek != NULL ? dev->opsImpl->seek(filep, offset, whence) :
        -ESPIPE;
}

static ssize_t OsalCdevRead(struct file* filep, char __user* buf, size_t buflen, loff_t* offset)
{
    struct OsalCdev* dev = container_of(filep->f_inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->read != NULL ? dev->opsImpl->read(filep, buf, buflen, offset) : -EINVAL;
}

static ssize_t OsalCdevWrite(struct file* filep, const char __user* buf, size_t buflen, loff_t* offset)
{
    struct OsalCdev* dev = container_of(filep->f_inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->write != NULL ? dev->opsImpl->write(filep, buf, buflen, offset) : -EINVAL;
}

static unsigned int OsalCdevPoll(struct file* filep, struct poll_table_struct* pollTable)
{
    struct OsalCdev* dev = container_of(filep->f_inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->poll != NULL ? dev->opsImpl->poll(filep, pollTable) : DEFAULT_POLLMASK;
}

static long OsalCdevIoctl(struct file* filep, unsigned int cmd, unsigned long arg)
{
    struct OsalCdev* dev = container_of(filep->f_inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->ioctl != NULL ? dev->opsImpl->ioctl(filep, cmd, arg) : -ENOTTY;
}

static int OsalCdevOpen(struct inode* inode, struct file* filep)
{
    struct OsalCdev* dev = container_of(inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->open != NULL ? dev->opsImpl->open(dev, filep) : 0;
}

static int OsalCdevRelease(struct inode* inode, struct file* filep)
{
    struct OsalCdev* dev = container_of(inode->i_cdev, struct OsalCdev, cdev);
    return dev->opsImpl->release != NULL ? dev->opsImpl->release(dev, filep) : 0;
}

#ifdef CONFIG_COMPAT
#define OSAL_CDEV_COMPAT_OP .compat_ioctl = OsalCdevIoctl,
#else
#define OSAL_CDEV_COMPAT_OP
#endif

#define OSAL_CDEV_FILE_OPS(seekOp, readOp, writeOp) { \
    .owner = THIS_MODULE, \
    .llseek = (seekOp), \
    .read = (readOp), \
    .write = (writeOp), \
    .poll = OsalCdevPoll, \
    .unlocked_ioctl = OsalCdevIoctl, \
    .open = OsalCdevOpen, \
    .release = OsalCdevRelease, \
    OSAL_CDEV_COMPAT_OP \
}

/* Preserve VFS seek/read/write capability flags without per-device f_op storage. */
static const struct file_operations g_hdfFileOps[OSAL_CDEV_FOPS_COUNT] = {
    OSAL_CDEV_FILE_OPS(NULL, NULL, NULL),
    OSAL_CDEV_FILE_OPS(OsalCdevSeek, NULL, NULL),
    OSAL_CDEV_FILE_OPS(NULL, OsalCdevRead, NULL),
    OSAL_CDEV_FILE_OPS(OsalCdevSeek, OsalCdevRead, NULL),
    OSAL_CDEV_FILE_OPS(NULL, NULL, OsalCdevWrite),
    OSAL_CDEV_FILE_OPS(OsalCdevSeek, NULL, OsalCdevWrite),
    OSAL_CDEV_FILE_OPS(NULL, OsalCdevRead, OsalCdevWrite),
    OSAL_CDEV_FILE_OPS(OsalCdevSeek, OsalCdevRead, OsalCdevWrite),
};

#undef OSAL_CDEV_FILE_OPS
#undef OSAL_CDEV_COMPAT_OP

struct OsalCdev* OsalAllocCdev(const struct OsalCdevOps* fops)
{
    unsigned int opsIndex;
    struct OsalCdev* cdev = NULL;

    if (fops == NULL) {
        return NULL;
    }
    cdev = OsalMemCalloc(sizeof(struct OsalCdev));
    if (cdev == NULL) {
        return NULL;
    }

    opsIndex = (fops->seek != NULL ? OSAL_CDEV_SEEK_FLAG : 0U) |
        (fops->read != NULL ? OSAL_CDEV_READ_FLAG : 0U) |
        (fops->write != NULL ? OSAL_CDEV_WRITE_FLAG : 0U);
    cdev->fops = &g_hdfFileOps[opsIndex];
    cdev->opsImpl = fops;
    device_initialize(&cdev->dev);
    cdev->dev.release = HdfVnodeDevRelease;

    return cdev;
}

void OsalSetCdevPrivRelease(struct OsalCdev *cdev, void (*release)(struct OsalCdev *cdev))
{
    if (cdev != NULL) {
        cdev->privRelease = release;
    }
}

int OsalRegisterCdev(struct OsalCdev* cdev, const char* name, unsigned int mode, void* priv)
{
    const char* lastSlash;
    int ret;
    (void)mode;
    if (cdev == NULL || name == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }

    cdev->priv = priv;
    lastSlash = StringRfindChar(name, '/');
    ret = RegisterDev(cdev, (lastSlash == NULL) ? name : (lastSlash + 1));

    return ret;
}

void OsalUnregisterCdev(struct OsalCdev* cdev)
{
    if (cdev == NULL || !cdev->registered) {
        return;
    }
    cdev->registered = false;
    cdev_device_del(&cdev->cdev, &cdev->dev);
    ida_simple_remove(&hdf_vnode_ids, MINOR(cdev->dev.devt));
}

void OsalFreeCdev(struct OsalCdev* cdev)
{
    if (cdev != NULL) {
        put_device(&cdev->dev);
    }
}

void* OsalGetCdevPriv(struct OsalCdev* cdev)
{
    return cdev != NULL ? cdev->priv : NULL;
}

void OsalSetFilePriv(struct file* filep, void* priv)
{
    if (filep != NULL) {
        filep->private_data = priv;
    }
}
void* OsalGetFilePriv(struct file* filep)
{
    return filep != NULL ? filep->private_data : NULL;
}
