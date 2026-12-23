/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "audio_common.h"
#include "audio_driver_log.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_device_object.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "osal_thread.h"
#include "osal_time.h"
#include "securec.h"

#define HDF_LOG_TAG audio_device_detect

#define AUDIO_PNP_MSG_LEN 256
#define DETECT_STACK_SIZE 10000
#define SLEEP_TIME        25
#define MAX_EVENT_NUMBER  10

struct HdfDeviceObject *g_device = NULL;
struct AudioEvent g_audioEvent[MAX_EVENT_NUMBER];
uint32_t g_eventNum = 0;
bool g_repotEventFlag = false;
OSAL_DECLARE_THREAD(audioDetectThread);

static int32_t HdfSbufWriteFormatData(struct HdfSBuf *buffData, struct AudioDevFormat *devFormat)
{
    if (buffData == NULL || devFormat == NULL) {
        AUDIO_DEVICE_LOG_ERR("renderDevFormat is null");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, devFormat->devPcmFormat)) {
        AUDIO_DEVICE_LOG_ERR("write devPcmFormat failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, devFormat->devChannls)) {
        AUDIO_DEVICE_LOG_ERR("write devChannls failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, devFormat->devRateCount)) {
        AUDIO_DEVICE_LOG_ERR("write devRateCount failed!");
        return HDF_FAILURE;
    }
    for (int i = 0; i < devFormat->devRateCount; i++) {
        if (!HdfSbufWriteUint32(buffData, devFormat->devRate[i])) {
            AUDIO_DEVICE_LOG_ERR("write devRate failed!");
            return HDF_FAILURE;
        }
    }

    return HDF_SUCCESS;
}

static int32_t HdfSbufWriteDevicDesData(struct HdfSBuf *buffData, struct AudioEvent *audioEvent)
{
    int32_t ret;

    if (!HdfSbufWriteUint32(buffData, audioEvent->deviceDescription->supportRender)) {
        AUDIO_DEVICE_LOG_ERR("write supportRender failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, audioEvent->deviceDescription->supportCapture)) {
        AUDIO_DEVICE_LOG_ERR("write supportCapture failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, audioEvent->deviceDescription->renderFormatCount)) {
        AUDIO_DEVICE_LOG_ERR("write renderFormatCount failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, audioEvent->deviceDescription->captureFormatCount)) {
        AUDIO_DEVICE_LOG_ERR("write captureFormatCount failed!");
        return HDF_FAILURE;
    }

    if (audioEvent->deviceDescription->supportRender) {
        for (int i = 0; i < audioEvent->deviceDescription->renderFormatCount; i++) {
            ret = HdfSbufWriteFormatData(buffData, &audioEvent->deviceDescription->renderDevFormat[i]);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("HdfSbufWriteFormatData failed!");
                return HDF_FAILURE;
            }
        }
    }

    if (audioEvent->deviceDescription->supportCapture) {
        for (int i = 0; i < audioEvent->deviceDescription->captureFormatCount; i++) {
            ret = HdfSbufWriteFormatData(buffData, &audioEvent->deviceDescription->captureDevFormat[i]);
            if (ret != HDF_SUCCESS) {
                AUDIO_DEVICE_LOG_ERR("HdfSbufWriteFormatData failed!");
                return HDF_FAILURE;
            }
        }
    }

    return HDF_SUCCESS;
}

static int32_t HdfSbufWriteData(struct HdfSBuf *buffData, struct AudioEvent *audioEvent)
{
    if (buffData == NULL || audioEvent == NULL || audioEvent->audioCardInfo == NULL ||
        audioEvent->deviceDescription == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteUint32(buffData, audioEvent->eventType)) {
        AUDIO_DEVICE_LOG_ERR("write eventType failed!");
        return HDF_FAILURE;
    }

    if (!HdfSbufWriteUint32(buffData, audioEvent->deviceType)) {
        AUDIO_DEVICE_LOG_ERR("write deviceType failed!");
        return HDF_FAILURE;
    }

    if (!HdfSbufWriteString(buffData, audioEvent->audioCardInfo->cardName)) {
        AUDIO_DEVICE_LOG_ERR("write cardName failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteString(buffData, audioEvent->audioCardInfo->dmaName)) {
        AUDIO_DEVICE_LOG_ERR("write dmaName failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteString(buffData, audioEvent->audioCardInfo->daiName)) {
        AUDIO_DEVICE_LOG_ERR("write daiName failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufWriteString(buffData, audioEvent->audioCardInfo->codecName)) {
        AUDIO_DEVICE_LOG_ERR("write codecName failed!");
        return HDF_FAILURE;
    }
    if (HdfSbufWriteDevicDesData(buffData, audioEvent) != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("HdfSbufWriteDevicDesData failed!");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

static void FreeEventResources(struct AudioCardInfo *audioCardInfo, struct AudioDeviceDescription *deviceDescription,
    struct AudioDevFormat *renderDevFormat, struct AudioDevFormat *captureDevFormat)
{
    OsalMemFree(audioCardInfo);
    OsalMemFree(deviceDescription);
    OsalMemFree(renderDevFormat);
    OsalMemFree(captureDevFormat);
}

static int32_t ValidateEventParams(struct AudioEvent *audioEvent)
{
    if (audioEvent == NULL || audioEvent->deviceDescription == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null!");
        return HDF_ERR_INVALID_PARAM;
    }

    if (g_eventNum >= MAX_EVENT_NUMBER) {
        AUDIO_DEVICE_LOG_ERR("The number of events exceeds the range!");
        return HDF_FAILURE;
    }

    if (audioEvent->deviceDescription->renderFormatCount > MAX_DEVICE_FORMATE_COUNT) {
        AUDIO_DEVICE_LOG_ERR("renderFormatCount is error!");
        return HDF_ERR_INVALID_PARAM;
    }

    if (audioEvent->deviceDescription->captureFormatCount > MAX_DEVICE_FORMATE_COUNT) {
        AUDIO_DEVICE_LOG_ERR("captureFormatCount is error!");
        return HDF_ERR_INVALID_PARAM;
    }

    return HDF_SUCCESS;
}

static void CopyAudioCardInfo(struct AudioCardInfo *dst, const struct AudioCardInfo *src)
{
    if (dst == NULL || src == NULL) {
        return;
    }

    memcpy_s(dst->cardName, MAX_DEVICE_NAME_LEN, src->cardName, MAX_DEVICE_NAME_LEN);
    memcpy_s(dst->dmaName, MAX_DEVICE_NAME_LEN, src->dmaName, MAX_DEVICE_NAME_LEN);
    memcpy_s(dst->daiName, MAX_DEVICE_NAME_LEN, src->daiName, MAX_DEVICE_NAME_LEN);
    memcpy_s(dst->codecName, MAX_DEVICE_NAME_LEN, src->codecName, MAX_DEVICE_NAME_LEN);
}

static void CopyDevFormat(struct AudioDevFormat *dst, const struct AudioDevFormat *src, int32_t formatCount)
{
    int32_t i;
    int32_t j;

    if (dst == NULL || src == NULL || formatCount <= 0) {
        return;
    }

    for (i = 0; i < formatCount; i++) {
        dst[i].devPcmFormat = src[i].devPcmFormat;
        dst[i].devChannls = src[i].devChannls;
        dst[i].devRateCount = src[i].devRateCount;
        for (j = 0; j < dst[i].devRateCount; j++) {
            dst[i].devRate[j] = src[i].devRate[j];
        }
    }
}

static int32_t AllocAndCopyDeviceDescription(struct AudioDeviceDescription *dstDesc,
    const struct AudioDeviceDescription *srcDesc, struct AudioDevFormat **renderDevFormat,
    struct AudioDevFormat **captureDevFormat)
{
    dstDesc->supportRender = srcDesc->supportRender;
    dstDesc->supportCapture = srcDesc->supportCapture;
    dstDesc->renderFormatCount = srcDesc->renderFormatCount;
    dstDesc->captureFormatCount = srcDesc->captureFormatCount;

    AUDIO_DEVICE_LOG_INFO(
        "renderFormatCount: %d captureFormatCount: %d", dstDesc->renderFormatCount, dstDesc->captureFormatCount);

    *renderDevFormat = OsalMemCalloc(sizeof(struct AudioDevFormat) * MAX_DEVICE_FORMATE_COUNT);
    if (*renderDevFormat == NULL) {
        AUDIO_DEVICE_LOG_ERR("renderDevFormat OsalMemCalloc failed!");
        return HDF_ERR_MALLOC_FAIL;
    }

    *captureDevFormat = OsalMemCalloc(sizeof(struct AudioDevFormat) * MAX_DEVICE_FORMATE_COUNT);
    if (*captureDevFormat == NULL) {
        AUDIO_DEVICE_LOG_ERR("captureDevFormat OsalMemCalloc failed!");
        return HDF_ERR_MALLOC_FAIL;
    }

    if (dstDesc->supportRender) {
        CopyDevFormat(*renderDevFormat, srcDesc->renderDevFormat, dstDesc->renderFormatCount);
    }

    if (dstDesc->supportCapture) {
        CopyDevFormat(*captureDevFormat, srcDesc->captureDevFormat, dstDesc->captureFormatCount);
    }

    dstDesc->renderDevFormat = *renderDevFormat;
    dstDesc->captureDevFormat = *captureDevFormat;

    return HDF_SUCCESS;
}

static int32_t SaveReportEvent(struct AudioEvent *audioEvent)
{
    struct AudioCardInfo *audioCardInfo = NULL;
    struct AudioDeviceDescription *deviceDescription = NULL;
    struct AudioDevFormat *renderDevFormat = NULL;
    struct AudioDevFormat *captureDevFormat = NULL;
    int32_t ret;

    ret = ValidateEventParams(audioEvent);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("g_eventNum: %d", g_eventNum);

    audioCardInfo = OsalMemCalloc(sizeof(struct AudioCardInfo));
    if (audioCardInfo == NULL) {
        AUDIO_DEVICE_LOG_ERR("audioCardInfo OsalMemCalloc failed!");
        return HDF_ERR_MALLOC_FAIL;
    }

    deviceDescription = OsalMemCalloc(sizeof(struct AudioDeviceDescription));
    if (deviceDescription == NULL) {
        AUDIO_DEVICE_LOG_ERR("deviceDescription OsalMemCalloc failed!");
        FreeEventResources(audioCardInfo, NULL, NULL, NULL);
        return HDF_ERR_MALLOC_FAIL;
    }

    CopyAudioCardInfo(audioCardInfo, audioEvent->audioCardInfo);

    g_audioEvent[g_eventNum].eventType = audioEvent->eventType;
    g_audioEvent[g_eventNum].deviceType = audioEvent->deviceType;
    g_audioEvent[g_eventNum].audioCardInfo = audioCardInfo;

    ret = AllocAndCopyDeviceDescription(
        deviceDescription, audioEvent->deviceDescription, &renderDevFormat, &captureDevFormat);
    if (ret != HDF_SUCCESS) {
        FreeEventResources(audioCardInfo, deviceDescription, renderDevFormat, captureDevFormat);
        return ret;
    }

    g_audioEvent[g_eventNum].deviceDescription = deviceDescription;
    g_eventNum++;
    g_repotEventFlag = true;

    AUDIO_DEVICE_LOG_INFO("Success");
    return HDF_SUCCESS;
}

int32_t AudioReportEventService(struct AudioEvent *audioEvent)
{
    uint32_t id;
    int ret;
    struct HdfSBuf *buffData = NULL;

    if (g_device == NULL || audioEvent == NULL || audioEvent->audioCardInfo == NULL) {
        AUDIO_DEVICE_LOG_ERR("device is NULL!");
        return HDF_ERR_INVALID_PARAM;
    }

    buffData = HdfSbufObtainDefaultSize();
    if (buffData == NULL) {
        AUDIO_DEVICE_LOG_ERR("fail to obtain sbuf data");
        return HDF_FAILURE;
    }

    id = audioEvent->eventType;
    ret = HdfSbufWriteData(buffData, audioEvent);
    if (ret != HDF_SUCCESS) {
        HdfSbufRecycle(buffData);
        AUDIO_DEVICE_LOG_ERR("HdfSbufWriteData failed");
        return HDF_FAILURE;
    }

    if (HdfDeviceSendEvent(g_device, id, buffData) != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("HdfDeviceSendEvent failed");
        ret = SaveReportEvent(audioEvent);
        if (ret != HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("SaveReportEvent failed");
            HdfSbufRecycle(buffData);
            return HDF_FAILURE;
        }
    }

    HdfSbufRecycle(buffData);

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

static int32_t AudioDeviceDetectDriverBind(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("input para is NULL.");
        return HDF_FAILURE;
    }

    static struct IAudioDeviceDetectService sampleDriverA = {
        .ReportEventService = AudioReportEventService,
    };
    device->service = &sampleDriverA.ioService;

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

static int AudioSapmThread(void *data)
{
    int ret;
    int index = 0;
    struct HdfSBuf *buffData = NULL;

    OsalSleep(SLEEP_TIME);
    if (!g_repotEventFlag || g_device == NULL) {
        return HDF_SUCCESS;
    }

    for (int i = 0; i < g_eventNum; i++) {
        index = i;
        if (g_audioEvent[i].audioCardInfo == NULL || g_audioEvent[i].deviceDescription->renderDevFormat == NULL ||
            g_audioEvent[i].deviceDescription->captureDevFormat == NULL || g_audioEvent[i].deviceDescription == NULL) {
            AUDIO_DEVICE_LOG_ERR("event is invalid");
            goto error;
        }

        buffData = HdfSbufObtainDefaultSize();
        if (buffData == NULL) {
            AUDIO_DEVICE_LOG_ERR("fail to obtain sbuf data");
            goto error;
        }
        ret = HdfSbufWriteData(buffData, &g_audioEvent[i]);
        if (ret != HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("HdfSbufWriteData failed");
            goto error;
        }
        if (HdfDeviceSendEvent(g_device, HDF_AUDIO_DEVICE_ADD, buffData) != HDF_SUCCESS) {
            AUDIO_DEVICE_LOG_ERR("send sensor data event failed");
            goto error;
        }
        HdfSbufRecycle(buffData);
        OsalMemFree(g_audioEvent[i].audioCardInfo);
        OsalMemFree(g_audioEvent[i].deviceDescription->renderDevFormat);
        OsalMemFree(g_audioEvent[i].deviceDescription->captureDevFormat);
        OsalMemFree(g_audioEvent[i].deviceDescription);
    }

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
error:
    HdfSbufRecycle(buffData);
    OsalMemFree(g_audioEvent[index].audioCardInfo);
    OsalMemFree(g_audioEvent[index].deviceDescription->renderDevFormat);
    OsalMemFree(g_audioEvent[index].deviceDescription->captureDevFormat);
    OsalMemFree(g_audioEvent[index].deviceDescription);
    return HDF_FAILURE;
}

static int32_t AudioDeviceDetectDriverInit(struct HdfDeviceObject *device)
{
    int ret;
    char *detectThreadName = "audio_device_detect";
    struct OsalThreadParam threadCfg;

    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("device is NULL.");
        return HDF_ERR_INVALID_OBJECT;
    }
    g_device = device;

    ret = OsalThreadCreate(&audioDetectThread, (OsalThreadEntry)AudioSapmThread, (void *)g_device);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("create sapm thread fail, ret=%d", ret);
        return HDF_FAILURE;
    }

    (void)memset_s(&threadCfg, sizeof(threadCfg), 0, sizeof(threadCfg));
    threadCfg.name = detectThreadName;
    threadCfg.priority = OSAL_THREAD_PRI_DEFAULT;
    threadCfg.stackSize = DETECT_STACK_SIZE;
    ret = OsalThreadStart(&audioDetectThread, &threadCfg);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("start sapm thread fail, ret=%d", ret);
        OsalThreadDestroy(&audioDetectThread);
        return HDF_FAILURE;
    }

    AUDIO_DEVICE_LOG_INFO("success.");
    return HDF_SUCCESS;
}

static void AudioDeviceDetectDriverRelease(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("device is NULL");
        return;
    }
    for (int i = 0; i < g_eventNum; i++) {
        if (g_audioEvent[i].audioCardInfo != NULL) {
            OsalMemFree(g_audioEvent[i].audioCardInfo);
            g_audioEvent[i].audioCardInfo = NULL;
        }
    }

    OsalThreadDestroy(&audioDetectThread);
}

/* HdfDriverEntry definitions */
struct HdfDriverEntry g_audioDeviceDetectDriverEntry = {
    .moduleVersion = 1,
    .moduleName = "AUDIO_DEVICE_DETECT",
    .Bind = AudioDeviceDetectDriverBind,
    .Init = AudioDeviceDetectDriverInit,
    .Release = AudioDeviceDetectDriverRelease,
};
HDF_INIT(g_audioDeviceDetectDriverEntry);
