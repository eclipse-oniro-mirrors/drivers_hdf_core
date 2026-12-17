/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_usb_dma_ops.h"
#include <linux/device.h>
#include <linux/dma-mapping.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_dma.h>
#include <linux/stat.h>
#include <linux/string.h>
#include <linux/suspend.h>
#include <linux/sysfs.h>
#include <linux/usb.h>
#include <linux/usb/audio.h>
#include <linux/vmalloc.h>

#include "audio_driver_log.h"
#include "dma_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_log.h"

#include "audio_usb_common.h"
#include "audio_usb_endpoints.h"
#include "audio_usb_linux.h"
#include "audio_usb_parse_interface.h"
#include "audio_usb_validate_desc.h"
#include "osal_io.h"
#include "osal_time.h"
#include "osal_uaccess.h"

#include "osal_mem.h"
#include "securec.h"

#define HDF_LOG_TAG HDF_AUDIO_USB

#define I2S_TXDR 0x24
#define I2S_RXDR 0x28

#define MAX_BUFF_SIZE  (128 * 1024)
#define CURE_BUFF_SIZE (16 * 1024)
static const uint32_t g_periodSize = (4 * 1024);
#define PERIOD_COUNT 4

#define DMA_TX_CHANNEL  0
#define DMA_RX_CHANNEL  1
#define DMA_CHANNEL_MAX 2

#define SUBSTREAM_FLAG_DATA_EP_STARTED 0
#define SUBSTREAM_FLAG_SYNC_EP_STARTED 1

#define SYNC_INTERVAL_0  0
#define SYNC_INTERVAL_1  1
#define SYNC_INTERVAL_2  2
#define SYNC_INTERVAL_3  3
#define SYNC_INTERVAL_16 16
#define SYNC_REFRESH_1   1
#define SYNC_REFRESH_9   9

#define USB_ENDPOINT_INDEX_0       0
#define USB_ENDPOINT_INDEX_1       1
#define USB_ENDPOINT_INDEX_2       2
#define USB_DATA_SILENCE_THRESHOLD 6

#define AUDIO_USB_PCM_RATE_CONTINUOUS (1 << 30) /* continuous range */

static struct AudioUsbDriver *g_audioUsbDriver = NULL;

int32_t AudioUsbDmaDeviceInit(char *serviceName)
{
    g_audioUsbDriver = GetLinuxAudioUsb(serviceName);
    if (g_audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is failed.");
        return HDF_FAILURE;
    }

    g_audioUsbDriver->renderBufInfo.wbufOffSet = 0;
    g_audioUsbDriver->renderBufInfo.rbufOffSet = 0;
    g_audioUsbDriver->captureBufInfo.wbufOffSet = 0;
    g_audioUsbDriver->captureBufInfo.rbufOffSet = 0;
    DListHeadInit(&g_audioUsbDriver->endpointList);

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

void AudioUsbDmaDeviceRelease(void)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;
    struct AudioUsbEndpoint *endpoint = NULL;
    struct AudioUsbEndpoint *endpointTmp = NULL;
    struct AudioUsbFormat *audioUsbFormat = NULL;
    struct AudioUsbFormat *audioUsbFormatTmp = NULL;

    if (g_audioUsbDriver == NULL) {
        return;
    }
    audioUsbDriver = g_audioUsbDriver;

    DLIST_FOR_EACH_ENTRY_SAFE(endpoint, endpointTmp, &audioUsbDriver->endpointList, struct AudioUsbEndpoint, list) {
        if (endpoint != NULL) {
            AudioUsbEndpointRelease(endpoint);
            DListRemove(&endpoint->list);
            OsalMemFree(endpoint);
        }
    }

    DLIST_FOR_EACH_ENTRY_SAFE(
        audioUsbFormat, audioUsbFormatTmp, &audioUsbDriver->renderUsbFormatList, struct AudioUsbFormat, list) {
        if (audioUsbFormat != NULL) {
            DListRemove(&audioUsbFormat->list);
            OsalMemFree(audioUsbFormat);
        }
    }
    DLIST_FOR_EACH_ENTRY_SAFE(
        audioUsbFormat, audioUsbFormatTmp, &audioUsbDriver->captureUsbFormatList, struct AudioUsbFormat, list) {
        if (audioUsbFormat != NULL) {
            DListRemove(&audioUsbFormat->list);
            OsalMemFree(audioUsbFormat);
        }
    }
    g_audioUsbDriver = NULL;
}

