/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/dma-mapping.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_dma.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include "audio_common.h"
#include "audio_driver_log.h"
#include "dma_driver_interface.h"
#include "hdf_base.h"
#include "hdf_device_desc.h"
#include "hdf_log.h"
#include "osal_io.h"
#include "osal_mem.h"
#include "osal_mutex.h"
#include "securec.h"

#define HDF_LOG_TAG audio_dma_device

#define MAX_TRANS_BUFF_SIZE (16 * 1024)

char *g_captureBuff = NULL;

static int32_t DmaDeviceInit(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;

    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaInit == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaInit function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaInit(dmaDevice->dmaDeviceName);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaInit failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaBufAlloc(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    enum AudioStreamType streamType;
    uint32_t preallocBufSize = 0;
    unsigned long virtDmaAddr = 0;
    int ret;
    struct DmaDevice *dmaDevice = NULL;

    AUDIO_DEVICE_LOG_INFO("entry!");

    if (data == NULL || reply == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(preallocBufSize))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaBufAlloc == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaBufAlloc function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaBufAlloc(streamType, preallocBufSize, &virtDmaAddr);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaBufAlloc failed!");
        return ret;
    }

    if (streamType == AUDIO_CAPTURE_STREAM && g_captureBuff == NULL) {
        g_captureBuff = OsalMemCalloc(MAX_TRANS_BUFF_SIZE);
        if (g_captureBuff == NULL) {
            AUDIO_DEVICE_LOG_ERR("OsalMemCalloc failed!");
            return HDF_FAILURE;
        }
    }
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaPrep(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaPrep == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaPrep function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaPrep(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaPrep failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaConfigHwParams(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t frameSize;
    uint32_t cirBuffSize;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &frameSize)) {
        AUDIO_DEVICE_LOG_ERR("read request frameSize failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &cirBuffSize)) {
        AUDIO_DEVICE_LOG_ERR("read request frameSize failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaConfigHwParams == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaConfigHwParams function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaConfigHwParams(streamType, cirBuffSize, frameSize);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaConfigHwParams failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaStart(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaStart == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaStart function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaStart(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaStart failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaWrite(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t offset;
    uint32_t buffSize;
    char *buffer = NULL;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &offset)) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &buffSize)) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadBuffer(data, (const void **)&(buffer), &buffSize)) {
        AUDIO_DEVICE_LOG_ERR("read request buf failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaWrite == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaWrite function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaWrite(streamType, offset, buffSize, buffer);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaWrite failed!");
        return ret;
    }

    return HDF_SUCCESS;
}

