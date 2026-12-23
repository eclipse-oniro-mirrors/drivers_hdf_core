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

#define SYNC_INTERVAL_0  0
#define SYNC_INTERVAL_1  1
#define SYNC_INTERVAL_2  2
#define SYNC_INTERVAL_3  3
#define SYNC_INTERVAL_16 16
#define SYNC_REFRESH_1   1
#define SYNC_REFRESH_9   9

#define USB_ENDPOINT_INDEX_0 0
#define USB_ENDPOINT_INDEX_1 1
#define USB_ENDPOINT_INDEX_2 2

static void AudioUsbEndpointInit(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbEndpoint *ep,
    struct usb_host_interface *alts, uint32_t *epNum, int type)
{
    struct usb_device *dev = audioUsbDriver->dev;
    struct usb_endpoint_descriptor *epDesc = NULL;

    ep->audioUsbDriver = audioUsbDriver;
    spin_lock_init(&ep->lock);
    ep->type = type;
    ep->endpointNum = *epNum;
    ep->iface = alts->desc.bInterfaceNumber;
    ep->altsetting = alts->desc.bAlternateSetting;
    DListHeadInit(&ep->list);
    INIT_LIST_HEAD(&ep->readyPlaybackUrbs);
    *epNum &= USB_ENDPOINT_NUMBER_MASK;

    epDesc = AudioEndpointDescriptor(alts, USB_ENDPOINT_INDEX_1);
    if (epDesc == NULL) {
        AUDIO_DEVICE_LOG_ERR("Audio endpoint descriptor is null.");
        return;
    }
    if (type == AUDIO_USB_ENDPOINT_TYPE_SYNC) {
        if (epDesc->bLength >= USB_DT_ENDPOINT_AUDIO_SIZE && epDesc->bRefresh >= SYNC_REFRESH_1 &&
            epDesc->bRefresh <= SYNC_REFRESH_9) {
            ep->syncInterval = epDesc->bRefresh;
        } else if (AudioUsbGetSpeed(dev) == USB_SPEED_FULL) {
            ep->syncInterval = SYNC_INTERVAL_1;
        } else if (epDesc->bInterval >= SYNC_INTERVAL_1 && epDesc->bInterval <= SYNC_INTERVAL_16) {
            ep->syncInterval = epDesc->bInterval - SYNC_INTERVAL_1;
        } else {
            ep->syncInterval = SYNC_INTERVAL_3;
        }
        ep->syncMaxSize = le16_to_cpu(epDesc->wMaxPacketSize);
    }
}

static struct AudioUsbEndpoint *AudioUsbAddEndpoint(struct AudioUsbDriver *audioUsbDriver,
    struct usb_host_interface *alts, uint32_t epNum, const enum AudioStreamType streamType, int type)
{
    struct usb_device *dev = NULL;
    struct AudioUsbEndpoint *ep = NULL;
    bool isRender;

    if (audioUsbDriver == NULL || alts == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null.");
        return NULL;
    }

    if (audioUsbDriver->usbIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("usbIf is null.");
        return NULL;
    }
    dev = audioUsbDriver->dev;
    isRender = streamType == AUDIO_RENDER_STREAM ? true : false;

    mutex_lock(&audioUsbDriver->mutex);

    DLIST_FOR_EACH_ENTRY(ep, &audioUsbDriver->endpointList, struct AudioUsbEndpoint, list) {
        if (ep->endpointNum == epNum && ep->iface == alts->desc.bInterfaceNumber &&
            ep->altsetting == alts->desc.bAlternateSetting) {
            AUDIO_DEVICE_LOG_INFO("Render using endpoint %d in iface %d,%d\n", epNum, ep->iface, ep->altsetting);
            mutex_unlock(&audioUsbDriver->mutex);
            return ep;
        }
    }

    ep = OsalMemCalloc(sizeof(struct AudioUsbEndpoint));
    if (ep == NULL) {
        AUDIO_DEVICE_LOG_ERR("kzalloc failed.");
        mutex_unlock(&audioUsbDriver->mutex);
        return NULL;
    }

    AudioUsbEndpointInit(audioUsbDriver, ep, alts, &epNum, type);
    if (isRender) {
        ep->pipe = usb_sndisocpipe(dev, epNum);
    } else {
        ep->pipe = usb_rcvisocpipe(dev, epNum);
    }

    DListInsertHead(&ep->list, &audioUsbDriver->endpointList);
    ep->isImplicitFeedback = 0;
    mutex_unlock(&audioUsbDriver->mutex);
    return ep;
}