static int32_t AudioUsbAutoresume(struct AudioUsbDriver *audioUsbDriver)
{
    int32_t err;
    AUDIO_DEVICE_LOG_DEBUG("entry.");

    if (atomic_read(&audioUsbDriver->shutdown)) {
        return -EIO;
    }
    if (atomic_inc_return(&audioUsbDriver->active) != 1) { /* result is greater than or equal to zero */
        return HDF_SUCCESS;
    }

    if (audioUsbDriver->usbIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("usbIf is null.");
        return HDF_FAILURE;
    }

    err = usb_autopm_get_interface(audioUsbDriver->usbIf);
    if (err < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("usb_autopm_get_interface failed.");
        /* rollback */
        usb_autopm_put_interface(audioUsbDriver->usbIf);
        atomic_dec(&audioUsbDriver->active);
        return err;
    }

    return HDF_SUCCESS;
}

int32_t AudioUsbDmaBufAlloc(const enum AudioStreamType streamType, uint32_t bufSize, unsigned long *virtAddr)
{
    uint32_t preallocBufSize;
    int32_t ret;
    struct AudioUsbDriver *audioUsbDriver = NULL;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("hdfAudioUsbDriver is null.");
        return HDF_FAILURE;
    }

    ret = AudioUsbAutoresume(audioUsbDriver);
    if (ret != 0) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbAutoresume is failed.");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_CAPTURE_STREAM) {
        if (audioUsbDriver->captureBufInfo.virtAddr == NULL) {
            preallocBufSize = MAX_BUFF_SIZE;
            audioUsbDriver->captureBufInfo.virtAddr = __vmalloc(preallocBufSize, GFP_KERNEL | __GFP_HIGHMEM);
        }
    } else if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderBufInfo.virtAddr == NULL) {
            preallocBufSize = MAX_BUFF_SIZE;
            audioUsbDriver->renderBufInfo.virtAddr = __vmalloc(preallocBufSize, GFP_KERNEL | __GFP_HIGHMEM);
        }
    } else {
        AUDIO_DEVICE_LOG_ERR("stream Type is invalude.");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaBufFree(const enum AudioStreamType streamType)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL || audioUsbDriver->usbIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is null.");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_CAPTURE_STREAM) {
        if (audioUsbDriver->captureBufInfo.virtAddr != NULL) {
            vfree(audioUsbDriver->captureBufInfo.virtAddr);
            audioUsbDriver->captureBufInfo.virtAddr = NULL;
        }
    } else if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderBufInfo.virtAddr != NULL) {
            vfree(audioUsbDriver->renderBufInfo.virtAddr);
            audioUsbDriver->renderBufInfo.virtAddr = NULL;
        }
    } else {
        AUDIO_DEVICE_LOG_ERR("stream Type is invalude.");
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_DEBUG("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaRequestChannel(const enum AudioStreamType streamType)
{
    AUDIO_DEVICE_LOG_DEBUG("sucess");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaConfigHwParams(const enum AudioStreamType streamType, uint32_t bufferSize, uint32_t frameSize)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is null.");
        return HDF_FAILURE;
    }
    if (bufferSize > MAX_BUFF_SIZE) {
        AUDIO_DEVICE_LOG_ERR("bufferSize is too large %d.", bufferSize);
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderBufInfo.periodSize = bufferSize / PERIOD_COUNT;
        audioUsbDriver->renderBufInfo.cirBufSize = bufferSize;
        audioUsbDriver->renderBufInfo.periodCount = PERIOD_COUNT;
    } else {
        audioUsbDriver->captureBufInfo.periodSize = bufferSize / PERIOD_COUNT;
        audioUsbDriver->captureBufInfo.cirBufSize = bufferSize;
        audioUsbDriver->captureBufInfo.periodCount = PERIOD_COUNT;
    }

    audioUsbDriver->needSetupEp = true;

    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

static int32_t BytesToFrames(uint32_t frameBits, uint32_t size, uint32_t *pointer)
{
    if (pointer == NULL || frameBits == 0) {
        AUDIO_DEVICE_LOG_ERR("input para is error.");
        return HDF_FAILURE;
    }
    *pointer = size / frameBits;
    return HDF_SUCCESS;
}

int32_t AudioUsbPcmPointer(const enum AudioStreamType streamType, uint32_t *pointer)
{
    uint32_t hwptrDone;
    struct AudioUsbDriver *audioUsbDriver = NULL;

    if (pointer == NULL) {
        AUDIO_DEVICE_LOG_ERR("PlatformData is null.");
        return HDF_FAILURE;
    }
    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is null.");
        return HDF_FAILURE;
    }

    if (atomic_read(&audioUsbDriver->shutdown)) {
        AUDIO_DEVICE_LOG_ERR("UsbDriver is shutdown.");
        return HDF_FAILURE; // AUDIO_USB_PCM_POS_XRUN
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderPcmInfo.frameSize == 0) {
            AUDIO_DEVICE_LOG_ERR("render frameSize is invaled.");
            return HDF_FAILURE;
        }
        hwptrDone = audioUsbDriver->renderHwptr;
        *pointer = hwptrDone / audioUsbDriver->renderPcmInfo.frameSize;
    } else {
        if (audioUsbDriver->capturePcmInfo.frameSize == 0) {
            AUDIO_DEVICE_LOG_ERR("capture frameSize is invaled.");
            return HDF_FAILURE;
        }
        hwptrDone = audioUsbDriver->captureHwptr;
        *pointer = hwptrDone / audioUsbDriver->capturePcmInfo.frameSize;
    }

    if (streamType == AUDIO_CAPTURE_STREAM) {
        if (audioUsbDriver->captureTransferTimeout) {
            AUDIO_DEVICE_LOG_ERR("capture transfer timeout.");
            return HDF_ERR_TIMEOUT;
        }
    }

    return HDF_SUCCESS;
}

