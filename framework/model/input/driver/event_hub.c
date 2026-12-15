/*
 * Copyright (c) 2020-2021 Huawei Device Co., Ltd.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include "osal_time.h"
#include "hdf_core_log.h"
#include "event_hub.h"

#define SEC_TO_USEC    1000000

/* Only the worker writes pkgBuf on platforms with an event work queue. */
static void SendFramePackage(InputDevice *inputDev, const EventPackage *package)
{
    if (!HdfSbufWriteBuffer(inputDev->pkgBuf, package, sizeof(EventPackage))) {
        HDF_LOGE("%s: sbuf write pkg failed, clear sbuf", __func__);
        HdfSbufFlush(inputDev->pkgBuf);
        inputDev->errFrameFlag = true;
    }
    inputDev->pkgCount++;
    if (inputDev->pkgCount > inputDev->pkgNum) {
        HDF_LOGE("%s: current pkgs num beyond the sbuf limit", __func__);
        inputDev->errFrameFlag = true;
    }
    if (package->type != EV_SYN || package->code != SYN_REPORT) {
        return;
    }
    if (!HdfSbufWriteBuffer(inputDev->pkgBuf, NULL, 0)) {
        HDF_LOGE("%s: sbuf write null pkg failed, clear sbuf", __func__);
        inputDev->errFrameFlag = true;
    }
    if (!inputDev->errFrameFlag) {
        HdfDeviceSendEvent(inputDev->hdfDevObj, 0, inputDev->pkgBuf);
    }
    HdfSbufFlush(inputDev->pkgBuf);
    inputDev->pkgCount = 0;
    inputDev->errFrameFlag = false;
}

#ifndef __LITEOS_M__
static bool PopEventPackage(InputDevice *inputDev, EventPackage *package)
{
    uint32_t flag;
    InputManager *inputManager = GetInputManager();

    OsalSpinLockIrqSave(&inputManager->lock, &flag);
    if (inputDev->eventFifoCount == 0) {
        OsalSpinUnlockIrqRestore(&inputManager->lock, &flag);
        return false;
    }
    *package = inputDev->eventFifo[inputDev->eventFifoRead];
    inputDev->eventFifoRead = (inputDev->eventFifoRead + 1) % inputDev->pkgNum;
    inputDev->eventFifoCount--;
    OsalSpinUnlockIrqRestore(&inputManager->lock, &flag);
    return true;
}

void EventQueueWorkEntry(void *arg)
{
    InputDevice *inputDev = (InputDevice *)arg;
    EventPackage package = {0};

    if (inputDev == NULL) {
        HDF_LOGE("%s: inputDev is NULL", __func__);
        return;
    }
    if (inputDev->hdfDevObj == NULL || inputDev->pkgBuf == NULL || inputDev->eventFifo == NULL) {
        HDF_LOGE("%s: input device event buffer is NULL", __func__);
        return;
    }
    while (PopEventPackage(inputDev, &package)) {
        SendFramePackage(inputDev, &package);
    }
}

/* The manager lock protects both the committed queue and the pending frame. */
static void QueueEventPackage(InputDevice *inputDev, const EventPackage *package)
{
    bool isSync = package->type == EV_SYN && package->code == SYN_REPORT;
    uint16_t writeIndex;

    if (!inputDev->eventFifoActive) {
        return;
    }
    if (inputDev->eventFifoDropFrame) {
        if (isSync) {
            inputDev->eventFifoDropFrame = false;
        }
        return;
    }
    if (inputDev->eventFifoCount + inputDev->eventFrameCount >= inputDev->pkgNum) {
        /* Discard only this uncommitted frame, never a queued SYN_REPORT. */
        inputDev->eventFrameCount = 0;
        inputDev->eventFifoDropFrame = !isSync;
        HDF_LOGE("%s: event fifo full, drop current frame", __func__);
        return;
    }
    writeIndex = (inputDev->eventFifoRead + inputDev->eventFifoCount + inputDev->eventFrameCount) % inputDev->pkgNum;
    inputDev->eventFifo[writeIndex] = *package;
    inputDev->eventFrameCount++;
    if (isSync) {
        inputDev->eventFifoCount += inputDev->eventFrameCount;
        inputDev->eventFrameCount = 0;
        (void)HdfAddWork(&inputDev->eventWorkQueue, &inputDev->eventWork);
    }
}
#endif // __LITEOS_M__

void PushOnePackage(InputDevice *inputDev, uint32_t type, uint32_t code, int32_t value)
{
    OsalTimespec time;
    EventPackage package = {0};
    uint32_t flag;
    InputManager *inputManager = GetInputManager();

    if (inputDev == NULL || inputManager == NULL) {
        HDF_LOGE("%s: param is null", __func__);
        return;
    }
    OsalSpinLockIrqSave(&inputManager->lock, &flag);
    package.type = type;
    package.code = code;
    package.value = value;
    OsalGetTime(&time);
    package.time = time.sec * SEC_TO_USEC + time.usec;
#ifdef __LITEOS_M__
    if (inputDev->hdfDevObj != NULL && inputDev->pkgBuf != NULL) {
        SendFramePackage(inputDev, &package);
    }
#else
    QueueEventPackage(inputDev, &package);
#endif // __LITEOS_M__
    OsalSpinUnlockIrqRestore(&inputManager->lock, &flag);
}
