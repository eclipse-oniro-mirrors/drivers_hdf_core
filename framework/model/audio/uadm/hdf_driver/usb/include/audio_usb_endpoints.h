/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_ENDPOINTS_H
#define AUDIO_USB_ENDPOINTS_H

#include "audio_usb_linux.h"
#include <linux/gfp.h>
#include <linux/init.h>
#include <linux/ratelimit.h>
#include <linux/slab.h>
#include <linux/usb.h>
#include <linux/usb/audio.h>

int32_t AudioUsbEndpointStart(struct AudioUsbEndpoint *ep);
void AudioUsbEndpointStop(struct AudioUsbEndpoint *ep);
void AudioUsbEndpointRelease(struct AudioUsbEndpoint *ep);

uint32_t AudioUsbEndpointNextPacketSize(struct AudioUsbEndpoint *ep);
uint32_t AudioUsbEndpointSlaveNextPacketSize(struct AudioUsbEndpoint *ep);
bool AudioUsbEndpointImplicitFeedbackSink(struct AudioUsbEndpoint *ep);
int32_t AudioUsbEndpointSetParams(struct AudioUsbEndpoint *ep, struct PcmInfo *pcmInfo, struct CircleBufInfo *bufInfo,
    struct AudioUsbFormat *audioUsbFormat, struct AudioUsbEndpoint *syncEp);
int32_t AudioUSBPcmFormat(uint32_t bitWidth, bool isBigEndian, uint32_t *usbPcmFormat);
int32_t AudioUsbFindDevFormat(struct AudioUsbDriver *audioUsbDriver, struct AudioDevFormat *usbDevFormat,
    const enum AudioStreamType streamType, uint32_t *formatCount);

#endif