/*
 * configure endpoint params
 *
 * called  during initial setup and upon resume
 */
static int32_t AudioUsbConfigureEndpoint(const enum AudioStreamType streamType)
{
    int32_t ret = 0;
    struct AudioUsbEndpoint *dataEndpoint = NULL;
    struct AudioUsbEndpoint *syncEndpoint = NULL;
    struct AudioUsbDriver *audioUsbDriver = NULL;
    struct PcmInfo pcmInfo;
    struct CircleBufInfo bufInfo;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("hdfAudioUsbDriver is null.");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        dataEndpoint = audioUsbDriver->renderDataEndpoint;
        if (dataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("renderDataEndpoint is null.");
            return HDF_FAILURE;
        }
        pcmInfo = audioUsbDriver->renderPcmInfo;
        bufInfo = audioUsbDriver->renderBufInfo;
        syncEndpoint = audioUsbDriver->renderSyncEndpoint;

        /* format changed */
        ret =
            AudioUsbEndpointSetParams(dataEndpoint, &pcmInfo, &bufInfo, audioUsbDriver->renderUsbFormat, syncEndpoint);
        if (ret < HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("AudioUsbEndpointSetParams is failed %d.", ret);
            return ret;
        }
    } else {
        dataEndpoint = audioUsbDriver->captureDataEndpoint;
        if (dataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("captureDataEndpoint is null.");
            return HDF_FAILURE;
        }

        pcmInfo = audioUsbDriver->capturePcmInfo;
        bufInfo = audioUsbDriver->captureBufInfo;
        syncEndpoint = audioUsbDriver->captureSyncEndpoint;

        /* format changed */
        ret =
            AudioUsbEndpointSetParams(dataEndpoint, &pcmInfo, &bufInfo, audioUsbDriver->captureUsbFormat, syncEndpoint);
        if (ret < HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("AudioUsbEndpointSetParams is failed %d.", ret);
            return ret;
        }
    }

    return ret;
}

static int32_t AudioUsbStartEndpoints(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbEndpoint *dataEndpoint,
    struct AudioUsbEndpoint *syncEndpoint, unsigned long *flags)
{
    int32_t err;

    if (audioUsbDriver == NULL || dataEndpoint == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return -EINVAL;
    }
    if (!test_and_set_bit(SUBSTREAM_FLAG_DATA_EP_STARTED, flags)) {
        err = AudioUsbEndpointStart(dataEndpoint);
        if (err < HDF_SUCCESS) {
            clear_bit(SUBSTREAM_FLAG_DATA_EP_STARTED, flags);
            AUDIO_DEVICE_LOG_ERR("AudioUsbEndpointStart failed.");
            return err;
        }
    }

    if (syncEndpoint && !test_and_set_bit(SUBSTREAM_FLAG_SYNC_EP_STARTED, flags)) {
        if (dataEndpoint->iface != syncEndpoint->iface || dataEndpoint->altsetting != syncEndpoint->altsetting) {
            err = usb_set_interface(audioUsbDriver->dev, syncEndpoint->iface, syncEndpoint->altsetting);
            if (err < HDF_SUCCESS) {
                clear_bit(SUBSTREAM_FLAG_SYNC_EP_STARTED, flags);
                AUDIO_DEVICE_LOG_ERR(
                    "%d:%d: cannot set interface (%d)\n", syncEndpoint->iface, syncEndpoint->altsetting, err);
                return -EIO;
            }
        }
        syncEndpoint->syncSlaveEndpoint = dataEndpoint;
        err = AudioUsbEndpointStart(syncEndpoint);
        if (err < HDF_SUCCESS) {
            clear_bit(SUBSTREAM_FLAG_SYNC_EP_STARTED, flags);
            AUDIO_DEVICE_LOG_ERR("AudioUsbEndpointStart is failed.");
            return err;
        }
    }

