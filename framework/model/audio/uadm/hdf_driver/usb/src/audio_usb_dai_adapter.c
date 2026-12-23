/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_usb_common.h"
#include "audio_usb_dai_ops.h"

#include "audio_driver_log.h"
#include "dai_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "securec.h"

#define HDF_LOG_TAG audio_usb_dai_audio

struct DaiDeviceOps usbDaiOps = {
    .Init = AudioUsbDaiDeviceInit,
    .Read = AudioUsbDaiDeviceRead,
    .Write = AudioUsbDaiDeviceWrite,
    .Startup = AudioUsbDaiDeviceStartup,
    .HwParams = AudioUsbDaiDeviceHwParams,
    .Start = AudioUsbDaiDeviceStart,
    .Stop = AudioUsbDaiDeviceStop,
    .Pause = AudioUsbDaiDevicePause,
    .Resume = AudioUsbDaiDeviceResume,
    .Shutdown = AudioUsbDaiDeviceShutdown,
    .Release = AudioUsbDaiDeviceRelease,
};

static int32_t DaiDriverInit(struct HdfDeviceObject *device)
{
    struct DaiDevice *usbDaiDevice = NULL;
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

    usbDaiDevice = OsalMemCalloc(sizeof(struct DaiDevice));
    if (usbDaiDevice == NULL) {
        AUDIO_DEVICE_LOG_ERR("OsalMemCalloc failed.");
        return HDF_FAILURE;
    }
    memcpy_s(usbDaiDevice->daiDeviceName, MAX_DEVICE_NAME_LEN, serviceName, strlen(serviceName));
    usbDaiDevice->ops = &usbDaiOps;
    device->priv = (void *)usbDaiDevice;

    AUDIO_DEVICE_LOG_INFO("success.\n");
    return HDF_SUCCESS;
}

/* HdfDriverEntry definitions */
struct HdfDriverEntry g_usbDaiDriverEntry = {
    .moduleVersion = 1,
    .moduleName = "USB_DAI_DRIVER",
    .Bind = AudioDaiDriverBind,
    .Init = DaiDriverInit,
    .Release = AudioDaiDriverRelease,
};
HDF_INIT(g_usbDaiDriverEntry);
