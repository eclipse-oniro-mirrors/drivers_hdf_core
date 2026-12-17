/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_DAI_OPS_H
#define AUDIO_USB_DAI_OPS_H

#include "audio_common.h"
#include "dai_driver_interface.h"

int32_t AudioUsbDaiDeviceInit(char *serviceName);
int32_t AudioUsbDaiDeviceRead(uint32_t reg, uint32_t *value);
int32_t AudioUsbDaiDeviceWrite(uint32_t reg, uint32_t value);
int32_t AudioUsbDaiDeviceStartup(enum AudioStreamType streamType);
int32_t AudioUsbDaiDeviceHwParams(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format);
int32_t AudioUsbDaiDeviceStart(enum AudioStreamType streamType);
int32_t AudioUsbDaiDeviceStop(enum AudioStreamType streamType);
int32_t AudioUsbDaiDevicePause(enum AudioStreamType streamType);
int32_t AudioUsbDaiDeviceResume(enum AudioStreamType streamType);
int32_t AudioUsbDaiDeviceShutdown(enum AudioStreamType streamType);
int32_t AudioUsbDaiDeviceRelease(void);

#endif