    return HDF_SUCCESS;
}

static int32_t AudioUsbBytesToFrames(struct AudioUsbDriver *audioUsbDriver, const enum AudioStreamType streamType)
{
    int32_t ret;
    if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderDataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("renderDataEndpoint is null.");
            return HDF_FAILURE;
        }
        /* some unit conversions in runtime */
        ret = BytesToFrames(audioUsbDriver->renderPcmInfo.frameSize, audioUsbDriver->renderDataEndpoint->maxPackSize,
            &audioUsbDriver->renderDataEndpoint->maxFrameSize);
        if (ret != HDF_SUCCESS) {
            return ret;
        }
        ret = BytesToFrames(audioUsbDriver->renderPcmInfo.frameSize, audioUsbDriver->renderDataEndpoint->curPackSize,
            &audioUsbDriver->renderDataEndpoint->curframesize);
        if (ret != HDF_SUCCESS) {
            return ret;
        }
    } else {
        if (audioUsbDriver->captureDataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("captureDataEndpoint is null.");
            return HDF_FAILURE;
        }
        /* some unit conversions in runtime */
        ret = BytesToFrames(audioUsbDriver->capturePcmInfo.frameSize, audioUsbDriver->captureDataEndpoint->maxPackSize,
            &audioUsbDriver->captureDataEndpoint->maxFrameSize);
        if (ret != HDF_SUCCESS) {
            return ret;
        }

        ret = BytesToFrames(audioUsbDriver->capturePcmInfo.frameSize, audioUsbDriver->captureDataEndpoint->curPackSize,
            &audioUsbDriver->captureDataEndpoint->curframesize);
        if (ret != HDF_SUCCESS) {
            return ret;
        }
    }
    return HDF_SUCCESS;
}

static int32_t AudioUsbSetupEp(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat,
    const enum AudioStreamType streamType, uint32_t rate)
{
    struct usb_host_interface *alts = NULL;
    struct usb_interface *iface = NULL;
    struct usb_device *dev = NULL;
    int32_t ret;

    dev = interface_to_usbdev(audioUsbDriver->usbIf);
    if (dev == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb dev is null.");
        return HDF_FAILURE;
    }

    iface = usb_ifnum_to_if(dev, audioUsbFormat->iface);
    if (iface == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb iface is null.");
        return HDF_FAILURE;
    }

    alts = &iface->altsetting[audioUsbFormat->altsetIdx];
    if (alts == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb alts is null.");
        return HDF_FAILURE;
    }

    ret = AudioUsbInitSampleRate(audioUsbDriver, audioUsbFormat->iface, alts, audioUsbFormat, rate);
    if (ret < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbInitSampleRate failed.");
        return ret;
    }

    ret = AudioUsbConfigureEndpoint(streamType);
    if (ret < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbConfigureEndpoint failed.");
        return ret;
    }

    return HDF_SUCCESS;
}

static int32_t AudioUsbGetFormatAndRate(struct AudioUsbDriver *audioUsbDriver, const enum AudioStreamType streamType,
    struct AudioUsbFormat **audioUsbFormat, uint32_t *rate)
{
    if (streamType == AUDIO_RENDER_STREAM) {
        *audioUsbFormat = audioUsbDriver->renderUsbFormat;
        *rate = audioUsbDriver->renderPcmInfo.rate;
    } else {
        *audioUsbFormat = audioUsbDriver->captureUsbFormat;
        *rate = audioUsbDriver->capturePcmInfo.rate;
    }
    return HDF_SUCCESS;
}

