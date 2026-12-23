/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_common.h"
#include "audio_driver_log.h"
#include "codec_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "i2c_if.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "securec.h"
#include <linux/device.h>
#include <linux/module.h>
#include <linux/of.h>

#define HDF_LOG_TAG audio_codec_driver

static int32_t CodecDeviceInit(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Init == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Init function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Init(codecDevice->codecDeviceName);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Init failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Read(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    uint32_t reg;
    uint32_t value;
    int ret;
    struct CodecDevice *codecDevice = NULL;

    if (data == NULL || reply == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &reg)) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Read == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Read(reg, &value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read failed!");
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
    uint32_t reg;
    uint32_t value;
    int ret;
    struct CodecDevice *codecDevice = NULL;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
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

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Write == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Write function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Write(reg, value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t SceneSelect(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    enum AudioCategory type;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &type)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->SceneSelect == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SceneSelect function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->SceneSelect(streamType, type);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SceneSelect failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("type: %d success!", type);
    return HDF_SUCCESS;
}

static int32_t UpdateRoute(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    enum AudioPortPin descPins;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &descPins)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->UpdateRoute == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice UpdateRoute function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->UpdateRoute(streamType, descPins);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice UpdateRoute failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("ping: %d success!", descPins);
    return HDF_SUCCESS;
}

static int32_t Startup(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Startup == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Startup function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Startup(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t HwParams(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    enum AudioStreamType streamType;
    uint32_t channels;
    uint32_t rate;
    uint32_t format;
    int ret;
    struct CodecDevice *codecDevice = NULL;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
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

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->HwParams == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice HwParams function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->HwParams(streamType, channels, rate, format);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice HwParams failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}
static int32_t Start(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Start == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Start function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Start(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Stop(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Stop == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Stop function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Stop(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Read failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Pause(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Pause == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Pause function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Pause(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Pause failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Resume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Resume == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Resume function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Resume(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Resume failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t SetVolume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t volume;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &volume)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->SetVolume == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetVolume function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->SetVolume(streamType, volume);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetVolume failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetVolume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t volume;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetVolume == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetVolume function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetVolume(streamType, &volume);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetVolume failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, volume)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t SetMute(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t volume;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &volume)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->SetMute == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetMute function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->SetMute(streamType, (bool)volume);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetVolume failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetMute(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    bool mute;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetMute == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetMute function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetMute(streamType, &mute);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetMute failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, mute)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t SetGain(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t gain;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &gain)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->SetGain == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetGain function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->SetGain(streamType, gain);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetGain failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetGain(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t gain;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetGain == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetGain function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetGain(streamType, &gain);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetGain failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, gain)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t SetChannelMode(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t value;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &value)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->SetChannelMode == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetChannelMode function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->SetChannelMode(streamType, (enum AudioChannelMode)value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice SetGain failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetChannelMode(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    enum AudioChannelMode value;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetChannelMode == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetChannelMode function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetChannelMode(streamType, &value);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetChannelMode failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, value)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetVolumeThreshold(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t min;
    uint32_t max;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetVolumeThreshold == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetVolumeThreshold function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetVolumeThreshold(streamType, &min, &max);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetVolumeThreshold failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, min)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(reply, max)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t GetGainThreshold(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t min;
    uint32_t max;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->GetGainThreshold == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetGainThreshold function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->GetGainThreshold(streamType, &min, &max);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice GetGainThreshold failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, min)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(reply, max)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t ShutDown(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &streamType)) {
        AUDIO_DEVICE_LOG_ERR("read request failed!");
        return HDF_FAILURE;
    }

    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->ShutDown == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice ShutDown function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->ShutDown(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice ShutDown failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t Release(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct CodecDevice *codecDevice = NULL;
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice is null!");
        return HDF_FAILURE;
    }
    codecDevice = client->device->priv;
    if (codecDevice->ops == NULL || codecDevice->ops->Release == NULL) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Release function is null!");
        return HDF_FAILURE;
    }
    ret = codecDevice->ops->Release();
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("codecDevice Release failed!");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static struct DeviceDispCmdHandleList g_codecDispCmdHandle[] = {
    {AUDIODRV_CTL_IOCTL_INIT,                 CodecDeviceInit   },
    {AUDIODRV_CTL_IOCTL_READ,                 Read              },
    {AUDIODRV_CTL_IOCTL_WRITE,                Write             },
    {AUDIODRV_CTL_IOCTL_SCENESELECT,          SceneSelect       },
    {AUDIODRV_CTL_IOCTL_UPDATE_ROUTE,         UpdateRoute       },
    {AUDIODRV_CTL_IOCTL_STARTUP,              Startup           },
    {AUDIODRV_CTL_IOCTL_HARDWARE_PARAMS,      HwParams          },
    {AUDIODRV_CTL_IOCTL_START,                Start             },
    {AUDIODRV_CTL_IOCTL_STOP,                 Stop              },
    {AUDIODRV_CTL_IOCTL_PAUSE,                Pause             },
    {AUDIODRV_CTL_IOCTL_RESUME,               Resume            },
    {AUDIODRV_CTL_IOCTL_SET_VOLUME,           SetVolume         },
    {AUDIODRV_CTL_IOCTL_GET_VOLUME,           GetVolume         },
    {AUDIODRV_CTL_IOCTL_SET_MUTE,             SetMute           },
    {AUDIODRV_CTL_IOCTL_GET_MUTE,             GetMute           },
    {AUDIODRV_CTL_IOCTL_SET_GAIN,             SetGain           },
    {AUDIODRV_CTL_IOCTL_GET_GAIN,             GetGain           },
    {AUDIODRV_CTL_IOCTL_SET_CHANNELMODE,      SetChannelMode    },
    {AUDIODRV_CTL_IOCTL_GET_CHANNELMODE,      GetChannelMode    },
    {AUDIODRV_CTL_IOCTL_GET_VOLUME_THRESHOLD, GetVolumeThreshold},
    {AUDIODRV_CTL_IOCTL_GET_GAIN_THRESHOLD,   GetGainThreshold  },
    {AUDIODRV_CTL_IOCTL_SHOUTDOWN,            ShutDown          },
    {AUDIODRV_CTL_IOCTL_RELEASE,              Release           },
};

static int32_t HdfCodecDriverDispatch(
    struct HdfDeviceIoClient *client, int cmdId, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    uint32_t count = sizeof(g_codecDispCmdHandle) / sizeof(g_codecDispCmdHandle[0]);
    uint32_t i = 0;
    for (i = 0; i < count; ++i) {
        if ((cmdId == (int32_t)(g_codecDispCmdHandle[i].cmd)) && (g_codecDispCmdHandle[i].func != NULL)) {
            return g_codecDispCmdHandle[i].func(client, data, reply);
        }
    }
    AUDIO_DEVICE_LOG_ERR("invalid [cmdId=%d]", cmdId);

    return HDF_SUCCESS;
}

/* HdfDriverEntry implementations */
int32_t AudioCodecDriverBind(struct HdfDeviceObject *device)
{
    struct IDeviceIoService *codecService;

    codecService = OsalMemCalloc(sizeof(struct IDeviceIoService));
    codecService->Dispatch = HdfCodecDriverDispatch;

    device->service = codecService;

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

void AudioCodecDriverRelease(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        return;
    }
    if (device->service != NULL) {
        OsalMemFree(device->service);
    }

    AUDIO_DEVICE_LOG_INFO("success!");
}
