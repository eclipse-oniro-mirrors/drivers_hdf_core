/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_DMA_OPS_H
#define AUDIO_USB_DMA_OPS_H

#include "audio_common.h"
#include "dma_driver_interface.h"
#include <linux/dmaengine.h>

int32_t AudioUsbDmaDeviceInit(char *serviceName);
int32_t AudioUsbDmaBufAlloc(const enum AudioStreamType streamType, uint32_t bufSize, unsigned long *virtAddr);
int32_t AudioUsbDmaBufFree(const enum AudioStreamType streamType);
int32_t AudioUsbDmaPrep(const enum AudioStreamType streamType);
int32_t AudioUsbPcmPointer(const enum AudioStreamType streamType, uint32_t *pointer);
int32_t AudioUsbDmaConfigHwParams(const enum AudioStreamType streamType, uint32_t bufferSize, uint32_t frameSize);
int32_t AudioUsbDmaStart(const enum AudioStreamType streamType);
int32_t AudioUsbDmaWrite(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer);
int32_t AudioUsbDmaRead(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer);
int32_t AudioUsbDmaPause(const enum AudioStreamType streamType);
int32_t AudioUsbDmaResume(const enum AudioStreamType streamType);
int32_t AudioUsbDmaStop(const enum AudioStreamType streamType);
int32_t AudioUsbDmaRelease(void);

#endif
