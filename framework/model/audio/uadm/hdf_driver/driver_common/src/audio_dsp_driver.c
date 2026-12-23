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
#include "osal_mem.h"
#include "securec.h"

#include "dsp_driver_interface.h"

#define HDF_LOG_TAG audio_dsp_driver

static int32_t DspDeviceInit(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;

    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Init == NULL) {
        AUDIO_DEVICE_LOG_ERR("Init function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Init(dspDevice->dspDeviceName);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Init failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DspReadPrepare(const struct HdfDeviceIoClient *client, struct HdfSBuf *data,
    struct DspDevice **dspDevice, const void **msgs, uint32_t *len)
{
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadBuffer(data, msgs, len)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (*msgs == NULL || *len == 0 || *len > DSP_MSG_MAX_LEN) {
        AUDIO_DEVICE_LOG_ERR("invalid msgs length [%u]", *len);
        return HDF_FAILURE;
    }
    *dspDevice = client->device->priv;
    if ((*dspDevice)->ops == NULL || (*dspDevice)->ops->Read == NULL) {
        AUDIO_DEVICE_LOG_ERR("Read function is null!");
        return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static int32_t Read(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    errno_t err;
    struct DspDevice *dspDevice = NULL;
    const void *msgs = NULL;
    uint32_t len = 0;
    uint8_t *msgsBuf = NULL;

    if (reply == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    ret = DspReadPrepare(client, data, &dspDevice, &msgs, &len);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    msgsBuf = (uint8_t *)OsalMemCalloc(len);
    if (msgsBuf == NULL) {
        AUDIO_DEVICE_LOG_ERR("malloc msgs buffer failed!");
        return HDF_DEV_ERR_NO_MEMORY;
    }
    err = memcpy_s(msgsBuf, len, msgs, len);
    if (err != EOK) {
        AUDIO_DEVICE_LOG_ERR("memcpy_s failed!");
        OsalMemFree(msgsBuf);
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Read(msgsBuf, len);
    if (ret == HDF_SUCCESS) {
        if (!HdfSbufWriteBuffer(reply, msgsBuf, len)) {
            AUDIO_DEVICE_LOG_ERR("write response data failed!");
            ret = HDF_FAILURE;
        }
    } else {
        AUDIO_DEVICE_LOG_ERR("dspDevice Read failed!");
    }
    OsalMemFree(msgsBuf);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t ReadMsgs(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, const void **msgs, uint32_t *len)
{
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadBuffer(data, msgs, len)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (*msgs == NULL || *len == 0 || *len > DSP_MSG_MAX_LEN) {
        AUDIO_DEVICE_LOG_ERR("invalid msgs length [%u]", *len);
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

static int32_t Write(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    const void *msgs = NULL;
    uint32_t len = 0;

    ret = ReadMsgs(client, data, &msgs, &len);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Write == NULL) {
        AUDIO_DEVICE_LOG_ERR("Write function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Write(msgs, len);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Write failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Decode(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    const void *msgs = NULL;
    uint32_t len = 0;

    ret = ReadMsgs(client, data, &msgs, &len);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Decode == NULL) {
        AUDIO_DEVICE_LOG_ERR("Decode function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Decode(msgs, len);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Decode failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Encode(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    const void *msgs = NULL;
    uint32_t len = 0;

    ret = ReadMsgs(client, data, &msgs, &len);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Encode == NULL) {
        AUDIO_DEVICE_LOG_ERR("Encode function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Encode(msgs, len);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Encode failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Equalizer(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    const void *msgs = NULL;
    uint32_t len = 0;

    ret = ReadMsgs(client, data, &msgs, &len);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Equalizer == NULL) {
        AUDIO_DEVICE_LOG_ERR("Equalizer function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Equalizer(msgs, len);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Equalizer failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Startup(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Startup == NULL) {
        AUDIO_DEVICE_LOG_ERR("Startup function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Startup(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Startup failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t HwParams(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t channels;
    uint32_t rate;
    uint32_t format;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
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

    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->HwParams == NULL) {
        AUDIO_DEVICE_LOG_ERR("HwParams function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->HwParams(streamType, channels, rate, format);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice HwParams failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DspGetStreamOp(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, enum AudioHdiCtlEnum cmd,
    enum AudioStreamType *streamType, int32_t (**streamOp)(enum AudioStreamType streamType))
{
    struct DspDevice *dspDevice = NULL;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice ops is null!");
        return HDF_FAILURE;
    }
    switch (cmd) {
        case AUDIODRV_CTL_IOCTL_START:
            *streamOp = dspDevice->ops->Start;
            break;
        case AUDIODRV_CTL_IOCTL_STOP:
            *streamOp = dspDevice->ops->Stop;
            break;
        case AUDIODRV_CTL_IOCTL_PAUSE:
            *streamOp = dspDevice->ops->Pause;
            break;
        case AUDIODRV_CTL_IOCTL_RESUME:
            *streamOp = dspDevice->ops->Resume;
            break;
        case AUDIODRV_CTL_IOCTL_SHOUTDOWN:
            *streamOp = dspDevice->ops->Shutdown;
            break;
        default:
            AUDIO_DEVICE_LOG_ERR("invalid cmd [%d]", cmd);
            return HDF_FAILURE;
    }
    if (*streamOp == NULL) {
        AUDIO_DEVICE_LOG_ERR("stream op function is null!");
        return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static int32_t StreamCtrl(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, enum AudioHdiCtlEnum cmd)
{
    int32_t ret;
    enum AudioStreamType streamType = AUDIO_RENDER_STREAM;
    int32_t (*streamOp)(enum AudioStreamType streamType) = NULL;

    ret = DspGetStreamOp(client, data, cmd, &streamType, &streamOp);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    ret = streamOp(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice stream op failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Start(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    return StreamCtrl(client, data, AUDIODRV_CTL_IOCTL_START);
}

static int32_t Stop(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    return StreamCtrl(client, data, AUDIODRV_CTL_IOCTL_STOP);
}

static int32_t Pause(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    return StreamCtrl(client, data, AUDIODRV_CTL_IOCTL_PAUSE);
}

static int32_t Resume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    return StreamCtrl(client, data, AUDIODRV_CTL_IOCTL_RESUME);
}

static int32_t Shutdown(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    return StreamCtrl(client, data, AUDIODRV_CTL_IOCTL_SHOUTDOWN);
}

static int32_t Release(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int32_t ret;
    struct DspDevice *dspDevice = NULL;

    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dspDevice is null!");
        return HDF_FAILURE;
    }
    dspDevice = client->device->priv;
    if (dspDevice->ops == NULL || dspDevice->ops->Release == NULL) {
        AUDIO_DEVICE_LOG_ERR("Release function is null!");
        return HDF_FAILURE;
    }
    ret = dspDevice->ops->Release();
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dspDevice Release failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static struct DeviceDispCmdHandleList g_dspDispCmdHandle[] = {
    {AUDIODRV_CTL_IOCTL_INIT,            DspDeviceInit},
    {AUDIODRV_CTL_IOCTL_STARTUP,         Startup      },
    {AUDIODRV_CTL_IOCTL_HARDWARE_PARAMS, HwParams     },
    {AUDIODRV_CTL_IOCTL_START,           Start        },
    {AUDIODRV_CTL_IOCTL_STOP,            Stop         },
    {AUDIODRV_CTL_IOCTL_PAUSE,           Pause        },
    {AUDIODRV_CTL_IOCTL_RESUME,          Resume       },
    {AUDIODRV_CTL_IOCTL_SHOUTDOWN,       Shutdown     },
    {AUDIODRV_CTL_IOCTL_READ,            Read         },
    {AUDIODRV_CTL_IOCTL_WRITE,           Write        },
    {AUDIODRV_CTL_IOCTL_DSP_DECODE,      Decode       },
    {AUDIODRV_CTL_IOCTL_DSP_ENCODE,      Encode       },
    {AUDIODRV_CTL_IOCTL_DSP_EQUALIZER,   Equalizer    },
    {AUDIODRV_CTL_IOCTL_RELEASE,         Release      },
};

static int32_t HdfDspDriverDispatch(
    struct HdfDeviceIoClient *client, int cmdId, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    uint32_t count = sizeof(g_dspDispCmdHandle) / sizeof(g_dspDispCmdHandle[0]);
    uint32_t i = 0;
    for (i = 0; i < count; ++i) {
        if ((cmdId == (int32_t)(g_dspDispCmdHandle[i].cmd)) && (g_dspDispCmdHandle[i].func != NULL)) {
            return g_dspDispCmdHandle[i].func(client, data, reply);
        }
    }
    AUDIO_DEVICE_LOG_ERR("invalid [cmdId=%d]", cmdId);
    return HDF_SUCCESS;
}

/* HdfDriverEntry implementations */
int32_t AudioDspDriverBind(struct HdfDeviceObject *device)
{
    struct IDeviceIoService *dspService = NULL;

    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("device is null!");
        return HDF_FAILURE;
    }
    dspService = OsalMemCalloc(sizeof(struct IDeviceIoService));
    if (dspService == NULL) {
        AUDIO_DEVICE_LOG_ERR("malloc dsp service failed!");
        return HDF_FAILURE;
    }
    dspService->Dispatch = HdfDspDriverDispatch;
    device->service = dspService;

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

void AudioDspDriverRelease(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        return;
    }
    if (device->service != NULL) {
        OsalMemFree(device->service);
        device->service = NULL;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
}
