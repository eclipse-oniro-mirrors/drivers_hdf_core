/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef DMA_DRIVER_INTERFACE_H
#define DMA_DRIVER_INTERFACE_H

#include "audio_common.h"

struct DmaDeviceOps {
    int32_t (*DmaInit)(char *serviceName);
    int32_t (*DmaBufAlloc)(const enum AudioStreamType streamType, uint32_t bufSize, unsigned long *virtAddr);
    int32_t (*DmaBufFree)(const enum AudioStreamType streamType);
    int32_t (*DmaPrep)(const enum AudioStreamType streamType);
    int32_t (*DmaPointer)(const enum AudioStreamType streamType, uint32_t *pointer);
    int32_t (*DmaConfigHwParams)(const enum AudioStreamType streamType, uint32_t buffSize, uint32_t frameSize);
    int32_t (*DmaStart)(const enum AudioStreamType streamType);
    int32_t (*DmaWrite)(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer);
    int32_t (*DmaRead)(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer);
    int32_t (*DmaPause)(const enum AudioStreamType streamType);
    int32_t (*DmaResume)(const enum AudioStreamType streamType);
    int32_t (*DmaStop)(const enum AudioStreamType streamType);
    int32_t (*DmaRelease)(void);
};

struct DmaDevice {
    char dmaDeviceName[MAX_DEVICE_NAME_LEN];
    struct DmaDeviceOps *ops;
};

int32_t AudioDmaDriverBind(struct HdfDeviceObject *device);
void AudioDmaDriverRelease(struct HdfDeviceObject *device);

#endif
