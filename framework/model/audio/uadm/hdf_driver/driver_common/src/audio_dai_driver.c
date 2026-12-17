/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_driver_log.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "osal_io.h"
#include "osal_mem.h"
#include <linux/delay.h>
#include <linux/io.h>

#include "dai_driver_interface.h"

#define HDF_LOG_TAG audio_dai_driver

static int32_t DaiDeviceInit(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;

    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Init == NULL) {
        AUDIO_DEVICE_LOG_ERR("Init function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Init(daiDevice->daiDeviceName);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice SetGain failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Read(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    uint32_t reg;
    uint32_t value;

    if (data == NULL || reply == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &reg)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Read == NULL) {
        AUDIO_DEVICE_LOG_ERR("Read function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Read(reg, &value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Read failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, value)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Write(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    uint32_t reg;
    uint32_t value;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &reg)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &value)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Write == NULL) {
        AUDIO_DEVICE_LOG_ERR("Write function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Write(reg, value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Write failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Startup(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Startup == NULL) {
        AUDIO_DEVICE_LOG_ERR("Startup function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Startup(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Startup failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t HwParams(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t channels;
    uint32_t rate;
    uint32_t format;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &channels)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &rate)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &format)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->HwParams == NULL) {
        AUDIO_DEVICE_LOG_ERR("HwParams function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->HwParams(streamType, channels, rate, format);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice HwParams failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Start(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Start == NULL) {
        AUDIO_DEVICE_LOG_ERR("Start function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Start(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Start failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Stop(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Stop == NULL) {
        AUDIO_DEVICE_LOG_ERR("Stop function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Stop(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Stop failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Pause(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Pause == NULL) {
        AUDIO_DEVICE_LOG_ERR("Pause function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Pause(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Pause failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Resume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Resume == NULL) {
        AUDIO_DEVICE_LOG_ERR("Resume function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Resume(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Resume failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Shutdown(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Shutdown == NULL) {
        AUDIO_DEVICE_LOG_ERR("Shutdown function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Shutdown(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Shutdown failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Release(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DaiDevice *daiDevice = NULL;
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("daiDevice is null!");
        return HDF_FAILURE;
    }
    daiDevice = client->device->priv;
    if (daiDevice->ops == NULL || daiDevice->ops->Release == NULL) {
        AUDIO_DEVICE_LOG_ERR("Release function is null!");
        return HDF_FAILURE;
    }
    ret = daiDevice->ops->Release();
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("daiDevice Shutdown failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static struct DeviceDispCmdHandleList g_daiDispCmdHandle[] = {
    {AUDIODRV_CTL_IOCTL_INIT,            DaiDeviceInit},
    {AUDIODRV_CTL_IOCTL_READ,            Read         },
    {AUDIODRV_CTL_IOCTL_WRITE,           Write        },
    {AUDIODRV_CTL_IOCTL_STARTUP,         Startup      },
    {AUDIODRV_CTL_IOCTL_HARDWARE_PARAMS, HwParams     },
    {AUDIODRV_CTL_IOCTL_START,           Start        },
    {AUDIODRV_CTL_IOCTL_STOP,            Stop         },
    {AUDIODRV_CTL_IOCTL_PAUSE,           Pause        },
    {AUDIODRV_CTL_IOCTL_RESUME,          Resume       },
    {AUDIODRV_CTL_IOCTL_SHOUTDOWN,       Shutdown     },
    {AUDIODRV_CTL_IOCTL_RELEASE,         Release      },
};

static int32_t HdfDaiDriverDispatch(
    struct HdfDeviceIoClient *client, int cmdId, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    uint32_t count = sizeof(g_daiDispCmdHandle) / sizeof(g_daiDispCmdHandle[0]);
    uint32_t i = 0;
    for (i = 0; i < count; ++i) {
        if ((cmdId == (int32_t)(g_daiDispCmdHandle[i].cmd)) && (g_daiDispCmdHandle[i].func != NULL)) {
            return g_daiDispCmdHandle[i].func(client, data, reply);
        }
    }
    AUDIO_DEVICE_LOG_ERR("invalid [cmdId=%d]", cmdId);
    return HDF_SUCCESS;
}

/* HdfDriverEntry implementations */
int32_t AudioDaiDriverBind(struct HdfDeviceObject *device)
{
    struct IDeviceIoService *daiService;

    daiService = OsalMemCalloc(sizeof(struct IDeviceIoService));
    daiService->Dispatch = HdfDaiDriverDispatch;
    device->service = daiService;

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

void AudioDaiDriverRelease(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        return;
    }
    if (device->service != NULL) {
        OsalMemFree(device->service);
    }

    AUDIO_DEVICE_LOG_INFO("success!");
}