static int32_t AudioUsbSetFormat(
    struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat, const enum AudioStreamType streamType)
{
    int32_t ret;

    ret = AudioSetFormat(audioUsbDriver, audioUsbFormat, streamType);
    if (ret < 0) {
        AUDIO_DEVICE_LOG_ERR("AudioSetFormat failed.");
        return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static int32_t AudioUsbSetupEpIfNeeded(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat,
    const enum AudioStreamType streamType, uint32_t rate)
{
    int32_t ret;

    if (!audioUsbDriver->needSetupEp) {
        return HDF_SUCCESS;
    }

    ret = AudioUsbSetupEp(audioUsbDriver, audioUsbFormat, streamType, rate);
    if (ret != HDF_SUCCESS) {
        return HDF_FAILURE;
    }
    audioUsbDriver->needSetupEp = false;
    return HDF_SUCCESS;
}

static void AudioUsbResetStreamPointer(struct AudioUsbDriver *audioUsbDriver, const enum AudioStreamType streamType)
{
    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderHwptr = 0;
        audioUsbDriver->renderTransferDone = 0;
        audioUsbDriver->renderBufInfo.wbufOffSet = 0;
        audioUsbDriver->renderBufInfo.rbufOffSet = 0;
        audioUsbDriver->renderTransferTimeout = false;
        memset_s(audioUsbDriver->renderBufInfo.virtAddr, MAX_BUFF_SIZE, 0, MAX_BUFF_SIZE);
    } else {
        audioUsbDriver->captureHwptr = 0;
        audioUsbDriver->captureTransferDone = 0;
        audioUsbDriver->captureBufInfo.wbufOffSet = 0;
        audioUsbDriver->captureBufInfo.rbufOffSet = 0;
        audioUsbDriver->captureTransferTimeout = false;
        memset_s(audioUsbDriver->captureBufInfo.virtAddr, MAX_BUFF_SIZE, 0, MAX_BUFF_SIZE);
    }
}

int32_t AudioUsbDmaPrep(const enum AudioStreamType streamType)
{
    int32_t ret;
    struct AudioUsbDriver *audioUsbDriver = NULL;
    struct AudioUsbFormat *audioUsbFormat = NULL;
    uint32_t rate;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver is null.");
        return HDF_FAILURE;
    }

    ret = AudioUsbGetFormatAndRate(audioUsbDriver, streamType, &audioUsbFormat, &rate);
    if (ret != HDF_SUCCESS) {
        return HDF_FAILURE;
    }

    ret = AudioUsbSetFormat(audioUsbDriver, audioUsbFormat, streamType);
    if (ret != HDF_SUCCESS) {
        return HDF_FAILURE;
    }

    ret = AudioUsbSetupEpIfNeeded(audioUsbDriver, audioUsbFormat, streamType, rate);
    if (ret != HDF_SUCCESS) {
        return HDF_FAILURE;
    }

    ret = AudioUsbBytesToFrames(audioUsbDriver, streamType);
    if (ret != HDF_SUCCESS) {
        return HDF_FAILURE;
    }

    AudioUsbResetStreamPointer(audioUsbDriver, streamType);

    AUDIO_DEVICE_LOG_INFO("Success");
    return HDF_SUCCESS;
}

static void AudioUsbCopyToUrb(struct AudioUsbDriver *audioUsbDriver, struct urb *urb, int offset, uint32_t bytes)
{
    uint32_t bytes1;

    if (audioUsbDriver == NULL || urb == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return;
    }

    if (audioUsbDriver->renderBufInfo.rbufOffSet == audioUsbDriver->renderBufInfo.wbufOffSet &&
        audioUsbDriver->renderBufInfo.trafCompCount > USB_DATA_SILENCE_THRESHOLD) {
        if (audioUsbDriver->renderHwptr + bytes > audioUsbDriver->renderBufInfo.cirBufSize) {
            /* err, the transferred area goes over buffer boundary. */
            bytes1 = audioUsbDriver->renderBufInfo.cirBufSize - audioUsbDriver->renderHwptr;

            memset_s(urb->transfer_buffer + offset, bytes1, 0, bytes1);
            memset_s(urb->transfer_buffer + offset + bytes1, bytes - bytes1, 0, bytes - bytes1);
        } else {
            memset_s(urb->transfer_buffer + offset, bytes, 0, bytes);
        }
    } else {
        if (audioUsbDriver->renderHwptr + bytes > audioUsbDriver->renderBufInfo.cirBufSize) {
            /* err, the transferred area goes over buffer boundary. */
            bytes1 = audioUsbDriver->renderBufInfo.cirBufSize - audioUsbDriver->renderHwptr;
            (void)memcpy_s(urb->transfer_buffer + offset, bytes1,
                (char *)audioUsbDriver->renderBufInfo.virtAddr + audioUsbDriver->renderHwptr, bytes1);
            (void)memcpy_s(urb->transfer_buffer + offset + bytes1, bytes - bytes1,
                (char *)audioUsbDriver->renderBufInfo.virtAddr, bytes - bytes1);
        } else {
            (void)memcpy_s(urb->transfer_buffer + offset, bytes,
                (char *)audioUsbDriver->renderBufInfo.virtAddr + audioUsbDriver->renderHwptr, bytes);
        }
    }
    audioUsbDriver->renderHwptr += bytes;

    if (audioUsbDriver->renderHwptr >= audioUsbDriver->renderBufInfo.cirBufSize) {
        audioUsbDriver->renderHwptr -= audioUsbDriver->renderBufInfo.cirBufSize;
    }
}

