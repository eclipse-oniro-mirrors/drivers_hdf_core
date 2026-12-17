/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#ifndef AUDIO_USB_MIXER_H
#define AUDIO_USB_MIXER_H

#include "audio_usb_linux.h"

#define AUDIO_ELEMENT_NAME_LEN 64

struct AudioCtrlElemId {
    const char *cardServiceName;
    const char *itemName; /* ASCII name of item */
    int32_t iface;
};

struct AudioCtlElemListReport {
    char name[AUDIO_ELEMENT_NAME_LEN];
    int32_t iface;
};

struct AudioCtrlElemInfo {
    struct AudioCtrlElemId id;
    uint32_t count; /* count of values */
    int32_t type;   /* R: value type - AUDIODRV_CTL_ELEM_IFACE_MIXER_* */
    int32_t min;    /* R: minimum value */
    int32_t max;    /* R: maximum value */
};

struct AudioCtrlElemValue {
    struct AudioCtrlElemId id;
    uint32_t value[2];
};

struct AudioKcontrol {
    char *name; /* ASCII name of item */
    int32_t iface;
    int32_t (*Info)(const struct AudioKcontrol *kcontrol, struct AudioCtrlElemInfo *elemInfo);
    int32_t (*Get)(const struct AudioKcontrol *kcontrol, struct AudioCtrlElemValue *elemValue);
    int32_t (*Set)(const struct AudioKcontrol *kcontrol, const struct AudioCtrlElemValue *elemValue);
    void *privateData;
    void *pri;
    unsigned long privateValue;
    struct DListHead list; /* list of controls */
};

int32_t AudioUsbCreateMixer(struct AudioUsbDriver *audioUsbDriver, int32_t ctrlIf, int32_t ignoreError);

#endif
