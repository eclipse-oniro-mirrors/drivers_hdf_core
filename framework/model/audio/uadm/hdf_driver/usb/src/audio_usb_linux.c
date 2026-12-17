/*
 * Copyright (c) 2022 Huawei Device Co., Ltd.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_usb_linux.h"
#include <linux/bitops.h>
#include <linux/ctype.h>
#include <linux/init.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/usb.h>
#include <linux/usb/audio-v2.h>
#include <linux/usb/audio-v3.h>
#include <linux/usb/audio.h>
#include <linux/workqueue.h>

#include "audio_common.h"
#include "audio_driver_log.h"
#include "audio_usb_endpoints.h"
#include "audio_usb_parse_interface.h"
#include "audio_usb_validate_desc.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_device_object.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "osal_time.h"
#include "securec.h"

#define HDF_LOG_TAG HDF_AUDIO_USB

#define WAIT_FOR_HDF_START_MILLISECOND  3000
#define USB_SHIFT_SIZE_16               16
#define LOAD_AUDIO_USB_DRIVER_FREQUENCY 5

#define USB_DEFAULT_SET                    0
#define USB_DEFAULT_VAL                    0
#define MAX_USB_CARD_NUM                   10
#define USB_FIRST_REPORT_DELAY_TIME_SECOND (20 * 1000)

struct AudioUsbCardInfo g_cardInfo[MAX_USB_CARD_NUM];
static const struct IAudioDeviceDetectService *g_sampleService = NULL;
static uint32_t g_usbIndex = 0;

struct AudioUsbDriver *GetLinuxAudioUsb(char *serviceName)
{
    if (serviceName == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return NULL;
    }
    for (int i = 0; i < MAX_USB_CARD_NUM; i++) {
        if (g_cardInfo[i].valid && g_cardInfo[i].usbDriver != NULL) {
            if (strcmp(serviceName, g_cardInfo[i].usbDriver->codecName) == 0 ||
                strcmp(serviceName, g_cardInfo[i].usbDriver->daiName) == 0 ||
                strcmp(serviceName, g_cardInfo[i].usbDriver->dmaName) == 0) {
                return g_cardInfo[i].usbDriver;
            }
        }
    }

    return NULL;
}

uint32_t AudioUsbGetUsbId(uint32_t vendor, uint32_t product)
{
    // The usb id is composed of vendor id and product id.
    return (((vendor) << USB_SHIFT_SIZE_16) | (product));
}

static int32_t ValidateUsbInterface(struct usb_interface *usbIf, struct usb_device **usbDev,
    struct usb_interface_descriptor **inteDesc, uint32_t *ifNum)
{
    struct usb_interface *tmpIf = NULL;

    if (usbIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    *usbDev = interface_to_usbdev(usbIf);
    if (*usbDev == NULL) {
        AUDIO_DEVICE_LOG_ERR("usbDev is null");
        return HDF_FAILURE;
    }
    *inteDesc = AudioUsbGetIfaceDesc(&usbIf->altsetting[USB_DEFAULT_SET]);
    if (*inteDesc == NULL) {
        AUDIO_DEVICE_LOG_ERR("inteDesc is null");
        return HDF_FAILURE;
    }
    *ifNum = (*inteDesc)->bInterfaceNumber;
    tmpIf = usb_ifnum_to_if(*usbDev, *ifNum);
    if (tmpIf == NULL) {
        AUDIO_DEVICE_LOG_ERR("usb_ifnum_to_if returns NULL");
        return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static int32_t GetUsbProtocol(
    struct usb_device *usbDev, uint32_t ifNum, struct usb_interface_descriptor **altsd, uint32_t *protocol)
{
    struct usb_host_interface *hostIf = NULL;

    hostIf = &usb_ifnum_to_if(usbDev, ifNum)->altsetting[USB_DEFAULT_SET];
    *altsd = AudioUsbGetIfaceDesc(hostIf);
    if (*altsd == NULL) {
        AUDIO_DEVICE_LOG_ERR("altsd is NULL");
        return HDF_FAILURE;
    }
    *protocol = (*altsd)->bInterfaceProtocol;
    return HDF_SUCCESS;
}

static void InitAudioUsbDriverStruct(struct AudioUsbDriver *audioUsbDriver, struct usb_interface *usbIf,
    const struct usb_device_id *usbDevId, struct usb_device *usbDev, uint32_t ifNum)
{
    audioUsbDriver->pnpFlag = USB_DEFAULT_VAL;
    audioUsbDriver->usbDevId = usbDevId;
    audioUsbDriver->usbIf = usbIf;
    audioUsbDriver->usbId =
        AudioUsbGetUsbId(le16_to_cpu(usbDev->descriptor.idVendor), le16_to_cpu(usbDev->descriptor.idProduct));
    audioUsbDriver->sampleRateReadError = USB_DEFAULT_VAL;
    audioUsbDriver->ctrlIntf = &usbIf->altsetting[USB_DEFAULT_SET];
    audioUsbDriver->setup = USB_DEFAULT_VAL;
    audioUsbDriver->dev = usbDev;
    audioUsbDriver->ifNum = ifNum;
    init_waitqueue_head(&audioUsbDriver->shutdownWait);
    spin_lock_init(&audioUsbDriver->lock);
    atomic_set(&audioUsbDriver->active, 1);
    atomic_set(&audioUsbDriver->usageCount, USB_DEFAULT_VAL);
    atomic_set(&audioUsbDriver->shutdown, USB_DEFAULT_VAL);
    DListHeadInit(&audioUsbDriver->controlsList);
    DListHeadInit(&audioUsbDriver->renderUsbFormatList);
    DListHeadInit(&audioUsbDriver->captureUsbFormatList);
    DListHeadInit(&audioUsbDriver->endpointList);
    memset_s(audioUsbDriver->shortName, MAX_NAME_LENTH, 0, MAX_NAME_LENTH);
    memset_s(audioUsbDriver->dmaName, MAX_NAME_LENTH, 0, MAX_NAME_LENTH);
    memset_s(audioUsbDriver->daiName, MAX_NAME_LENTH, 0, MAX_NAME_LENTH);
    memset_s(audioUsbDriver->codecName, MAX_NAME_LENTH, 0, MAX_NAME_LENTH);
}

static int32_t InitUsbShortName(struct AudioUsbDriver *audioUsbDriver, struct usb_device *usbDev)
{
    if (!usbDev->descriptor.iProduct ||
        usb_string(usbDev, usbDev->descriptor.iProduct, audioUsbDriver->shortName, sizeof(audioUsbDriver->shortName)) <=
            0) {
        (void)sprintf_s(audioUsbDriver->shortName, MAX_NAME_LENTH - 1, "USB Device %#04x:%#04x",
            usbDev->descriptor.idVendor, usbDev->descriptor.idProduct);
    }
    AUDIO_DEVICE_LOG_INFO("shortName: %s", audioUsbDriver->shortName);
    return HDF_SUCCESS;
}

static int32_t ParseAudioInterfaces(
    struct AudioUsbDriver *audioUsbDriver, struct usb_host_interface *alts, uint32_t protocol, uint32_t ifNum)
{
    struct uac1_ac_header_descriptor *h1 = NULL;
    uint32_t i;

    if (protocol != UAC_VERSION_1) {
        AUDIO_DEVICE_LOG_ERR("usb version is not support");
        return HDF_ERR_NOT_SUPPORT;
    }
    if (ifNum > 0) {
        AUDIO_DEVICE_LOG_ERR("usb device is not support");
        return HDF_ERR_NOT_SUPPORT;
    }

    h1 = AudioUsbFindCsintDesc(alts->extra, alts->extralen, NULL, UAC_HEADER);
    if (h1 == NULL || h1->bLength < sizeof(*h1)) {
        AUDIO_DEVICE_LOG_ERR("cannot find UAC_HEADER");
        return HDF_FAILURE;
    }

    for (i = 0; i < h1->bInCollection; i++) {
        AudioUsbParseAudioInterface(audioUsbDriver, h1->baInterfaceNr[i]);
    }
    return HDF_SUCCESS;
}

static int32_t AudioUsbDriverInit(
    struct AudioUsbDriver *audioUsbDriver, struct usb_interface *usbIf, const struct usb_device_id *usbDevId)
{
    struct usb_device *usbDev = NULL;
    struct usb_interface_descriptor *inteDesc = NULL;
    struct usb_interface_descriptor *altsd = NULL;
    uint32_t ifNum;
    uint32_t protocol;
    int32_t ret;

    ret = ValidateUsbInterface(usbIf, &usbDev, &inteDesc, &ifNum);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    ret = GetUsbProtocol(usbDev, ifNum, &altsd, &protocol);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    InitAudioUsbDriverStruct(audioUsbDriver, usbIf, usbDevId, usbDev, ifNum);
    InitUsbShortName(audioUsbDriver, usbDev);

    return ParseAudioInterfaces(audioUsbDriver, &usbIf->altsetting[USB_DEFAULT_SET], protocol, ifNum);
}

static int32_t LoadUsbDriver(struct AudioUsbDriver *audioUsbDriver)
{
    uint32_t i = 0;
    int ret;
    while (i < LOAD_AUDIO_USB_DRIVER_FREQUENCY) {
        i++;
        OsalMSleep(WAIT_FOR_HDF_START_MILLISECOND);
        ret = sprintf_s(audioUsbDriver->dmaName, MAX_NAME_LENTH, "hdf_audio_usb_dma_%d", g_usbIndex);
        if (ret < 0) {
            AUDIO_DEVICE_LOG_ERR("sprintf_s dmaName failed");
            continue;
        }
        ret = AudioDriverLoad(audioUsbDriver->dmaName);
        if (ret != HDF_SUCCESS) {
            continue;
        }
        ret = sprintf_s(audioUsbDriver->daiName, MAX_NAME_LENTH, "hdf_audio_usb_dai_%d", g_usbIndex);
        if (ret < 0) {
            AUDIO_DEVICE_LOG_ERR("sprintf_s daiName failed");
            continue;
        }
        ret = AudioDriverLoad(audioUsbDriver->daiName);
        if (ret != HDF_SUCCESS) {
            continue;
        }
        ret = sprintf_s(audioUsbDriver->codecName, MAX_NAME_LENTH, "hdf_audio_usb_codec_%d", g_usbIndex);
        if (ret < 0) {
            AUDIO_DEVICE_LOG_ERR("sprintf_s codecName failed");
            continue;
        }
        ret = AudioDriverLoad(audioUsbDriver->codecName);
        if (ret != HDF_SUCCESS) {
            continue;
        }
        return HDF_SUCCESS;
    }

    return HDF_FAILURE;
}

static int32_t InitAudioUsbDriver(
    struct AudioUsbDriver *audioUsbDriver, struct usb_interface *usbIf, const struct usb_device_id *usbDevId)
{
    int32_t ret;

    ret = AudioUsbDriverInit(audioUsbDriver, usbIf, usbDevId);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("AudioUsbDriverInit is failed");
        return HDF_FAILURE;
    }

    ret = LoadUsbDriver(audioUsbDriver);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("LoadUsbDriver is failed");
        return HDF_FAILURE;
    }
    return HDF_SUCCESS;
}

static void ReportDeviceAddEvent(struct AudioUsbDriver *audioUsbDriver, struct AudioDevFormat *usbRenderDevFormat,
    struct AudioDevFormat *usbCaptureDevFormat)
{
    struct AudioEvent audioEvent;
    struct AudioCardInfo audioCardInfo;
    struct AudioDeviceDescription deviceDescription;
    int32_t ret;

    audioEvent.eventType = HDF_AUDIO_DEVICE_ADD;
    audioEvent.deviceType = HDF_AUDIO_USB_HEADSET;
    memcpy_s(audioCardInfo.cardName, MAX_DEVICE_NAME_LEN, audioUsbDriver->shortName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.dmaName, MAX_DEVICE_NAME_LEN, audioUsbDriver->dmaName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.daiName, MAX_DEVICE_NAME_LEN, audioUsbDriver->daiName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.codecName, MAX_DEVICE_NAME_LEN, audioUsbDriver->codecName, MAX_NAME_LENTH);
    audioEvent.audioCardInfo = &audioCardInfo;

    deviceDescription.supportRender = false;
    deviceDescription.supportCapture = false;
    ret = AudioUsbFindDevFormat(
        audioUsbDriver, usbRenderDevFormat, AUDIO_RENDER_STREAM, &deviceDescription.renderFormatCount);
    if (ret == HDF_SUCCESS) {
        deviceDescription.supportRender = true;
        deviceDescription.renderDevFormat = usbRenderDevFormat;
    }

    ret = AudioUsbFindDevFormat(
        audioUsbDriver, usbCaptureDevFormat, AUDIO_CAPTURE_STREAM, &deviceDescription.captureFormatCount);
    if (ret == HDF_SUCCESS) {
        deviceDescription.supportCapture = true;
        deviceDescription.captureDevFormat = usbCaptureDevFormat;
    }
    audioEvent.deviceDescription = &deviceDescription;
    g_sampleService->ReportEventService(&audioEvent);
}

static int32_t RegisterUsbDriver(struct AudioUsbDriver *audioUsbDriver)
{
    for (int num = 0; num < MAX_USB_CARD_NUM; num++) {
        if (!g_cardInfo[num].valid) {
            g_cardInfo[num].valid = true;
            g_cardInfo[num].usbDriver = audioUsbDriver;
            AUDIO_DEVICE_LOG_INFO("g_cardInfo num = %d", num);
            g_usbIndex = num;
            return HDF_SUCCESS;
        }
    }
    AUDIO_DEVICE_LOG_ERR("No available g_cardInfo slot");
    return HDF_FAILURE;
}

static int32_t LinuxAudioUsbProbe(struct usb_interface *usbIf, const struct usb_device_id *usbDevId)
{
    int32_t ret;
    struct AudioUsbDriver *audioUsbDriver = NULL;
    struct AudioDevFormat usbRenderDevFormat[MAX_DEVICE_FORMATE_COUNT];
    struct AudioDevFormat usbCaptureDevFormat[MAX_DEVICE_FORMATE_COUNT];

    AUDIO_DEVICE_LOG_INFO("entry");
    if (usbIf == NULL || usbDevId == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }

    audioUsbDriver = (struct AudioUsbDriver *)OsalMemCalloc(sizeof(struct AudioUsbDriver));
    if (audioUsbDriver == NULL) {
        AUDIO_DEVICE_LOG_ERR("OsalMemCalloc is failed");
        return HDF_FAILURE;
    }

    ret = InitAudioUsbDriver(audioUsbDriver, usbIf, usbDevId);
    if (ret != HDF_SUCCESS) {
        OsalMemFree(audioUsbDriver);
        return HDF_FAILURE;
    }

    if (g_sampleService == NULL) {
        g_sampleService =
            (const struct IAudioDeviceDetectService *)DevSvcManagerClntGetService("hdf_audio_detect_service");
        if (g_sampleService == NULL) {
            AUDIO_DEVICE_LOG_ERR("DevSvcManagerClntGetService is failed");
            OsalMemFree(audioUsbDriver);
            return HDF_FAILURE;
        }
    }

    if (strlen(audioUsbDriver->dmaName) == 0 || strlen(audioUsbDriver->daiName) == 0 ||
        strlen(audioUsbDriver->codecName) == 0) {
        AUDIO_DEVICE_LOG_ERR("audioUsbDriver initialization incomplete");
        OsalMemFree(audioUsbDriver);
        return HDF_FAILURE;
    }

    ReportDeviceAddEvent(audioUsbDriver, usbRenderDevFormat, usbCaptureDevFormat);

    if (RegisterUsbDriver(audioUsbDriver) != HDF_SUCCESS) {
        OsalMemFree(audioUsbDriver);
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success");
    return HDF_SUCCESS;
}

static int32_t FindUsbDriverByUsbId(uint32_t usbId, uint32_t *cardId)
{
    for (int num = 0; num < MAX_USB_CARD_NUM; num++) {
        if (g_cardInfo[num].valid && g_cardInfo[num].usbDriver != NULL) {
            AUDIO_DEVICE_LOG_INFO("g_cardInfo[num].usbDriver->usbId: %d", g_cardInfo[num].usbDriver->usbId);
            if (g_cardInfo[num].usbDriver->usbId == usbId) {
                *cardId = num;
                g_usbIndex = num;
                return HDF_SUCCESS;
            }
        }
    }
    return HDF_FAILURE;
}

static void CleanupUsbDriver(struct AudioUsbDriver *usbDriver, uint32_t cardId)
{
    struct AudioEvent audioEvent;
    struct AudioCardInfo audioCardInfo;
    struct AudioDeviceDescription deviceDescription;

    audioEvent.eventType = HDF_AUDIO_DEVICE_REMOVE;
    audioEvent.deviceType = HDF_AUDIO_USB_HEADSET;
    memcpy_s(audioCardInfo.cardName, MAX_DEVICE_NAME_LEN, usbDriver->shortName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.dmaName, MAX_DEVICE_NAME_LEN, usbDriver->dmaName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.daiName, MAX_DEVICE_NAME_LEN, usbDriver->daiName, MAX_NAME_LENTH);
    memcpy_s(audioCardInfo.codecName, MAX_DEVICE_NAME_LEN, usbDriver->codecName, MAX_NAME_LENTH);
    audioEvent.audioCardInfo = &audioCardInfo;
    deviceDescription.supportRender = false;
    deviceDescription.supportCapture = false;
    audioEvent.deviceDescription = &deviceDescription;
    g_sampleService->ReportEventService(&audioEvent);

    OsalMSleep(WAIT_FOR_HDF_START_MILLISECOND);
    AudioDriverUnload(usbDriver->dmaName);
    AudioDriverUnload(usbDriver->daiName);
    AudioDriverUnload(usbDriver->codecName);

    OsalMemFree(g_cardInfo[cardId].usbDriver);
    g_cardInfo[cardId].usbDriver = NULL;
    g_cardInfo[cardId].valid = false;
}

static void UpdateUsbIndex(void)
{
    for (int num = 0; num < MAX_USB_CARD_NUM; num++) {
        if (!g_cardInfo[num].valid) {
            g_usbIndex = num;
            break;
        }
    }
}

static void LinuxAudioUsbDisconnect(struct usb_interface *usbIf)
{
    struct AudioUsbDriver *usbDriver = NULL;
    struct usb_device *usbDev = NULL;
    uint32_t usbId;
    uint32_t cardId = 0;

    usbDev = interface_to_usbdev(usbIf);
    if (usbDev == NULL) {
        AUDIO_DEVICE_LOG_ERR("usbDev is NULL");
        return;
    }
    usbId = AudioUsbGetUsbId(le16_to_cpu(usbDev->descriptor.idVendor), le16_to_cpu(usbDev->descriptor.idProduct));

    AUDIO_DEVICE_LOG_INFO("usbId: %d", usbId);

    if (FindUsbDriverByUsbId(usbId, &cardId) != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("usbDriver is NULL");
        return;
    }
    usbDriver = g_cardInfo[cardId].usbDriver;

    wait_event(usbDriver->shutdownWait, !atomic_read(&usbDriver->usageCount));

    if (g_sampleService == NULL) {
        AUDIO_DEVICE_LOG_ERR("DevSvcManagerClntGetService is failed");
        OsalMemFree(usbDriver);
        return;
    }

    CleanupUsbDriver(usbDriver, cardId);
    UpdateUsbIndex();
}

/* Element 2 to Terminating */
static const struct usb_device_id g_linuxAudioUsbIds[2] = {
    {.bInterfaceClass = USB_CLASS_AUDIO,
     .match_flags = (USB_DEVICE_ID_MATCH_INT_CLASS | USB_DEVICE_ID_MATCH_INT_SUBCLASS),
     .bInterfaceSubClass = USB_SUBCLASS_AUDIOCONTROL},
};
MODULE_DEVICE_TABLE(usb, g_linuxAudioUsbIds);

static struct usb_driver g_linuxAudioUsbDriver = {
    .name = "hdf-audio-usb",
    .probe = LinuxAudioUsbProbe,
    .disconnect = LinuxAudioUsbDisconnect,
    .id_table = g_linuxAudioUsbIds,
    .supports_autosuspend = 0,
};
module_usb_driver(g_linuxAudioUsbDriver);
