/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_driver_log.h"
#include "audio_usb_dma_ops.h"
#include "audio_usb_linux.h"
#include "gpio_if.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "securec.h"
#include <linux/slab.h>

#include "dma_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_log.h"

#define HDF_LOG_TAG HDF_AUDIO_USB

struct DmaDeviceOps g_usbDmaDeviceOps = {
    .DmaInit = AudioUsbDmaDeviceInit,
    .DmaBufAlloc = AudioUsbDmaBufAlloc,
    .DmaBufFree = AudioUsbDmaBufFree,
    .DmaPrep = AudioUsbDmaPrep,
    .DmaPointer = AudioUsbPcmPointer,
    .DmaConfigHwParams = AudioUsbDmaConfigHwParams,
    .DmaStart = AudioUsbDmaStart,
    .DmaWrite = AudioUsbDmaWrite,
    .DmaPause = AudioUsbDmaPause,
    .DmaResume = AudioUsbDmaResume,
    .DmaRead = AudioUsbDmaRead,
    .DmaStop = AudioUsbDmaStop,
    .DmaRelease = AudioUsbDmaRelease,
};

static int32_t DmaDriverInit(struct HdfDeviceObject *device)
{
    struct DmaDevice *usbDmaDevice = NULL;
    const char *serviceName = NULL;
    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("device is NULL.");
        return HDF_ERR_INVALID_PARAM;
    }
    serviceName = HdfDeviceGetServiceName(device);
    if (serviceName == NULL) {
        AUDIO_DEVICE_LOG_ERR("HdfDeviceGetServiceName failed.");
        return HDF_FAILURE;
    }
    AUDIO_DEVICE_LOG_INFO("serviceName: %s ", serviceName);

    usbDmaDevice = OsalMemCalloc(sizeof(struct DmaDevice));
    if (usbDmaDevice == NULL) {
        AUDIO_DEVICE_LOG_ERR("OsalMemCalloc failed.");
        return HDF_FAILURE;
    }
    memcpy_s(usbDmaDevice->dmaDeviceName, MAX_DEVICE_NAME_LEN, serviceName, strlen(serviceName));
    usbDmaDevice->ops = &g_usbDmaDeviceOps;
    device->priv = (void *)usbDmaDevice;
    AUDIO_DEVICE_LOG_INFO("success.\n");
    return HDF_SUCCESS;
}

/* HdfDriverEntry definitions */
struct HdfDriverEntry g_usbDmaDriverEntry = {
    .moduleVersion = 1,
    .moduleName = "USB_DMA_DRIVER",
    .Bind = AudioDmaDriverBind,
    .Init = DmaDriverInit,
    .Release = AudioDmaDriverRelease,
};
HDF_INIT(g_usbDmaDriverEntry);