static int32_t AudioUsbGetEndpoint(struct AudioUsbFormat *audioUsbFormat, struct usb_host_interface *alts,
    uint32_t attr, int isRender, uint32_t *epNum)
{
    struct usb_endpoint_descriptor *epDesc = NULL;
    bool epTypeIsoc = false;
    bool epDescAudioSize = false;
    bool usbDirInva = false;

    if ((isRender != 0 && (attr == USB_ENDPOINT_SYNC_SYNC || attr == USB_ENDPOINT_SYNC_ADAPTIVE)) ||
        (isRender == 0 && attr != USB_ENDPOINT_SYNC_ADAPTIVE)) {
        return HDF_SUCCESS;
    }

    epDesc = AudioEndpointDescriptor(alts, USB_ENDPOINT_INDEX_1);
    if (epDesc == NULL) {
        AUDIO_DEVICE_LOG_ERR("Audio endpoint descriptor is null.");
        return HDF_FAILURE;
    }
    epTypeIsoc = ((epDesc->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) != USB_ENDPOINT_XFER_ISOC);
    epDescAudioSize = (epDesc->bLength >= USB_DT_ENDPOINT_AUDIO_SIZE);
    if (epTypeIsoc || (epDescAudioSize && epDesc->bSynchAddress != 0)) {
        AUDIO_DEVICE_LOG_ERR("%d:%d : invalid sync pipe. bmAttributes %02x, bLength %d, bSynchAddress %02x\n",
            audioUsbFormat->iface, audioUsbFormat->altsetting, epDesc->bmAttributes, epDesc->bLength,
            epDesc->bSynchAddress);
        if (isRender != 0 && attr == USB_ENDPOINT_SYNC_NONE) {
            return HDF_SUCCESS;
        }
        return -EINVAL;
    }
    *epNum = epDesc->bEndpointAddress;

    epDesc = AudioEndpointDescriptor(alts, 0);
    if (epDesc == NULL) {
        AUDIO_DEVICE_LOG_ERR("Audio endpoint descriptor is null.");
        return HDF_FAILURE;
    }
    epDescAudioSize = (epDesc->bLength >= USB_DT_ENDPOINT_AUDIO_SIZE && epDesc->bSynchAddress != 0);
    usbDirInva = (*epNum != (uint32_t)(epDesc->bSynchAddress | USB_DIR_IN) ||
        *epNum != (uint32_t)(epDesc->bSynchAddress & ~USB_DIR_IN));
    if (epDescAudioSize && isRender != 0 && usbDirInva) {
        AUDIO_DEVICE_LOG_ERR("%d:%d : invalid sync pipe. isRender %d, ep %02x, bSynchAddress %02x\n",
            audioUsbFormat->iface, audioUsbFormat->altsetting, isRender, *epNum, epDesc->bSynchAddress);
        if (attr == USB_ENDPOINT_SYNC_NONE) {
            return HDF_SUCCESS;
        }
        return -EINVAL;
    }

    return HDF_SUCCESS;
}

static void AudioUsbClearSyncEndpoint(
    struct AudioUsbDriver *audioUsbDriver, const enum AudioStreamType streamType, uint32_t attr)
{
    if (streamType == AUDIO_RENDER_STREAM) {
        if (attr != USB_ENDPOINT_SYNC_ASYNC) {
            audioUsbDriver->renderSyncEndpoint = NULL;
            audioUsbDriver->renderDataEndpoint->syncMasterEndpoint = NULL;
        }
    } else {
        if (attr != USB_ENDPOINT_SYNC_ADAPTIVE) {
            audioUsbDriver->captureSyncEndpoint = NULL;
            audioUsbDriver->captureDataEndpoint->syncMasterEndpoint = NULL;
        }
    }
}

static bool AudioUsbCheckImplicitFb(struct usb_host_interface *alts)
{
    struct usb_endpoint_descriptor *epDesc = NULL;

    epDesc = AudioEndpointDescriptor(alts, USB_ENDPOINT_INDEX_1);
    if (epDesc == NULL) {
        AUDIO_DEVICE_LOG_ERR("Audio endpoint descriptor is null.");
        return false;
    }
    return (epDesc->bmAttributes & USB_ENDPOINT_USAGE_MASK) == USB_ENDPOINT_USAGE_IMPLICIT_FB;
}

static struct AudioUsbEndpoint *AudioUsbCreateSyncEndpoint(struct AudioUsbDriver *audioUsbDriver,
    struct usb_host_interface *alts, uint32_t epNum, const enum AudioStreamType streamType, bool implicitFb)
{
    struct AudioUsbEndpoint *syncEndpoint = NULL;

    syncEndpoint = AudioUsbAddEndpoint(audioUsbDriver, alts, epNum, streamType,
        implicitFb ? AUDIO_USB_ENDPOINT_TYPE_DATA : AUDIO_USB_ENDPOINT_TYPE_SYNC);
    return syncEndpoint;
}

