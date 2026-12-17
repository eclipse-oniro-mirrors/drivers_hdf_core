/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_COMMON_H
#define AUDIO_USB_COMMON_H

#include "audio_common.h"
#include "audio_usb_linux.h"

int32_t AudioSetFormat(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat,
    const enum AudioStreamType streamType);

#endif
