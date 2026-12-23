/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef DSP_DRIVER_INTERFACE_H
#define DSP_DRIVER_INTERFACE_H

#include "audio_common.h"

#define DSP_MSG_MAX_LEN 4096

struct DspDeviceOps {
    int32_t (*Init)(char *serviceName);
    int32_t (*Startup)(enum AudioStreamType streamType);
    int32_t (*HwParams)(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format);
    int32_t (*Start)(enum AudioStreamType streamType);
    int32_t (*Stop)(enum AudioStreamType streamType);
    int32_t (*Pause)(enum AudioStreamType streamType);
    int32_t (*Resume)(enum AudioStreamType streamType);
    int32_t (*Shutdown)(enum AudioStreamType streamType);
    int32_t (*Read)(void *msgs, uint32_t len);
    int32_t (*Write)(const void *msgs, uint32_t len);
    int32_t (*Decode)(const void *msgs, uint32_t len);
    int32_t (*Encode)(const void *msgs, uint32_t len);
    int32_t (*Equalizer)(const void *msgs, uint32_t len);
    int32_t (*Release)(void);
};

struct DspDevice {
    char dspDeviceName[MAX_DEVICE_NAME_LEN];
    struct DspDeviceOps *ops;
};

int32_t AudioDspDriverBind(struct HdfDeviceObject *device);
void AudioDspDriverRelease(struct HdfDeviceObject *device);

#endif
