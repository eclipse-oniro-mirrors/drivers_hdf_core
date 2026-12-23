/*
 * Copyright (c) 2026 SwanLink (Jiangsu) Technology Development Co., LTD.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include <linux/device.h>
#include <linux/module.h>
#include <linux/of.h>

#include "audio_common.h"
#include "audio_driver_log.h"
#include "devmgr_service_clnt.h"
#include "devsvc_manager_clnt.h"
#include "i2c_if.h"
#include "osal_mem.h"
#include "securec.h"

#define HDF_LOG_TAG audio_driver

#define DMA_TRANSFER_MAX_COUNT 3

int32_t AudioDriverLoad(char *serviceName)
{
    struct DevmgrServiceClnt *hdf = NULL;
    int32_t ret = HDF_SUCCESS;

    if (serviceName == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_ERR_INVALID_PARAM;
    }

    hdf = DevmgrServiceClntGetInstance();
    if ((hdf == NULL || hdf->devMgrSvcIf == NULL || hdf->devMgrSvcIf->LoadDevice == NULL)) {
        AUDIO_DEVICE_LOG_ERR("DevmgrServiceClntGetInstance failed");
        return HDF_ERR_INVALID_OBJECT;
    }

    ret = hdf->devMgrSvcIf->LoadDevice(hdf->devMgrSvcIf, serviceName);
    if (ret == HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_INFO("serviceName[%s] load success", serviceName);
    } else if (ret == HDF_ERR_DEVICE_BUSY) {
        AUDIO_DEVICE_LOG_INFO("serviceName[%s] has been loaded", serviceName);
    } else {
        AUDIO_DEVICE_LOG_ERR("serviceName[%s] load fail", serviceName);
        return HDF_ERR_NOT_SUPPORT;
    }

    return ret;
}

int32_t AudioDriverUnload(char *serviceName)
{
    struct DevmgrServiceClnt *hdf = NULL;
    int32_t ret = HDF_SUCCESS;

    if (serviceName == NULL) {
        AUDIO_DEVICE_LOG_ERR("input param is null");
        return HDF_ERR_INVALID_PARAM;
    }

    hdf = DevmgrServiceClntGetInstance();
    if ((hdf == NULL || hdf->devMgrSvcIf == NULL || hdf->devMgrSvcIf->LoadDevice == NULL)) {
        AUDIO_DEVICE_LOG_ERR("DevmgrServiceClntGetInstance failed");
        return HDF_ERR_INVALID_OBJECT;
    }

    ret = hdf->devMgrSvcIf->UnloadDevice(hdf->devMgrSvcIf, serviceName);
    if (ret == HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_INFO("serviceName[%s] Unload success", serviceName);
    } else if (ret == HDF_ERR_DEVICE_BUSY) {
        AUDIO_DEVICE_LOG_INFO("serviceName[%s] has been Unloaded", serviceName);
    } else {
        AUDIO_DEVICE_LOG_ERR("serviceName[%s] Unload fail", serviceName);
        return HDF_ERR_NOT_SUPPORT;
    }

    return ret;
}

// release I2C object public function
static void I2cRelease(struct I2cMsg *msgs, int16_t msgSize, DevHandle i2cHandle)
{
    if (msgs != NULL) {
        if (msgSize == 0 && msgs->buf != NULL) {
            OsalMemFree(msgs->buf);
            msgs->buf = NULL;
        } else if (msgSize == 1 && msgs[0].buf != NULL) {
            OsalMemFree(msgs[0].buf);
            msgs[0].buf = NULL;
        } else if (msgSize >= I2C_MSG_NUM) {
            if (msgs[0].buf != NULL) {
                OsalMemFree(msgs[0].buf);
                msgs[0].buf = NULL;
            }
            if (msgs[1].buf != NULL) {
                OsalMemFree(msgs[1].buf);
                msgs[1].buf = NULL;
            }
        }
        AUDIO_DEVICE_LOG_DEBUG("OsalMemFree msgBuf success.\n");
    }
    // close i2c device
    if (i2cHandle != NULL) {
        I2cClose(i2cHandle);
        i2cHandle = NULL;
        AUDIO_DEVICE_LOG_DEBUG("I2cClose success.\n");
    }
}

static int32_t I2cMsgFill(struct I2cTransferParam *i2cTransferParam, const struct AudioAddrConfig *regAttr,
    uint16_t rwFlag, uint8_t *regs, struct I2cMsg *msgs)
{
    uint8_t *msgBuf = NULL;

    if (i2cTransferParam == NULL || regAttr == NULL || regs == NULL || msgs == NULL) {
        AUDIO_DEVICE_LOG_ERR("input invalid parameter.");
        return HDF_ERR_INVALID_PARAM;
    }

    if (rwFlag != 0 && rwFlag != I2C_FLAG_READ) {
        AUDIO_DEVICE_LOG_ERR("invalid rwFlag value: %d.", rwFlag);
        return HDF_ERR_INVALID_PARAM;
    }
    regs[0] = regAttr->addr;
    msgs[0].addr = i2cTransferParam->i2cDevAddr;
    msgs[0].flags = 0;
    msgs[0].len = i2cTransferParam->i2cRegDataLen + 1;
    AUDIO_DEVICE_LOG_DEBUG("msgs[0].addr=0x%02x, regs[0]=0x%02x.", msgs[0].addr, regs[0]);

    if (rwFlag == 0) { // write
        // S 11011A2A1 0 A ADDR A MS1 A LS1 A <....> P
        msgBuf = OsalMemCalloc(i2cTransferParam->i2cRegDataLen + 1);
        if (msgBuf == NULL) {
            AUDIO_DEVICE_LOG_ERR("[write]: malloc buf failed!");
            return HDF_ERR_MALLOC_FAIL;
        }
        msgBuf[0] = regs[0];
        if (i2cTransferParam->i2cRegDataLen == I2C_MSG_BUF_SIZE_1) {
            msgBuf[1] = (uint8_t)regAttr->value;
        } else if (i2cTransferParam->i2cRegDataLen == I2C_MSG_BUF_SIZE_2) {
            msgBuf[1] = (regAttr->value >> COMM_SHIFT_8BIT);                       // High 8 bit
            msgBuf[I2C_MSG_BUF_SIZE_2] = (uint8_t)(regAttr->value & COMM_MASK_FF); // Low 8 bit
        } else {
            AUDIO_DEVICE_LOG_ERR("i2cRegDataLen is invalid");
            return HDF_FAILURE;
        }
        msgs[0].buf = msgBuf;
    } else {
        // S 11011A2A1 0 A ADDR A Sr 11011A2A1 1 A MS1 A LS1 A <....> NA P
        msgBuf = OsalMemCalloc(i2cTransferParam->i2cRegDataLen);
        if (msgBuf == NULL) {
            AUDIO_DEVICE_LOG_ERR("[read]: malloc buf failed!");
            return HDF_ERR_MALLOC_FAIL;
        }
        msgs[0].len = 1;
        msgs[0].buf = regs;
        msgs[1].addr = i2cTransferParam->i2cDevAddr;
        msgs[1].flags = I2C_FLAG_READ;
        msgs[1].len = i2cTransferParam->i2cRegDataLen;
        msgs[1].buf = msgBuf;
    }

    return HDF_SUCCESS;
}

int32_t AudioI2cTransfer(struct I2cTransferParam *i2cTransferParam, struct AudioAddrConfig *regAttr, uint16_t rwFlag)
{
    int32_t ret;
    DevHandle i2cHandle;
    int16_t transferMsgCount = 1;
    uint8_t regs[I2C_REG_LEN];
    struct I2cMsg msgs[I2C_MSG_NUM];
    (void)memset_s(msgs, sizeof(struct I2cMsg) * I2C_MSG_NUM, 0, sizeof(struct I2cMsg) * I2C_MSG_NUM);

    if (i2cTransferParam == NULL || regAttr == NULL || rwFlag > 1) {
        AUDIO_DEVICE_LOG_ERR("invalid parameter.");
        return HDF_ERR_INVALID_PARAM;
    }
    i2cHandle = I2cOpen(i2cTransferParam->i2cBusNumber);
    if (i2cHandle == NULL) {
        AUDIO_DEVICE_LOG_ERR("open i2cBus:%u failed! i2cHandle:%p", i2cTransferParam->i2cBusNumber, i2cHandle);
        return HDF_FAILURE;
    }
    if (rwFlag == I2C_FLAG_READ) {
        transferMsgCount = I2C_MSG_NUM;
    }

    ret = I2cMsgFill(i2cTransferParam, regAttr, rwFlag, regs, msgs);
    if (ret != HDF_SUCCESS) {
        AUDIO_DEVICE_LOG_ERR("I2cMsgFill failed!");
        I2cClose(i2cHandle);
        return HDF_FAILURE;
    }
    ret = I2cTransfer(i2cHandle, msgs, transferMsgCount);
    if (ret != transferMsgCount) {
        AUDIO_DEVICE_LOG_ERR("I2cTransfer err:%d", ret);
        I2cRelease(msgs, transferMsgCount, i2cHandle);
        return HDF_FAILURE;
    }
    if (rwFlag == I2C_FLAG_READ) {
        if (i2cTransferParam->i2cRegDataLen == I2C_MSG_BUF_SIZE_1) {
            regAttr->value = msgs[1].buf[0];
        } else if (i2cTransferParam->i2cRegDataLen == I2C_MSG_BUF_SIZE_2) {
            regAttr->value = (msgs[1].buf[0] << COMM_SHIFT_8BIT) | msgs[1].buf[1]; // result value 16 bit
        } else {
            AUDIO_DEVICE_LOG_ERR("i2cRegDataLen is invalid");
            return HDF_FAILURE;
        }
        AUDIO_DEVICE_LOG_DEBUG("[read]: regAttr->regValue=0x%04x", regAttr->value);
    }

    I2cRelease(msgs, transferMsgCount, i2cHandle);
    return HDF_SUCCESS;
}

bool AudioDmaTransferStatusIsNormal(
    uint64_t *readBufOffSet, uint64_t *writeBufOffSet, uint32_t *trafCompCount, enum AudioStreamType streamType)
{
    bool isStalled;
    const char *errorMsg = NULL;

    if (readBufOffSet == NULL || writeBufOffSet == NULL || trafCompCount == NULL) {
        AUDIO_DEVICE_LOG_ERR("Invalid input parameters: null pointer");
        return false;
    }

    isStalled = (*readBufOffSet == *writeBufOffSet);
    if (!isStalled) {
        *trafCompCount = 0;
        if (streamType == AUDIO_RENDER_STREAM) {
            *readBufOffSet = *writeBufOffSet;
        } else {
            *writeBufOffSet = *readBufOffSet;
        }
        return true;
    }

    if (++(*trafCompCount) > DMA_TRANSFER_MAX_COUNT) {
        errorMsg = (streamType == AUDIO_RENDER_STREAM) ? "Audio render DMA stalled: data transfer too slow!" :
                                                         "Audio capture DMA stalled: data retrieval too slow!";
        AUDIO_DEVICE_LOG_ERR("%s", errorMsg);
        return false;
    }
    return true;
}