static int32_t DmaRead(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t offset;
    uint32_t buffSize;

    if (data == NULL || reply == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &offset)) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, &buffSize)) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaRead == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaRead function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaRead(streamType, offset, buffSize, g_captureBuff);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaRead failed!");
        return ret;
    }

    if (!HdfSbufWriteBuffer(reply, g_captureBuff, (uint32_t)buffSize)) {
        AUDIO_DEVICE_LOG_ERR("[HdfSbufWriteBuffer]-[buffer] failed!");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

static int32_t DmaPause(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaPause == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaPause function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaPause(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaPause failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaResume(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaResume == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaResume function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaResume(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaResume failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaStop(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaStop == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaStop function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaStop(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaStop failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaPointer(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;
    uint32_t pointer;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaPointer == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaPointer function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaPointer(streamType, &pointer);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaPointer failed!");
        return ret;
    }
    if (!HdfSbufWriteUint32(reply, pointer)) {
        AUDIO_DEVICE_LOG_ERR("read response status failed!");
        return HDF_FAILURE;
    }

    return HDF_SUCCESS;
}

static int32_t DmaBufFree(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;
    enum AudioStreamType streamType;

    if (data == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_FAILURE;
    }
    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    if (!HdfSbufReadUint32(data, (uint32_t *)&(streamType))) {
        AUDIO_DEVICE_LOG_ERR("read request frames failed!");
        return HDF_FAILURE;
    }

    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaBufFree == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaBufFree function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaBufFree(streamType);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaBufFree failed!");
        return ret;
    }

    if (streamType == AUDIO_CAPTURE_STREAM && g_captureBuff != NULL) {
        OsalMemFree(g_captureBuff);
        g_captureBuff = NULL;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static int32_t DmaRelease(const struct HdfDeviceIoClient *client, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    int ret;
    struct DmaDevice *dmaDevice = NULL;

    if (client == NULL || client->device == NULL || client->device->priv == NULL) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice is null!");
        return HDF_FAILURE;
    }
    dmaDevice = client->device->priv;
    if (dmaDevice->ops == NULL || dmaDevice->ops->DmaRelease == NULL) {
        AUDIO_DEVICE_LOG_ERR("DmaRelease function is null!");
        return HDF_FAILURE;
    }
    ret = dmaDevice->ops->DmaRelease();
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("dmaDevice DmaRelease failed!");
        return ret;
    }

    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

static struct DeviceDispCmdHandleList g_dmaDispCmdHandle[] = {
    {AUDIODRV_CTL_IOCTL_INIT,            DmaDeviceInit    },
    {AUDIODRV_CTL_IOCTL_BUFFER_ALLOC,    DmaBufAlloc      },
    {AUDIODRV_CTL_IOCTL_PREPARE,         DmaPrep          },
    {AUDIODRV_CTL_IOCTL_HARDWARE_PARAMS, DmaConfigHwParams},
    {AUDIODRV_CTL_IOCTL_START,           DmaStart         },
    {AUDIODRV_CTL_IOCTL_WRITE,           DmaWrite         },
    {AUDIODRV_CTL_IOCTL_READ,            DmaRead          },
    {AUDIODRV_CTL_IOCTL_PAUSE,           DmaPause         },
    {AUDIODRV_CTL_IOCTL_RESUME,          DmaResume        },
    {AUDIODRV_CTL_IOCTL_STOP,            DmaStop          },
    {AUDIODRV_CTL_IOCTL_POINTER,         DmaPointer       },
    {AUDIODRV_CTL_IOCTL_BUFFER_FREE,     DmaBufFree       },
    {AUDIODRV_CTL_IOCTL_RELEASE,         DmaRelease       },
};

struct OsalMutex g_dmaMutex;
static int32_t HdfDmaDriverDispatch(
    struct HdfDeviceIoClient *client, int cmdId, struct HdfSBuf *data, struct HdfSBuf *reply)
{
    OsalMutexLock(&g_dmaMutex);
    uint32_t count = sizeof(g_dmaDispCmdHandle) / sizeof(g_dmaDispCmdHandle[0]);
    uint32_t i = 0;
    int ret;

    for (i = 0; i < count; ++i) {
        if ((cmdId == (int32_t)(g_dmaDispCmdHandle[i].cmd)) && (g_dmaDispCmdHandle[i].func != NULL)) {
            ret = g_dmaDispCmdHandle[i].func(client, data, reply);
            OsalMutexUnlock(&g_dmaMutex);
            return ret;
        }
    }
    OsalMutexUnlock(&g_dmaMutex);
    AUDIO_DEVICE_LOG_ERR("invalid [cmdId=%d]", cmdId);
    return HDF_FAILURE;
}

/* HdfDriverEntry implementations */
int32_t AudioDmaDriverBind(struct HdfDeviceObject *device)
{
    const char *serviceName = NULL;

    if (device == NULL) {
        AUDIO_DEVICE_LOG_ERR("input para is NULL.");
        return HDF_FAILURE;
    }
    struct IDeviceIoService *dmaService;

    dmaService = OsalMemCalloc(sizeof(struct IDeviceIoService));
    if (dmaService == NULL) {
        AUDIO_DEVICE_LOG_ERR("OsalMemCalloc failed.");
        return HDF_FAILURE;
    }
    dmaService->Dispatch = HdfDmaDriverDispatch;
    device->service = dmaService;

    serviceName = HdfDeviceGetServiceName(device);
    if (serviceName == NULL) {
        AUDIO_DEVICE_LOG_ERR("HdfDeviceGetServiceName failed.");
        return HDF_FAILURE;
    }
    AUDIO_DEVICE_LOG_INFO("serviceName: %s ", serviceName);
    OsalMutexInit(&g_dmaMutex);
    AUDIO_DEVICE_LOG_INFO("success!");
    return HDF_SUCCESS;
}

void AudioDmaDriverRelease(struct HdfDeviceObject *device)
{
    if (device == NULL) {
        return;
    }
    if (device->service != NULL) {
        OsalMemFree(device->service);
    }

    AUDIO_DEVICE_LOG_INFO("success.\n");
    return;
}
