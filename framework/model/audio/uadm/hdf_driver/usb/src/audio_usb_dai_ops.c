/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_usb_dai_ops.h"
#include "audio_usb_common.h"
#include "audio_usb_endpoints.h"
#include "audio_usb_linux.h"
#include "audio_usb_parse_interface.h"
#include "audio_usb_validate_desc.h"

#include "audio_driver_log.h"
#include "dai_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "osal_io.h"
#include "osal_mem.h"
#include <linux/clk.h>
#include <linux/clk/rockchip.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/of_gpio.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include <linux/spinlock.h>

#define HDF_LOG_TAG audio_usb_dai_audio

#define BIT_TO_BYTE                   8
#define AUDIO_USB_PCM_RATE_CONTINUOUS (1 << 30) /* continuous range */

static struct AudioUsbDriver *g_audioUsbDriver = NULL;

int32_t AudioUsbDaiDeviceInit(char *serviceName)
{
    g_audioUsbDriver = GetLinuxAudioUsb(serviceName);
    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("GetLinuxAudioUsb is failed.");
        return HDF_FAILURE;
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceRead(uint32_t reg, uint32_t *value)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceWrite(uint32_t reg, uint32_t value)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceStartup(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static bool AudioUsbFindFormatSub(struct PcmInfo *pcmInfo, struct AudioUsbFormat *fp, int usbPcmFormat)
{
    if (pcmInfo == NULL || fp == NULL) {
        AUDIO_DEVICE_LOG_ERR("pcmInfo or fp is null.");
        return false;
    }
    if (!(fp->formats & usbPcmFormat)) {
        AUDIO_DEVICE_LOG_WARNING(
            "The current audio stream format is %d. The audio card support format is %d", usbPcmFormat, fp->formats);
        return false;
    }

    if (fp->channels != pcmInfo->channels) {
        AUDIO_DEVICE_LOG_WARNING("The current audio stream channels are %d. The audio card support channels are %d",
            pcmInfo->channels, fp->channels);
        return false;
    }

    if (pcmInfo->rate < fp->rateMin || pcmInfo->rate > fp->rateMax) {
        AUDIO_DEVICE_LOG_WARNING(
            "The current audio stream rate is %d. The audio card support rateMax is %d rateMin is %d", pcmInfo->rate,
            fp->rateMax, fp->rateMin);
        return false;
    }

    return true;
}

static struct AudioUsbFormat *SeekAudioUsbListFindFormat(struct DListHead *audioUsbFormatList, struct PcmInfo *pcmInfo,
    int usbPcmFormat, const enum AudioStreamType streamType)
{
    struct AudioUsbFormat *fp = NULL;
    struct AudioUsbFormat *found = NULL;
    uint32_t curAttr = 0;
    uint32_t attr;
    uint32_t i;

    DLIST_FOR_EACH_ENTRY(fp, audioUsbFormatList, struct AudioUsbFormat, list) {
        if (!AudioUsbFindFormatSub(pcmInfo, fp, usbPcmFormat)) {
            continue;
        }

        if (!(fp->rates & AUDIO_USB_PCM_RATE_CONTINUOUS)) {
            for (i = 0; i < fp->nrRates; i++) {
                if (fp->rateTable[i] == pcmInfo->rate) {
                    break;
                }
            }
            if (i >= fp->nrRates) {
                continue;
            }
        }
        attr = fp->epAttr & USB_ENDPOINT_SYNCTYPE;

        if (found == NULL) {
            found = fp;
            curAttr = attr;
            continue;
        }

        if (attr != curAttr) {
            if ((attr == USB_ENDPOINT_SYNC_ASYNC && streamType == AUDIO_RENDER_STREAM) ||
                (attr == USB_ENDPOINT_SYNC_ADAPTIVE && streamType == AUDIO_CAPTURE_STREAM)) {
                continue;
            }
            if ((curAttr == USB_ENDPOINT_SYNC_ASYNC && streamType == AUDIO_RENDER_STREAM) ||
                (curAttr == USB_ENDPOINT_SYNC_ADAPTIVE && streamType == AUDIO_CAPTURE_STREAM)) {
                found = fp;
                curAttr = attr;
                continue;
            }
        }
        /* find the format with the largest max. packet size */
        if (fp->maxPackSize > found->maxPackSize) {
            found = fp;
            curAttr = attr;
        }
    }
    return found;
}

static struct AudioUsbFormat *AudioUsbFindFormat(struct AudioUsbDriver *audioUsbDriver, struct PcmInfo *pcmInfo,
    int usbPcmFormat, const enum AudioStreamType streamType)
{
    struct DListHead *audioUsbFormatList = NULL;

    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbFormatList = &audioUsbDriver->renderUsbFormatList;
    } else {
        audioUsbFormatList = &audioUsbDriver->captureUsbFormatList;
    }

    if (DListIsEmpty(audioUsbFormatList)) {
        AUDIO_DEVICE_LOG_ERR("audioUsbFormatList is empty.");
        return NULL;
    }
    return SeekAudioUsbListFindFormat(audioUsbFormatList, pcmInfo, usbPcmFormat, streamType);
}

int32_t AudioFormatToBitWidth(enum AudioFormat format, uint32_t *bitWidth)
{
    if (bitWidth == NULL) {
        AUDIO_DEVICE_LOG_ERR("bitWidth is null.");
        return HDF_ERR_INVALID_PARAM;
    }
    switch (format) {
        case AUDIO_FORMAT_TYPE_PCM_8_BIT:
            *bitWidth = BIT_WIDTH8;
            break;

        case AUDIO_FORMAT_TYPE_PCM_16_BIT:
            *bitWidth = BIT_WIDTH16;
            break;

        case AUDIO_FORMAT_TYPE_PCM_24_BIT:
            *bitWidth = BIT_WIDTH24;
            break;

        case AUDIO_FORMAT_TYPE_PCM_32_BIT:
            *bitWidth = BIT_WIDTH32;
            break;

        default:
            AUDIO_DEVICE_LOG_ERR("format: %d is not define.", format);
            return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static struct PcmInfo *AudioUsbGetPcmInfo(struct AudioUsbDriver *audioUsbDriver, enum AudioStreamType streamType)
{
    if (streamType == AUDIO_RENDER_STREAM) {
        return &audioUsbDriver->renderPcmInfo;
    } else {
        return &audioUsbDriver->capturePcmInfo;
    }
}

static void AudioUsbInitPcmInfo(struct PcmInfo *pcmInfo, uint32_t channels, uint32_t rate, uint32_t bitWidth)
{
    if (pcmInfo == NULL) {
        return;
    }

    pcmInfo->channels = channels;
    pcmInfo->rate = rate;
    pcmInfo->bitWidth = bitWidth;
    pcmInfo->frameSize = channels * bitWidth / BIT_TO_BYTE;
    pcmInfo->isBigEndian = false;
}

static int32_t AudioUsbSetPcmInfo(struct AudioUsbDriver *audioUsbDriver, enum AudioStreamType streamType,
    uint32_t channels, uint32_t rate, uint32_t bitWidth)
{
    struct PcmInfo *pcmInfo = NULL;

    pcmInfo = AudioUsbGetPcmInfo(audioUsbDriver, streamType);
    if (pcmInfo == NULL) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbGetPcmInfo failed.");
        return HDF_FAILURE;
    }

    AudioUsbInitPcmInfo(pcmInfo, channels, rate, bitWidth);
    return HDF_SUCCESS;
}

static int32_t AudioUsbFindAndSetFormat(
    struct AudioUsbDriver *audioUsbDriver, struct PcmInfo *pcmInfo, enum AudioStreamType streamType)
{
    int32_t ret;
    uint32_t usbPcmFormat;
    struct AudioUsbFormat *audioUsbFormat = NULL;

    ret = AudioUSBPcmFormat(pcmInfo->bitWidth, pcmInfo->isBigEndian, &usbPcmFormat);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUSBPcmFormat failed.");
        return HDF_FAILURE;
    }

    audioUsbFormat = AudioUsbFindFormat(audioUsbDriver, pcmInfo, usbPcmFormat, streamType);
    if (audioUsbFormat == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbFormat is null.");
        return HDF_FAILURE;
    }

    ret = AudioSetFormat(audioUsbDriver, audioUsbFormat, streamType);
    if (ret < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioSetFormat failed.");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceHwParams(enum AudioStreamType streamType, uint32_t channels, uint32_t rate, uint32_t format)
{
    int32_t ret;
    struct AudioUsbDriver *audioUsbDriver = NULL;
    struct PcmInfo *pcmInfo = NULL;
    uint32_t bitWidth;

    AUDIO_DEVICE_LOG_INFO("entry.");

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is null.");
        return HDF_FAILURE;
    }

    ret = AudioFormatToBitWidth(format, &bitWidth);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioFormatToBitWidth failed.");
        return HDF_FAILURE;
    }

    ret = AudioUsbSetPcmInfo(audioUsbDriver, streamType, channels, rate, bitWidth);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbSetPcmInfo failed.");
        return HDF_FAILURE;
    }

    pcmInfo = AudioUsbGetPcmInfo(audioUsbDriver, streamType);
    if (pcmInfo == NULL) {
        AUDIO_DEVICE_LOG_ERR("pcmInfo is null.");
        return HDF_FAILURE;
    }

    ret = AudioUsbFindAndSetFormat(audioUsbDriver, pcmInfo, streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbFindAndSetFormat failed.");
        return HDF_FAILURE;
    }

    audioUsbDriver->needSetupEp = true;

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceStart(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceStop(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDevicePause(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceResume(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceShutdown(enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

int32_t AudioUsbDaiDeviceRelease(void)
{
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}