static uint32_t AudioUsbCalcPacketCount(struct AudioUsbEndpoint *ep, uint32_t packetSize)
{
    uint32_t counts;

    if (packetSize != 0) {
        counts = packetSize;
    } else if (ep->syncMasterEndpoint) {
        counts = AudioUsbEndpointSlaveNextPacketSize(ep);
    } else {
        counts = AudioUsbEndpointNextPacketSize(ep);
    }

    return counts;
}

static void AudioUsbSetupIsoPacket(
    struct urb *urb, struct AudioUsbEndpoint *ep, uint32_t index, uint32_t counts, uint32_t *frames)
{
    uint32_t len;
    struct usb_host_endpoint *uhep = NULL;
    int32_t max;

    if (urb == NULL || ep == NULL || frames == NULL || urb->dev == NULL) {
        return;
    }

    uhep = usb_pipe_endpoint(urb->dev, urb->pipe);
    if (uhep == NULL) {
        return;
    }

    max = usb_endpoint_maxp(&uhep->desc);
    len = counts * ep->stride;

    /* Validate and adjust packet length if needed */
    if ((len < 0 || len > max) && (ep->stride != 0)) {
        counts = max / ep->stride;
        len = counts * ep->stride;
    }

    /* Set up descriptor */
    urb->iso_frame_desc[index].offset = *frames * ep->stride;
    urb->iso_frame_desc[index].length = len;
    *frames += counts;
    urb->number_of_packets++;
}

static bool AudioUsbCheckPeriodBoundary(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbEndpoint *ep)
{
    if (audioUsbDriver->renderTransferDone >= audioUsbDriver->renderBufInfo.periodSize) {
        audioUsbDriver->renderTransferDone -= audioUsbDriver->renderBufInfo.periodSize;
        audioUsbDriver->frameLimit = 0;
        return true;
    }

    if (audioUsbDriver->renderTransferDone >= audioUsbDriver->frameLimit && !AudioUsbEndpointImplicitFeedbackSink(ep)) {
        return true;
    }

    return false;
}

static void AudioUsbUpdataEndpointPacket(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbUrbCtx *ctx,
    struct AudioUsbEndpoint *ep, struct urb *urb, uint32_t *frames)
{
    uint32_t i;
    uint32_t counts;
    bool periodElapsed = false;

    if (audioUsbDriver == NULL || ctx == NULL || ep == NULL || urb == NULL || frames == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return;
    }

    if (ctx->packets > MAX_PACKS_HS || urb->dev == NULL || urb->dev->state < USB_STATE_UNAUTHENTICATED) {
        AUDIO_DEVICE_LOG_ERR("input param is invalid.");
        return;
    }

    if (usb_pipe_endpoint(urb->dev, urb->pipe) == NULL) {
        AUDIO_DEVICE_LOG_ERR("uhep is invalid.");
        return;
    }

    for (i = 0; i < ctx->packets; i++) {
        counts = AudioUsbCalcPacketCount(ep, ctx->packetSize[i]);
        AudioUsbSetupIsoPacket(urb, ep, i, counts, frames);
        audioUsbDriver->renderTransferDone += counts;

        periodElapsed = AudioUsbCheckPeriodBoundary(audioUsbDriver, ep);
        if (periodElapsed) {
            break;
        }
    }
}

static void AudioUsbPreparePlaybackUrb(struct AudioUsbDriver *audioUsbDriver, struct urb *urb)
{
    struct AudioUsbEndpoint *ep = NULL;
    uint32_t frames;
    uint32_t bytes;
    unsigned long flags;

    if (audioUsbDriver == NULL || urb == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return;
    }

    ep = audioUsbDriver->renderDataEndpoint;
    if (ep == NULL) {
        AUDIO_DEVICE_LOG_ERR("ep is null.");
        return;
    }

    frames = 0;
    urb->number_of_packets = 0;
    spin_lock_irqsave(&audioUsbDriver->lock, flags);
    audioUsbDriver->frameLimit += ep->maxUrbFrames;

    AudioUsbUpdataEndpointPacket(audioUsbDriver, urb->context, ep, urb, &frames);
    bytes = frames * ep->stride;
    /* usual PCM */
    AudioUsbCopyToUrb(audioUsbDriver, urb, 0, bytes);

    spin_unlock_irqrestore(&audioUsbDriver->lock, flags);
    urb->transfer_buffer_length = bytes;
}

/*
 * process after playback data complete
 * - decrease the delay count again
 */
static void AudioUsbRetirePlaybackUrb(struct AudioUsbDriver *audioUsbDriver, struct urb *urb)
{
    (void)audioUsbDriver;
    (void)urb;
    return;
}