static void AudioUsbAssignSyncEndpoint(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbEndpoint *syncEndpoint,
    const enum AudioStreamType streamType, bool implicitFb)
{
    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderSyncEndpoint = syncEndpoint;
        audioUsbDriver->renderSyncEndpoint->isImplicitFeedback = implicitFb;
        audioUsbDriver->renderDataEndpoint->syncMasterEndpoint = audioUsbDriver->renderSyncEndpoint;
    } else {
        audioUsbDriver->captureSyncEndpoint = syncEndpoint;
        audioUsbDriver->captureSyncEndpoint->isImplicitFeedback = implicitFb;
        audioUsbDriver->captureDataEndpoint->syncMasterEndpoint = audioUsbDriver->captureSyncEndpoint;
    }
}

static int32_t AudioUsbSetSyncEndpoint(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat,
    const enum AudioStreamType streamType, struct usb_host_interface *alts, struct usb_interface_descriptor *altsd)
{
    uint32_t isRender = streamType;
    uint32_t attr;
    bool implicitFb;
    struct AudioUsbEndpoint *syncEndpoint = NULL;
    uint32_t epNum;
    int32_t ret;

    attr = audioUsbFormat->epAttr & USB_ENDPOINT_SYNCTYPE;
    AudioUsbClearSyncEndpoint(audioUsbDriver, streamType, attr);

    if (altsd->bNumEndpoints < USB_ENDPOINT_INDEX_2) {
        return HDF_SUCCESS;
    }

    ret = AudioUsbGetEndpoint(audioUsbFormat, alts, attr, isRender, &epNum);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    implicitFb = AudioUsbCheckImplicitFb(alts);

    syncEndpoint = AudioUsbCreateSyncEndpoint(audioUsbDriver, alts, epNum, streamType, implicitFb);
    if (syncEndpoint == NULL) {
        if (isRender && attr == USB_ENDPOINT_SYNC_NONE) {
            return HDF_SUCCESS;
        }
        return -EINVAL;
    }

    AudioUsbAssignSyncEndpoint(audioUsbDriver, syncEndpoint, streamType, implicitFb);
    return HDF_SUCCESS;
}

static int32_t AudioSetFormatSub(struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat,
    struct usb_host_interface *alts, struct usb_interface_descriptor *altsd, const enum AudioStreamType streamType)
{
    struct AudioUsbEndpoint *dataEndpoint = NULL;
    int ret;

    dataEndpoint =
        AudioUsbAddEndpoint(audioUsbDriver, alts, audioUsbFormat->endpoint, streamType, AUDIO_USB_ENDPOINT_TYPE_DATA);
    if (dataEndpoint == NULL) {
        AUDIO_DEVICE_LOG_ERR("dataEndpoint is null.");
        return -EINVAL;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderDataEndpoint = dataEndpoint;
    } else {
        audioUsbDriver->captureDataEndpoint = dataEndpoint;
    }

    ret = AudioUsbSetSyncEndpoint(audioUsbDriver, audioUsbFormat, streamType, alts, altsd);
    if (ret < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbSetSyncEndpoint failed.");
        return ret;
    }

    if (streamType == AUDIO_RENDER_STREAM) {
        audioUsbDriver->renderUsbFormat = audioUsbFormat;
    } else {
        audioUsbDriver->captureUsbFormat = audioUsbFormat;
    }

    return HDF_SUCCESS;
}

int32_t AudioSetFormat(
    struct AudioUsbDriver *audioUsbDriver, struct AudioUsbFormat *audioUsbFormat, const enum AudioStreamType streamType)
{
    struct usb_host_interface *alts = NULL;
    struct usb_interface_descriptor *altsd = NULL;
    struct usb_interface *iface = NULL;
    int ret;
    struct usb_device *dev = NULL;

    if (audioUsbFormat == NULL || audioUsbDriver == NULL || audioUsbDriver->usbIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("hdfAudioUsbDriver is null.");
        return HDF_FAILURE;
    }
    dev = audioUsbDriver->dev;
    if (dev == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb_device is null.");
        return HDF_FAILURE;
    }

    iface = usb_ifnum_to_if(dev, audioUsbFormat->iface);
    if (iface == NULL) {
        AUDIO_DEVICE_LOG_ERR("iface is null.");
        return -EINVAL;
    }

    alts = usb_altnum_to_altsetting(iface, audioUsbFormat->altsetting);
    if (alts == NULL) {
        AUDIO_DEVICE_LOG_ERR("alts is null.");
        return -EINVAL;
    }

    altsd = AudioUsbGetIfaceDesc(alts);
    if (altsd == NULL) {
        AUDIO_DEVICE_LOG_ERR("altsd is null.");
        return HDF_FAILURE;
    }

    /* set interface */
    if (iface->cur_altsetting != alts) {
        ret = usb_set_interface(dev, audioUsbFormat->iface, audioUsbFormat->altsetting);
        if (ret < HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("usb_set_interface failed.");
            return -EIO;
        }
    }

    ret = AudioSetFormatSub(audioUsbDriver, audioUsbFormat, alts, altsd, streamType);
    if (ret < HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioSetFormatSub failed.");
        return ret;
    }

    return HDF_SUCCESS;
}
