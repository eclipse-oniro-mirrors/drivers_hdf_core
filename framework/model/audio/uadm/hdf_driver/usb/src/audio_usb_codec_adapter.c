/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_common.h"
#include "audio_driver_log.h"
#include "audio_usb_codec_ops.h"
#include "codec_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "osal_mem.h"
#include "securec.h"

#define HDF_LOG_TAG HDF_AUDIO_USB

#define AUDIO_PORT_RENDER  1
#define AUDIO_PORT_CAPTURE 2

struct CodecDeviceOps usbCodecOps = {
    .Init = AudioUsbCodecDeviceInit,
    .Read = AudioUsbCodecDeviceRead,
    .Write = AudioUsbCodecDeviceWrite,
    .Startup = AudioUsbCodecDeviceStartup,
    .SceneSelect = AudioUsbCodecDeviceSceneSelect,
    .HwParams = AudioUsbCodecDeviceHwParams,
    .Start = AudioUsbCodecDeviceStart,
    .Stop = AudioUsbCodecDeviceStop,
    .Pause = AudioUsbCodecDevicePause,
    .Resume = AudioUsbCodecDeviceResume,
    .SetVolume = AudioUsbCodecDeviceSetVolume,
    .GetVolume = AudioUsbCodecDeviceGetVolume,
    .SetMute = AudioUsbCodecDeviceSetMute,
    .GetMute = AudioUsbCodecDeviceGetMute,
    .SetGain = AudioUsbCodecDeviceSetGain,
    .GetGain = AudioUsbCodecDeviceGetGain,
    .SetChannelMode = AudioUsbCodecDeviceSetChannelMode,
    .GetChannelMode = AudioUsbCodecDeviceGetChannelMode,
    .GetVolumeThreshold = AudioUsbCodecDeviceGetVolumeThreshold,
    .GetGainThreshold = AudioUsbCodecDeviceGetGainThreshold,
    .ShutDown = AudioUsbCodecDeviceShutDown,
    .Release = AudioUsbCodecDeviceRelease,
};

static int32_t USBDriverInit(struct HdfDeviceObject *device)
{
    struct CodecDevice *usbCodecDevice = NULL;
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

    usbCodecDevice = OsalMemCalloc(sizeof(struct CodecDevice));
    if (usbCodecDevice == NULL) {
        AUDIO_DEVICE_LOG_ERR("OsalMemCalloc failed.");
        return HDF_FAILURE;
    }
    memcpy_s(usbCodecDevice->codecDeviceName, MAX_DEVICE_NAME_LEN, serviceName, MAX_DEVICE_NAME_LEN);
    usbCodecDevice->ops = &usbCodecOps;
    device->priv = (void *)usbCodecDevice;

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

/* HdfDriverEntry definitions */
struct HdfDriverEntry g_AudioUSBDriverEntry = {
    .moduleVersion = 1,
    .moduleName = "USB_CODEC_DRIVER",
    .Bind = AudioCodecDriverBind,
    .Init = USBDriverInit,
    .Release = AudioCodecDriverRelease,
};

HDF_INIT(g_AudioUSBDriverEntry);