static void AudioUsbRetireCaptureUrb(struct AudioUsbDriver *audioUsbDriver, struct urb *urb)
{
    uint32_t frameSize;
    uint32_t frames;
    uint32_t bytes;
    uint32_t oldptr;
    uint32_t offset;
    uint32_t i;
    unsigned long flags;
    unsigned char *capPoint = NULL;

    frameSize = audioUsbDriver->capturePcmInfo.frameSize;

    for (i = 0; i < urb->number_of_packets; i++) {
        offset = urb->iso_frame_desc[i].offset;
        capPoint = (unsigned char *)urb->transfer_buffer + offset;

        bytes = urb->iso_frame_desc[i].actual_length;
        frames = bytes / frameSize;

        if (bytes % audioUsbDriver->capturePcmInfo.frameSize != 0) {
            bytes = frames * frameSize;
            AUDIO_DEVICE_LOG_INFO("capture bytes = %d", bytes);
        }

        spin_lock_irqsave(&audioUsbDriver->lock, flags);
        oldptr = audioUsbDriver->captureHwptr;
        audioUsbDriver->captureHwptr += bytes;
        if (audioUsbDriver->captureHwptr >= audioUsbDriver->captureBufInfo.cirBufSize) {
            audioUsbDriver->captureHwptr -= audioUsbDriver->captureBufInfo.cirBufSize;
        }
        frames = (bytes + (oldptr % frameSize)) / frameSize;
        audioUsbDriver->captureTransferDone += frames;
        spin_unlock_irqrestore(&audioUsbDriver->lock, flags);

        /* copy a data chunk */
        if (oldptr + bytes > audioUsbDriver->captureBufInfo.cirBufSize) {
            uint32_t bytes1 = audioUsbDriver->captureBufInfo.cirBufSize - oldptr;
            (void)memcpy_s((char *)audioUsbDriver->captureBufInfo.virtAddr + oldptr, bytes1, capPoint, bytes1);
            (void)memcpy_s(
                (char *)audioUsbDriver->captureBufInfo.virtAddr, bytes - bytes1, capPoint + bytes1, bytes - bytes1);
        } else {
            (void)memcpy_s((char *)audioUsbDriver->captureBufInfo.virtAddr + oldptr, bytes, capPoint, bytes);
        }
        audioUsbDriver->captureBufInfo.wbufOffSet += bytes;
    }
}

static void AudioUsbStopEndpoints(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbEndpoint *dataEndpoint,
    struct AudioUsbEndpoint *syncEndpoint, unsigned long *flags)
{
    if (test_and_clear_bit(SUBSTREAM_FLAG_SYNC_EP_STARTED, flags)) {
        AudioUsbEndpointStop(syncEndpoint);
    }

    if (test_and_clear_bit(SUBSTREAM_FLAG_DATA_EP_STARTED, flags)) {
        AudioUsbEndpointStop(dataEndpoint);
    }
}

