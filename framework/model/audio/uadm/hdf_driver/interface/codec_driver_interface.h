/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef CODEC_DRIVER_INTERFACE_H
#define CODEC_DRIVER_INTERFACE_H

#include "audio_common.h"

struct CodecDeviceOps {
    int32_t (*Init)(char *serviceName);
    int32_t (*Read)(uint32_t reg, uint32_t *value);
    int32_t (*Write)(uint32_t reg, uint32_t value);
    int32_t (*Startup)(enum AudioStreamType streamType);
    int32_t (*SceneSelect)(enum AudioStreamType streamType, enum AudioCategory type);
    int32_t (*UpdateRoute)(enum AudioStreamType streamType, enum AudioPortPin descPins);
    int32_t (*HwParams)(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format);
    int32_t (*Start)(enum AudioStreamType streamType);
    int32_t (*Stop)(enum AudioStreamType streamType);
    int32_t (*Pause)(enum AudioStreamType streamType);
    int32_t (*Resume)(enum AudioStreamType streamType);
    int32_t (*SetVolume)(enum AudioStreamType streamType, uint32_t value);
    int32_t (*GetVolume)(enum AudioStreamType streamType, uint32_t *value);
    int32_t (*SetMute)(enum AudioStreamType streamType, bool value);
    int32_t (*GetMute)(enum AudioStreamType streamType, bool *value);
    int32_t (*SetGain)(enum AudioStreamType streamType, uint32_t value);
    int32_t (*GetGain)(enum AudioStreamType streamType, uint32_t *value);
    int32_t (*SetChannelMode)(enum AudioStreamType streamType, enum AudioChannelMode value);
    int32_t (*GetChannelMode)(enum AudioStreamType streamType, enum AudioChannelMode *value);
    int32_t (*GetVolumeThreshold)(enum AudioStreamType streamType, uint32_t *min, uint32_t *max);
    int32_t (*GetGainThreshold)(enum AudioStreamType streamType, uint32_t *min, uint32_t *max);
    int32_t (*ShutDown)(enum AudioStreamType streamType);
    int32_t (*Release)(void);
};

struct CodecDevice {
    char codecDeviceName[MAX_DEVICE_NAME_LEN];
    struct CodecDeviceOps *ops;
};

int32_t AudioCodecDriverBind(struct HdfDeviceObject *device);
void AudioCodecDriverRelease(struct HdfDeviceObject *device);

#endif
