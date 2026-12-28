/*
 * Copyright (C) 2026 HiHope Open Source Organization .
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "hdf_battery_service.h"
#include "battery_config_parser.h"
#include "battery_platform.h"
#include "hdf_log.h"
#include "osal_mem.h"
#include "hdf_battery_management_protocol.h"

#define HDF_LOG_TAG battery_service
#define BATTERY_PREFIX_LOG_MS 10000U

static struct HdfDeviceObject *g_serviceDevice;
static struct {
    BatteryObserver callback;
    void *context;
    uint32_t draining;
} g_observer;

struct BatteryDriverService {
    struct IDeviceIoService service;
    bool pmRegistered;
    bool samplingConfigured;
};

static bool BatteryLogPrefixErrorAllowed(void)
{
    static uint64_t nextLogMs;
    uint64_t now = BatteryPlatformNowMs();
    bool allowed;
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    allowed = now >= nextLogMs;
    if (allowed) {
        nextLogMs = now + BATTERY_PREFIX_LOG_MS;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
    return allowed;
}

static int32_t BatteryServiceGetSnapshot(struct HdfSBuf *data, struct HdfSBuf *reply)
{
    struct BatterySnapshot snapshot = {0};
    uint32_t version = 0;
    uint32_t expected;
    size_t index;
    size_t requestSize = HdfSbufGetDataSize(data);
    int32_t ret;
    /* A shorter complete prefix selects a legacy reply. Leave any future
     * suffix unread once all versions known to this server have matched. */
    for (index = 0; (expected = BatterySnapshotVersionAt(index)) != 0; ++index) {
        if (index > 0 && requestSize == index * sizeof(version)) {
            break;
        }
        if (!HdfSbufReadUint32(data, &version)) {
            if (BatteryLogPrefixErrorAllowed()) {
                HDF_LOGW("Truncated snapshot prefix at version %{public}u", expected);
            }
            return HDF_ERR_INVALID_PARAM;
        }
        if (version != expected) {
            if (BatteryLogPrefixErrorAllowed()) {
                HDF_LOGW("Invalid snapshot prefix: expected %{public}u, got %{public}u", expected, version);
            }
            return HDF_ERR_INVALID_PARAM;
        }
    }
    ret = version == HDF_BATTERY_DEVICE_SNAPSHOT_VERSION ?
        BatteryGetDeviceSnapshot(&snapshot) : BatteryGetSnapshot(&snapshot);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    return BatteryWriteSnapshot(reply, &snapshot, version) ? HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t BatteryServiceGetManagement(struct HdfSBuf *reply)
{
    struct BatteryManagementStatus status;
    int32_t ret = BatteryManagementGetStatus(&status);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    return BatteryWriteManagementStatus(reply, &status) ? HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t BatteryServiceUpdateHdiLimits(struct HdfSBuf *data)
{
    struct BatteryHdiLimits update;
    int i;
    if (HdfSbufGetDataSize(data) != (1 + 3 * HDF_BATTERY_LIMIT_CHANNELS) * sizeof(uint32_t)) {
        return HDF_ERR_INVALID_PARAM;
    }
    for (i = 0; i < HDF_BATTERY_LIMIT_CHANNELS; ++i) {
        struct BatteryChannelLimit *entry = &update.channel[i];
        if (!HdfSbufReadUint32(data, &entry->fields) || !HdfSbufReadUint32(data, &entry->chargeCurrentUa) ||
            !HdfSbufReadUint32(data, &entry->voltageUv)) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    return BatteryManagementUpdateHdiLimits(&update);
}

static int32_t BatteryServiceSetChargeLimits(struct HdfSBuf *data)
{
    struct BatteryLimitRequest request = {0};
    uint32_t disable;

    if (HdfSbufGetDataSize(data) != 5 * sizeof(uint32_t) ||
        !HdfSbufReadUint32(data, &disable) || disable > 1 ||
        !HdfSbufReadUint32(data, &request.chargeCurrentUa) ||
        !HdfSbufReadUint32(data, &request.inputCurrentUa) ||
        !HdfSbufReadUint32(data, &request.voltageUv)) {
        return HDF_ERR_INVALID_PARAM;
    }
    request.disable = disable != 0;
    return BatteryManagementSetLimit(&request);
}

static int32_t BatteryServiceGetInt32(struct HdfSBuf *reply, int32_t (*getter)(int32_t *))
{
    int32_t value;
    int32_t ret = getter(&value);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    return (HdfSbufWriteUint32(reply, HDF_BATTERY_VERSION) && HdfSbufWriteInt32(reply, value)) ?
        HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t BatteryServiceGetUint64(struct HdfSBuf *reply, int32_t (*getter)(uint64_t *))
{
    uint64_t value;
    int32_t ret = getter(&value);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    return (HdfSbufWriteUint32(reply, HDF_BATTERY_VERSION) && HdfSbufWriteUint64(reply, value)) ?
        HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t BatteryServiceGetTechnology(struct HdfSBuf *reply)
{
    char technology[BATTERY_TECHNOLOGY_SIZE];
    int32_t ret = BatteryGetTechnology(technology, sizeof(technology));
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    return (HdfSbufWriteUint32(reply, HDF_BATTERY_VERSION) && HdfSbufWriteString(reply, technology)) ?
        HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t BatteryDispatch(struct HdfDeviceIoClient *client, int cmd,
    struct HdfSBuf *data, struct HdfSBuf *reply)
{
    uint32_t version;
    (void)client;

    if (cmd < HDF_BATTERY_GET_SNAPSHOT || cmd > HDF_BATTERY_UPDATE_HDI_LIMITS) {
        return HDF_ERR_NOT_SUPPORT;
    }
    if (data == NULL ||
        (reply == NULL && cmd != HDF_BATTERY_SET_CHARGE_LIMITS && cmd != HDF_BATTERY_UPDATE_HDI_LIMITS)) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (cmd == HDF_BATTERY_GET_SNAPSHOT) {
        return BatteryServiceGetSnapshot(data, reply);
    }
    if (!HdfSbufReadUint32(data, &version) || version != HDF_BATTERY_VERSION) {
        return HDF_ERR_INVALID_PARAM;
    }

    switch (cmd) {
        case HDF_BATTERY_GET_MANAGEMENT:
            return BatteryServiceGetManagement(reply);
        case HDF_BATTERY_SET_CHARGE_LIMITS:
            return BatteryServiceSetChargeLimits(data);
        case HDF_BATTERY_UPDATE_HDI_LIMITS:
            return BatteryServiceUpdateHdiLimits(data);
        case HDF_BATTERY_GET_CAPACITY_PERCENT:
            return BatteryServiceGetInt32(reply, BatteryGetCapacityPercent);
        case HDF_BATTERY_GET_VOLTAGE_UV:
            return BatteryServiceGetInt32(reply, BatteryGetVoltageUv);
        case HDF_BATTERY_GET_CURRENT_UA:
            return BatteryServiceGetInt32(reply, BatteryGetCurrentUa);
        case HDF_BATTERY_GET_TEMPERATURE_DECI_C:
            return BatteryServiceGetInt32(reply, BatteryGetTemperatureDeciC);
        case HDF_BATTERY_GET_PRESENT:
            return BatteryServiceGetInt32(reply, BatteryGetPresent);
        case HDF_BATTERY_GET_HEALTH:
            return BatteryServiceGetInt32(reply, BatteryGetHealth);
        case HDF_BATTERY_GET_STATUS:
            return BatteryServiceGetInt32(reply, BatteryGetStatus);
        case HDF_BATTERY_GET_PLUGGED:
            return BatteryServiceGetInt32(reply, BatteryGetPlugged);
        case HDF_BATTERY_GET_SEQUENCE:
            return BatteryServiceGetUint64(reply, BatteryGetSequence);
        case HDF_BATTERY_GET_SAMPLED_AT_MS:
            return BatteryServiceGetUint64(reply, BatteryGetSampledAtMs);
        case HDF_BATTERY_GET_CURRENT_AVERAGE_UA:
            return BatteryServiceGetInt32(reply, BatteryGetCurrentAverageUa);
        case HDF_BATTERY_GET_FULL_CAPACITY_UAH:
            return BatteryServiceGetInt32(reply, BatteryGetFullCapacityUah);
        case HDF_BATTERY_GET_TECHNOLOGY:
            return BatteryServiceGetTechnology(reply);
        case HDF_BATTERY_GET_REMAINING_CAPACITY_UAH:
            return BatteryServiceGetInt32(reply, BatteryGetRemainingCapacityUah);
        case HDF_BATTERY_GET_PLUGGED_MAX_CURRENT_UA:
            return BatteryServiceGetInt32(reply, BatteryGetPluggedMaxCurrentUa);
        case HDF_BATTERY_GET_PLUGGED_MAX_VOLTAGE_UV:
            return BatteryServiceGetInt32(reply, BatteryGetPluggedMaxVoltageUv);
        default:
            return HDF_ERR_NOT_SUPPORT;
    }
}

static int32_t BatteryBind(struct HdfDeviceObject *device)
{
    struct BatteryDriverService *service;
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    service = OsalMemCalloc(sizeof(*service));
    if (service == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    service->service.Dispatch = BatteryDispatch;
    device->service = &service->service;
    return HDF_SUCCESS;
}

static int32_t BatteryInit(struct HdfDeviceObject *device)
{
    struct BatteryDriverService *service;
    struct BatterySamplingConfig sampling;
    int32_t ret;
    if (device == NULL || device->service == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryParseSamplingConfig(device->property, &sampling);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    ret = BatteryAttachService(device);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    service = (struct BatteryDriverService *)device->service;
    if (sampling.policy != NULL) {
        ret = BatterySamplingStart(&sampling, device);
        if (ret != HDF_SUCCESS) {
            BatteryDetachService(device);
            return ret;
        }
        service->samplingConfigured = true;
    }
    ret = BatteryPlatformRegisterPm();
    if (ret == HDF_SUCCESS) {
        service->pmRegistered = true;
    } else {
        if (service->samplingConfigured) {
            (void)BatterySamplingStop(device);
            service->samplingConfigured = false;
        }
        BatteryDetachService(device);
    }
    return ret;
}

static void BatteryRelease(struct HdfDeviceObject *device)
{
    struct BatteryDriverService *service;
    if (device == NULL) {
        return;
    }
    service = (struct BatteryDriverService *)device->service;
    if (service != NULL && service->pmRegistered) {
        BatteryPlatformUnregisterPm();
    }
    if (service != NULL && service->samplingConfigured) {
        (void)BatterySamplingStop(device);
    }
    BatteryDetachService(device);
    OsalMemFree(service);
    device->service = NULL;
}

int32_t BatteryAttachService(struct HdfDeviceObject *device)
{
    int32_t ret = HDF_SUCCESS;
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    if (g_serviceDevice != NULL) {
        ret = HDF_ERR_DEVICE_BUSY;
    } else {
        g_serviceDevice = device;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
    return ret;
}

void BatteryDetachService(struct HdfDeviceObject *device)
{
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    if (g_serviceDevice == device) {
        g_serviceDevice = NULL;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
}

bool BatteryPublishChanged(void)
{
    struct HdfSBuf *event = HdfSbufObtainDefaultSize();
    BatteryObserver observer;
    void *context;
    bool hasService;
    bool delivered = false;
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    observer = g_observer.callback;
    context = g_observer.context;
    if (observer != NULL) {
        BatteryPlatformObserverEnter();
    }
    hasService = g_serviceDevice != NULL;
    /* HDF sends an invalidation event; it does not call chip/read callbacks here. */
    if (event != NULL && hasService && HdfSbufWriteUint32(event, HDF_BATTERY_VERSION)) {
        delivered = HdfDeviceSendEvent(g_serviceDevice, HDF_BATTERY_EVENT_CHANGED, event) == HDF_SUCCESS;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
    if (event != NULL) {
        HdfSbufRecycle(event);
    }
    if (observer != NULL) {
        observer(context);
        BatteryPlatformObserverLeave();
    }
    /* An attached HDF client needs a retry if its event failed, even when
     * the optional observer ran. Without a service the observer suffices. */
    return hasService ? delivered : observer != NULL;
}

int32_t BatterySetObserver(BatteryObserver observer, void *context)
{
    int32_t ret = HDF_SUCCESS;
    if (observer == NULL || context == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    if (g_observer.context != NULL) {
        ret = HDF_ERR_DEVICE_BUSY;
    } else {
        g_observer.callback = observer;
        g_observer.context = context;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
    return ret;
}

void BatteryClearObserver(void *context)
{
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    if (context == NULL || g_observer.context != context) {
        BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
        return;
    }
    /* Reserve the slot until all concurrent clearers have drained this owner.
     * New publishers cannot acquire a reference once callback is NULL. */
    g_observer.callback = NULL;
    ++g_observer.draining;
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
    BatteryPlatformObserverDrain();
    BatteryPlatformLock(BATTERY_LOCK_SERVICE);
    if (--g_observer.draining == 0) {
        g_observer.context = NULL;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SERVICE);
}

static struct HdfDriverEntry g_batteryEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_BATTERY_MANAGER",
    .Bind = BatteryBind,
    .Init = BatteryInit,
    .Release = BatteryRelease,
};
HDF_INIT(g_batteryEntry);
