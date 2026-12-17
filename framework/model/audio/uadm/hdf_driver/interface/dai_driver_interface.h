/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef DAI_DRIVER_INTERFACE_H
#define DAI_DRIVER_INTERFACE_H

#include "audio_common.h"

struct DaiDeviceOps {
    int32_t (*Init)(char *serviceName);
    int32_t (*Read)(uint32_t reg, uint32_t *value);
    int32_t (*Write)(uint32_t reg, uint32_t value);
    int32_t (*Startup)(enum AudioStreamType streamType);
    int32_t (*HwParams)(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format);
    int32_t (*Start)(enum AudioStreamType streamType);
    int32_t (*Stop)(enum AudioStreamType streamType);
    int32_t (*Pause)(enum AudioStreamType streamType);
    int32_t (*Resume)(enum AudioStreamType streamType);
    int32_t (*Shutdown)(enum AudioStreamType streamType);
    int32_t (*Release)(void);
};

struct DaiDevice {
    char daiDeviceName[MAX_DEVICE_NAME_LEN];
    struct DaiDeviceOps *ops;
};

int32_t AudioDaiDriverBind(struct HdfDeviceObject *device);
void AudioDaiDriverRelease(struct HdfDeviceObject *device);

#endif