int32_t AudioUsbDmaStop(const enum AudioStreamType streamType)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;
    AUDIO_DEVICE_LOG_INFO("entry.");

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("audio usb driver is null.");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderDataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("audio render data endpoint is null.");
            return HDF_FAILURE;
        }
        audioUsbDriver->renderDataEndpoint->AudioPrepareDataUrb = NULL;
        /* keep AudioRetireDataUrb for delay calculation */
        audioUsbDriver->renderDataEndpoint->AudioRetireDataUrb = AudioUsbRetirePlaybackUrb;
        AudioUsbStopEndpoints(audioUsbDriver, audioUsbDriver->renderDataEndpoint, audioUsbDriver->renderSyncEndpoint,
            &audioUsbDriver->renderFlags);
        audioUsbDriver->renderRunning = false;
        audioUsbDriver->renderTransferTimeout = false;
    } else {
        if (audioUsbDriver->captureDataEndpoint == NULL) {
            AUDIO_DEVICE_LOG_ERR("audio capture data endpoint is null.");
            return HDF_FAILURE;
        }
        audioUsbDriver->captureDataEndpoint->AudioRetireDataUrb = NULL;
        AudioUsbStopEndpoints(audioUsbDriver, audioUsbDriver->captureDataEndpoint, audioUsbDriver->captureSyncEndpoint,
            &audioUsbDriver->captureFlags);
        audioUsbDriver->captureRunning = false;
        audioUsbDriver->captureTransferTimeout = false;
    }

    AUDIO_DEVICE_LOG_DEBUG("success");
    return HDF_SUCCESS;
}
int32_t AudioUsbDmaStart(const enum AudioStreamType streamType)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;
    int32_t ret;
    AUDIO_DEVICE_LOG_DEBUG("entry.");

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb driver is null.");
        return HDF_FAILURE;
    }
    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderDataEndpoint->AudioPrepareDataUrb = AudioUsbPreparePlaybackUrb;
        audioUsbDriver->renderDataEndpoint->AudioRetireDataUrb = AudioUsbRetirePlaybackUrb;
        audioUsbDriver->renderBufInfo.trafCompCount = 0;
        ret = AudioUsbStartEndpoints(audioUsbDriver, audioUsbDriver->renderDataEndpoint,
            audioUsbDriver->renderSyncEndpoint, &audioUsbDriver->renderFlags);
        if (ret < 0) {
            AUDIO_DEVICE_LOG_ERR("AudioUsbStartEndpoints failed.");
            return ret;
        }
        audioUsbDriver->renderRunning = true;
        audioUsbDriver->renderTransferTimeout = false;
    } else {
        audioUsbDriver->captureDataEndpoint->AudioRetireDataUrb = AudioUsbRetireCaptureUrb;
        audioUsbDriver->captureBufInfo.trafCompCount = 0;
        ret = AudioUsbStartEndpoints(audioUsbDriver, audioUsbDriver->captureDataEndpoint,
            audioUsbDriver->captureSyncEndpoint, &audioUsbDriver->captureFlags);
        if (ret < 0) {
            AUDIO_DEVICE_LOG_ERR("AudioUsbStartEndpoints failed.");
            return ret;
        }
        audioUsbDriver->captureRunning = true;
        audioUsbDriver->captureTransferTimeout = false;
    }

    audioUsbDriver->triggerTstampPendingUpdate = true;

    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaPause(const enum AudioStreamType streamType)
{
    int32_t ret;
    ret = AudioUsbDmaStop(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("audio usb dma pause failed.");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaResume(const enum AudioStreamType streamType)
{
    int32_t ret;
    ret = AudioUsbDmaStart(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("audio usb dma resume failed.");
        return ret;
    }
    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

int32_t AudioUsbDmaWrite(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;
    int32_t ret;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb driver is null.");
        return HDF_FAILURE;
    }

    if (buffer == NULL) {
        AUDIO_DEVICE_LOG_ERR("input buffer is null");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_RENDER_STREAM && audioUsbDriver->renderTransferTimeout) {
        AUDIO_DEVICE_LOG_ERR("render transfer is timeout");
        return HDF_ERR_TIMEOUT;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        if (audioUsbDriver->renderBufInfo.virtAddr == NULL) {
            AUDIO_DEVICE_LOG_ERR("renderVirtAddr is null");
            return HDF_FAILURE;
        }
        ret = memcpy_s((char *)(audioUsbDriver->renderBufInfo.virtAddr) + offset, buffSize, buffer, buffSize);
        if (ret != 0) {
            AUDIO_DEVICE_LOG_ERR("memcpy_s failed.");
            return HDF_FAILURE;
        }
        audioUsbDriver->renderBufInfo.wbufOffSet += buffSize;
    } else {
        AUDIO_DEVICE_LOG_ERR("streamType is error");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

int32_t AudioUsbDmaRead(const enum AudioStreamType streamType, uint32_t offset, uint32_t buffSize, char *buffer)
{
    struct AudioUsbDriver *audioUsbDriver = NULL;
    int32_t ret;

    audioUsbDriver = g_audioUsbDriver;
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb driver is null.");
        return HDF_FAILURE;
    }

    if (streamType == AUDIO_CAPTURE_STREAM && audioUsbDriver->captureTransferTimeout) {
        AUDIO_DEVICE_LOG_ERR("capture transfer is timeout");
        return HDF_ERR_TIMEOUT;
    }

    if (buffer == NULL) {
        AUDIO_DEVICE_LOG_ERR("input buffer is null");
        return HDF_FAILURE;
    }
    if (streamType == AUDIO_CAPTURE_STREAM) {
        if (audioUsbDriver->captureBufInfo.virtAddr == NULL) {
            AUDIO_DEVICE_LOG_ERR("captureVirtAddr is null");
            return HDF_FAILURE;
        }
        ret = memcpy_s(buffer, buffSize, (char *)(audioUsbDriver->captureBufInfo.virtAddr) + offset, buffSize);
        if (ret != 0) {
            AUDIO_DEVICE_LOG_ERR("memcpy_s failed.");
            return HDF_FAILURE;
        }
        audioUsbDriver->captureBufInfo.rbufOffSet += buffSize;
    } else {
        AUDIO_DEVICE_LOG_ERR("streamType is error");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

int32_t AudioUsbDmaRelease(void)
{
    AUDIO_DEVICE_LOG_DEBUG("success");
    return HDF_SUCCESS;
}
