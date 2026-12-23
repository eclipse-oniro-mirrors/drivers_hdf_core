/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_CODEC_OPS_H
#define AUDIO_USB_CODEC_OPS_H

#include "audio_common.h"
#include "codec_driver_interface.h"

int32_t AudioUsbCodecDeviceInit(char *serviceName);
int32_t AudioUsbCodecDeviceRead(uint32_t reg, uint32_t *val);
int32_t AudioUsbCodecDeviceWrite(uint32_t reg, uint32_t value);
int32_t AudioUsbCodecDeviceHwParams(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format);
int32_t AudioUsbCodecDeviceStartup(enum AudioStreamType streamType);
int32_t AudioUsbCodecDeviceSceneSelect(enum AudioStreamType streamType, enum AudioCategory type);
int32_t AudioUsbCodecDeviceUpdateRoute(enum AudioStreamType streamType, enum AudioPortPin descPins);
int32_t AudioUsbCodecDeviceStart(enum AudioStreamType streamType);
int32_t AudioUsbCodecDeviceStop(enum AudioStreamType streamType);
int32_t AudioUsbCodecDevicePause(enum AudioStreamType streamType);
int32_t AudioUsbCodecDeviceResume(enum AudioStreamType streamType);
int32_t AudioUsbCodecDeviceSetVolume(enum AudioStreamType streamType, uint32_t volume);
int32_t AudioUsbCodecDeviceGetVolume(enum AudioStreamType streamType, uint32_t *volume);
int32_t AudioUsbCodecDeviceSetMute(enum AudioStreamType streamType, bool mute);
int32_t AudioUsbCodecDeviceGetMute(enum AudioStreamType streamType, bool *mute);
int32_t AudioUsbCodecDeviceSetGain(enum AudioStreamType streamType, uint32_t value);
int32_t AudioUsbCodecDeviceGetGain(enum AudioStreamType streamType, uint32_t *value);
int32_t AudioUsbCodecDeviceSetChannelMode(enum AudioStreamType streamType, enum AudioChannelMode value);
int32_t AudioUsbCodecDeviceGetChannelMode(enum AudioStreamType streamType, enum AudioChannelMode *value);
int32_t AudioUsbCodecDeviceGetVolumeThreshold(enum AudioStreamType streamType, uint32_t *min, uint32_t *max);
int32_t AudioUsbCodecDeviceGetGainThreshold(enum AudioStreamType streamType, uint32_t *min, uint32_t *max);
int32_t AudioUsbCodecDeviceShutDown(enum AudioStreamType streamType);
int32_t AudioUsbCodecDeviceRelease(void);

#endif
