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

#include "hdf_battery_manager.h"
#include "battery_device_manager.h"
#include "battery_platform.h"
#include "hdf_battery_service.h"
#include "hdf_log.h"
#include "battery_manager_context.h"

#define HDF_LOG_TAG battery_manager

static struct BatteryManagerContext g_manager = {
    .management.status.requested = {.state = BATTERY_CHARGE_WAIT_READY, .reason = BATTERY_REASON_DATA},
    .snapshot = {
        .published.devices = {
            [BATTERY_GAUGE] = {.state = BATTERY_DEVICE_EMPTY},
            [BATTERY_CHARGER] = {.state = BATTERY_DEVICE_EMPTY},
        },
        .error = HDF_ERR_NOT_SUPPORT,
    },
};

struct BatteryDeviceManager *BatteryGetDeviceManager(void)
{
    return &g_manager.devices;
}

struct BatteryManagementContext *BatteryGetManagementContext(void)
{
    return &g_manager.management;
}

struct BatterySchedulerContext *BatteryGetSchedulerContext(void)
{
    return &g_manager.scheduler;
}

static void BatteryResetSample(struct BatterySample *sample)
{
    memset(sample, 0, sizeof(*sample));
    sample->error = HDF_ERR_NOT_SUPPORT;
}

static void BatteryResetRole(enum BatteryRole role)
{
    g_manager.scheduler.events.pending[role] = 0;
    if (role == BATTERY_CHARGER) {
        g_manager.scheduler.events.recheckMs = 0;
    }
    BatteryResetSample(&g_manager.snapshot.samples[role]);
    g_manager.scheduler.devices[role] = (struct BatteryDeviceSchedule){0};
    if (role == BATTERY_GAUGE) {
        g_manager.scheduler.adaptive = (struct BatteryAdaptiveState){0};
    }
}

static bool BatteryHasSample(enum BatteryRole role, const struct BatteryDeviceSample *data)
{
    return data->snapshot.validMask != 0 || (role == BATTERY_CHARGER &&
        (data->input.onlineKnown || BatteryFeedbackFields(&data->feedback) != 0));
}

static void BatteryMerge(enum BatteryRole role, const struct BatterySnapshot *src,
    struct BatterySnapshot *dst)
{
    if (role == BATTERY_GAUGE) {
        dst->capacityPercent = src->capacityPercent;
        dst->voltageUv = src->voltageUv;
        dst->currentUa = src->currentUa;
        dst->present = src->present;
        dst->currentAverageUa = src->currentAverageUa;
        dst->fullCapacityUah = src->fullCapacityUah;
        dst->remainingCapacityUah = src->remainingCapacityUah;
        if (src->validMask & BATTERY_TECHNOLOGY) {
            memcpy(dst->technology, src->technology, sizeof(dst->technology));
        }
    } else {
        dst->status = src->status;
        dst->plugged = src->plugged;
        dst->pluggedMaxCurrentUa = src->pluggedMaxCurrentUa;
        dst->pluggedMaxVoltageUv = src->pluggedMaxVoltageUv;
    }
    /* Gauge is merged first. Prefer the charger's battery NTC when present. */
    if (src->validMask & BATTERY_TEMPERATURE) {
        dst->temperatureDeciC = src->temperatureDeciC;
    }
    /* Preserve a known fault over GOOD or UNKNOWN from the second source. */
    if ((src->validMask & BATTERY_HEALTH) &&
        (!(dst->validMask & BATTERY_HEALTH) || dst->health == HDF_BATTERY_HEALTH_UNKNOWN ||
        (src->health != HDF_BATTERY_HEALTH_GOOD && src->health != HDF_BATTERY_HEALTH_UNKNOWN))) {
        dst->health = src->health;
    }
    dst->validMask |= src->validMask;
}

static bool BatterySameData(const struct BatterySnapshot *a, const struct BatterySnapshot *b)
{
    return memcmp(a->devices, b->devices, sizeof(a->devices)) == 0 &&
        a->validMask == b->validMask && a->capacityPercent == b->capacityPercent &&
        a->voltageUv == b->voltageUv && a->currentUa == b->currentUa &&
        a->temperatureDeciC == b->temperatureDeciC && a->present == b->present &&
        a->health == b->health && a->status == b->status && a->plugged == b->plugged &&
        a->currentAverageUa == b->currentAverageUa && a->fullCapacityUah == b->fullCapacityUah &&
        a->remainingCapacityUah == b->remainingCapacityUah &&
        a->pluggedMaxCurrentUa == b->pluggedMaxCurrentUa && a->pluggedMaxVoltageUv == b->pluggedMaxVoltageUv &&
        strcmp(a->technology, b->technology) == 0;
}

/* Caller holds SAMPLE. Cache publication alone takes SNAPSHOT, so readers never
 * wait for chip I/O. Device removal and sampling share SAMPLE to prevent late
 * publication from a removed or replaced device. */
static int32_t BatteryBuildSnapshot(const struct BatterySnapshotContext *cache, struct BatterySnapshot *result)
{
    int32_t error = HDF_SUCCESS;
    int role;
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        const struct BatterySample *sample = &cache->samples[role];
        if (error == HDF_SUCCESS && sample->temperatureError != HDF_SUCCESS) {
            error = sample->temperatureError;
        }
        if (!BatteryDeviceManagerContains(role) || sample->error == HDF_ERR_NOT_SUPPORT) {
            continue;
        }
        if (sample->error != HDF_SUCCESS) {
            if (error == HDF_SUCCESS) {
                error = sample->error;
            }
            continue;
        }
        if (sample->data.snapshot.validMask == 0) {
            continue;
        }
        if (result->validMask == 0 || sample->data.snapshot.sampledAtMs < result->sampledAtMs) {
            result->sampledAtMs = sample->data.snapshot.sampledAtMs;
        }
        BatteryMerge(role, &sample->data.snapshot, result);
    }
    if (error != HDF_SUCCESS) {
        return error;
    }
    return result->validMask != 0 ? HDF_SUCCESS : HDF_ERR_NOT_SUPPORT;
}

static bool BatteryCommitSnapshot(struct BatterySnapshotContext *cache, struct BatterySnapshot *result,
    int32_t error, bool managementChanged)
{
    bool changed;
    BatteryDeviceManagerDescribe(result);
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    result->sequence = cache->published.sequence;
    if (error != cache->error) {
        cache->notificationPending = true;
    }
    changed = managementChanged || error != cache->error || !BatterySameData(result, &cache->published);
    if (changed) {
        ++result->sequence;
    }
    cache->published = *result;
    cache->error = error;
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
    return changed;
}

/* SERVICE must never nest inside SAMPLE. Only advance the comparison base
 * when delivery succeeded for the same published generation. */
static void BatteryDeliverNotification(uint64_t sequence)
{
    struct BatterySnapshotContext *cache = &g_manager.snapshot;
    bool sent = BatteryPublishChanged();
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (sequence == cache->published.sequence) {
        cache->notificationPending = !sent;
        if (sent) {
            cache->notified = cache->published;
            cache->notifiedAtMs = BatteryPlatformNowMs();
            cache->hasNotified = true;
        }
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
}

static bool BatteryRebuild(bool sampled)
{
    struct BatterySnapshotContext *cache = &g_manager.snapshot;
    struct BatterySnapshot result = {0};
    int32_t error = BatteryBuildSnapshot(cache, &result);
    bool managementChanged = false;
    struct BatterySample *gauge = &cache->samples[BATTERY_GAUGE];
    const struct BatterySample *charger = &cache->samples[BATTERY_CHARGER];
    struct BatterySnapshot *freshGauge = sampled && gauge->data.snapshot.validMask ? &gauge->data.snapshot : NULL;
    const struct BatteryDeviceSample *freshCharger =
        sampled && BatteryHasSample(BATTERY_CHARGER, &charger->data) ? &charger->data : NULL;
    if (!g_manager.suspended) {
        const struct BatteryManagementStatus *status = &g_manager.management.status;
        enum BatteryChargeState previousState = status->requested.state;
        enum BatteryChargeReason previousReason = status->requested.reason;
        bool wasKnown = status->appliedKnown;
        managementChanged = BatteryManagementProcess(&result, freshGauge, freshCharger, error, BatteryPlatformNowMs());
        if (previousState != status->requested.state || previousReason != status->requested.reason ||
            wasKnown != status->appliedKnown) {
            cache->notificationPending = true;
        }
    }
    /* A role error blocks charge control but only invalidates its own snapshot fields. */
    if (result.validMask != 0) {
        error = HDF_SUCCESS;
    } else if (error == HDF_SUCCESS) {
        error = HDF_ERR_NOT_SUPPORT;
    }
    return BatteryCommitSnapshot(cache, &result, error, managementChanged);
}

/* Under SAMPLE, publish lifecycle changes without running policy or chip I/O. */
static void BatteryRefreshDevices(void)
{
    struct BatterySnapshot *published = &g_manager.snapshot.published;
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    BatteryDeviceManagerDescribe(published);
    ++published->sequence;
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
}

int32_t BatteryRegister(enum BatteryRole role, const struct DeviceResourceNode *property,
    const struct BatteryOps *ops, void *context)
{
    bool schedule = false;
    int32_t ret;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    ret = BatteryDeviceManagerAdd(role, property, ops, context);
    if (ret == HDF_SUCCESS) {
        BatteryResetRole(role);
        BatteryRefreshDevices();
        schedule = !g_manager.suspended && BatteryDeviceManagerNeedsWork(role);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (schedule) {
        BatteryChanged();
    }
    return ret;
}

int32_t BatteryDeviceReady(enum BatteryRole role, void *context)
{
    bool changed = false;
    int32_t ret;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    ret = BatteryDeviceManagerActivate(role, context, &changed);
    if (changed) {
        BatteryQueueEvent(&g_manager, role, BATTERY_EVENT_DEVICE_READY);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    return ret;
}

void BatteryUnregister(enum BatteryRole role, void *context)
{
    bool changed = false;
    uint64_t sequence = 0;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (role == BATTERY_CHARGER && BatteryDeviceManagerOwnsChargerOps(context)) {
        BatteryExpansionChargerRemoving();
    }
    if (BatteryDeviceManagerRemove(role, context)) {
        BatteryResetRole(role);
        changed = BatteryRebuild(false);
        sequence = g_manager.snapshot.published.sequence;
        if (BatteryDeviceManagerNeedsWork(BATTERY_GAUGE) || BatteryDeviceManagerNeedsWork(BATTERY_CHARGER)) {
            BatteryQueueEvent(&g_manager, BATTERY_ROLE_COUNT, BATTERY_EVENT_DEVICE_REMOVED);
        }
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (changed) {
        BatteryDeliverNotification(sequence);
    }
}

int32_t BatteryRegisterChargerOps(const struct BatteryChargerOps *ops, void *context)
{
    bool schedule = false;
    int32_t ret;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    ret = BatteryDeviceManagerSetChargerOps(ops, context);
    if (ret == HDF_SUCCESS) {
        BatteryExpansionChargerAttached();
        BatteryRefreshDevices();
        schedule = !g_manager.suspended && BatteryDeviceManagerNeedsWork(BATTERY_CHARGER);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (schedule) {
        BatteryChanged();
    }
    return ret;
}

void BatteryManagerSuspend(void)
{
    int role;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (!g_manager.suspended) {
        BatteryManagementPrepareSuspend();
        g_manager.suspended = true;
        for (role = BATTERY_ROLE_COUNT - 1; role >= 0; --role) {
            int32_t ret = BatteryDeviceManagerSetSuspended(role, true);
            if (ret != HDF_SUCCESS) {
                HDF_LOGE("Suspend role %{public}d failed ret=%{public}d", role, ret);
            }
        }
        BatteryRefreshDevices();
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
}

void BatteryManagerResume(void)
{
    struct BatterySnapshot empty = {0};
    int role;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (!g_manager.suspended) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return;
    }
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        int32_t ret = BatteryDeviceManagerSetSuspended(role, false);
        if (ret != HDF_SUCCESS) {
            HDF_LOGE("Resume role %{public}d failed ret=%{public}d", role, ret);
        }
        BatteryResetSample(&g_manager.snapshot.samples[role]);
    }
    g_manager.suspended = false;
    BatterySchedulerReset(&g_manager.scheduler);
    /* A short suspend can change the cell or USB source even within the cache TTL. */
    (void)BatteryCommitSnapshot(&g_manager.snapshot, &empty, HDF_ERR_NOT_SUPPORT, false);
    BatteryQueueEvent(&g_manager, BATTERY_ROLE_COUNT, BATTERY_EVENT_RESUME);
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
}

static bool BatteryReadRole(enum BatteryRole role, uint64_t sampledAtMs)
{
    struct BatterySample *sample = &g_manager.snapshot.samples[role];
    struct BatterySnapshot *part = &sample->data.snapshot;
    const struct BatteryDeviceSlot *slot = &g_manager.devices.slots[role];
    memset(&sample->data, 0, sizeof(sample->data));
    sample->data.sampledAtMs = sampledAtMs;
    sample->error = BatteryDeviceManagerRead(role, &sample->data, &sample->temperatureError);
    if (sample->error == HDF_SUCCESS && (!BatterySnapshotValid(part) ||
        (part->validMask & ~(role == BATTERY_GAUGE ? BATTERY_GAUGE_FIELDS : BATTERY_CHARGER_FIELDS)))) {
        sample->error = HDF_ERR_INVALID_PARAM;
    }
    if (sample->error == HDF_SUCCESS && !BatteryHasSample(role, &sample->data)) {
        sample->error = HDF_ERR_NOT_SUPPORT;
    }
    BatteryDeviceManagerSampled(role, sample->error);
    BatterySchedulerRecord(&g_manager, role, sample->error, !slot->activated && slot->preparePending,
        BatteryPlatformNowMs());
    if (sample->error != HDF_SUCCESS) {
        memset(&sample->data, 0, sizeof(sample->data));
        return false;
    }
    part->sampledAtMs = sampledAtMs;
    return true;
}

/* Probe due retries first. A failed probe must not resample a healthy peer
 * or treat its previous sample as fresh. Recovery starts a coherent cycle. */
static bool BatteryRunCycle(uint64_t now)
{
    struct BatterySchedulerContext *scheduler = &g_manager.scheduler;
    const struct BatteryManagementContext *management = &g_manager.management;
    uint32_t retried = 0;
    bool recovered = false;
    int role;
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        uint64_t retryAt = scheduler->devices[role].retryAtMs;
        if (retryAt && now >= retryAt && BatteryDeviceManagerNeedsWork(role)) {
            retried |= 1U << role;
            if (BatteryReadRole(role, now)) {
                recovered = true;
            }
        }
    }
    if (retried && !recovered && scheduler->normalAtMs > now && !management->requestPending &&
        !management->stopPending && !management->actuatorFailed) {
        return false;
    }
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        if (!(retried & (1U << role)) && !scheduler->devices[role].retryAtMs &&
            BatteryDeviceManagerNeedsWork(role)) {
            BatteryReadRole(role, now);
        }
    }
    return true;
}

uint32_t BatteryManagerSampleAndPlan(void)
{
    uint32_t delayMs;
    uint32_t events;
    uint64_t sequence, now;
    bool normalCycle;
    bool notify;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (g_manager.suspended) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return 0;
    }
    /* Age the whole cycle from its first read. Policy time is taken after I/O. */
    now = BatteryPlatformNowMs();
    events = BatteryConsumeEvents(&g_manager, now);
    normalCycle = BatteryRunCycle(now);
    if (normalCycle) {
        BatteryRebuild(true);
    } else {
        struct BatterySnapshot previous = g_manager.snapshot.published;
        BatteryCommitSnapshot(&g_manager.snapshot, &previous, g_manager.snapshot.error, false);
    }
    now = BatteryPlatformNowMs();
    sequence = g_manager.snapshot.published.sequence;
    notify = BatteryNotificationDue(&g_manager, (events & (BATTERY_EVENT_FAULT |
        BATTERY_EVENT_TEMPERATURE_ALARM | BATTERY_EVENT_LIMIT_CHANGED | BATTERY_EVENT_RESUME)) != 0, now);
    delayMs = BatterySchedulerNextDelayMs(&g_manager, now, normalCycle);
    if (!notify && delayMs && g_manager.snapshot.hasNotified && sequence != g_manager.snapshot.notified.sequence) {
        uint32_t maxMs = BatterySchedulerConfig(&g_manager)->events.maxNotifyIntervalMs;
        uint64_t deadline = g_manager.snapshot.notifiedAtMs + (maxMs ? maxMs : g_batteryDefaultEvents.maxNotifyIntervalMs);
        if (now < deadline && deadline < g_manager.scheduler.nextWorkAtMs) {
            g_manager.scheduler.nextWorkAtMs = deadline;
            delayMs = (uint32_t)(deadline - now);
        }
    }
    g_manager.scheduler.events.cycleEvents = 0;
    g_manager.scheduler.events.cycleSources = 0;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (notify) {
        BatteryDeliverNotification(sequence);
    }
    return delayMs;
}

bool BatteryManagerSample(void)
{
    return BatteryManagerSampleAndPlan() != 0;
}

/* Caller holds BATTERY_LOCK_SNAPSHOT. */
static int32_t BatterySnapshotStatusLocked(void)
{
    const struct BatterySnapshotContext *cache = &g_manager.snapshot;
    if (cache->error == HDF_SUCCESS &&
        BatteryPlatformNowMs() - cache->published.sampledAtMs > BATTERY_MAX_SAMPLE_AGE_MS) {
        return HDF_ERR_TIMEOUT;
    }
    return cache->error;
}

/* V6 carries slot status even when no measurements can be returned. */
int32_t BatteryGetDeviceSnapshot(struct BatterySnapshot *snapshot)
{
    int role;
    if (snapshot == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    *snapshot = g_manager.snapshot.published;
    if (snapshot->devices[BATTERY_GAUGE].state == BATTERY_DEVICE_SUSPENDED ||
        snapshot->devices[BATTERY_CHARGER].state == BATTERY_DEVICE_SUSPENDED) {
        snapshot->validMask = 0;
    }
    if (BatterySnapshotStatusLocked() != HDF_SUCCESS) {
        snapshot->validMask = 0;
        for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
            if (snapshot->devices[role].state == BATTERY_DEVICE_READY) {
                snapshot->devices[role].state = BATTERY_DEVICE_STALE;
            }
        }
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
    return HDF_SUCCESS;
}

int32_t BatteryGetDeviceInfo(enum BatteryRole role, struct BatteryDeviceInfo *info)
{
    struct BatterySnapshot snapshot;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || info == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryGetDeviceSnapshot(&snapshot);
    *info = snapshot.devices[role];
    return HDF_SUCCESS;
}

int32_t BatteryGetDeviceById(uint32_t deviceId, enum BatteryRole *role, struct BatteryDeviceInfo *info)
{
    struct BatterySnapshot snapshot;
    int i;
    if (deviceId == 0 || role == NULL || info == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryGetDeviceSnapshot(&snapshot);
    for (i = 0; i < BATTERY_ROLE_COUNT; ++i) {
        if (snapshot.devices[i].deviceId == deviceId) {
            *role = i;
            *info = snapshot.devices[i];
            return HDF_SUCCESS;
        }
    }
    return HDF_ERR_INVALID_OBJECT;
}

uint32_t BatteryGetDeviceCount(bool readyOnly)
{
    struct BatterySnapshot snapshot;
    uint32_t count = 0;
    int role;
    BatteryGetDeviceSnapshot(&snapshot);
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        if (readyOnly ? snapshot.devices[role].state == BATTERY_DEVICE_READY : snapshot.devices[role].deviceId != 0) {
            ++count;
        }
    }
    return count;
}

int32_t BatteryGetSnapshot(struct BatterySnapshot *snapshot)
{
    int32_t ret;
    if (snapshot == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    ret = BatterySnapshotStatusLocked();
    if (ret == HDF_SUCCESS) {
        *snapshot = g_manager.snapshot.published;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
    return ret;
}

/* Caller holds BATTERY_LOCK_SNAPSHOT. Metadata requires no field bits. */
static int32_t BatterySnapshotFieldStatusLocked(uint32_t requiredFields)
{
    int32_t ret = BatterySnapshotStatusLocked();
    if (ret == HDF_SUCCESS && (g_manager.snapshot.published.validMask & requiredFields) != requiredFields) {
        return HDF_ERR_NOT_SUPPORT;
    }
    return ret;
}

static int32_t BatteryGetSnapshotValue(uint32_t requiredFields, const void *fieldValue, void *value, size_t size)
{
    int32_t ret;

    if (value == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    ret = BatterySnapshotFieldStatusLocked(requiredFields);
    if (ret == HDF_SUCCESS) {
        memcpy(value, fieldValue, size);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
    return ret;
}

int32_t BatteryGetCapacityPercent(int32_t *capacityPercent)
{
    return BatteryGetSnapshotValue(BATTERY_CAPACITY, &g_manager.snapshot.published.capacityPercent,
        capacityPercent, sizeof(*capacityPercent));
}

int32_t BatteryGetVoltageUv(int32_t *voltageUv)
{
    return BatteryGetSnapshotValue(BATTERY_VOLTAGE, &g_manager.snapshot.published.voltageUv,
        voltageUv, sizeof(*voltageUv));
}

int32_t BatteryGetCurrentUa(int32_t *currentUa)
{
    return BatteryGetSnapshotValue(BATTERY_CURRENT, &g_manager.snapshot.published.currentUa,
        currentUa, sizeof(*currentUa));
}

int32_t BatteryGetTemperatureDeciC(int32_t *temperatureDeciC)
{
    return BatteryGetSnapshotValue(BATTERY_TEMPERATURE, &g_manager.snapshot.published.temperatureDeciC,
        temperatureDeciC, sizeof(*temperatureDeciC));
}

int32_t BatteryGetPresent(int32_t *present)
{
    return BatteryGetSnapshotValue(BATTERY_PRESENT, &g_manager.snapshot.published.present,
        present, sizeof(*present));
}

int32_t BatteryGetHealth(int32_t *health)
{
    return BatteryGetSnapshotValue(BATTERY_HEALTH, &g_manager.snapshot.published.health, health, sizeof(*health));
}

int32_t BatteryGetStatus(int32_t *status)
{
    return BatteryGetSnapshotValue(BATTERY_STATUS, &g_manager.snapshot.published.status, status, sizeof(*status));
}

int32_t BatteryGetPlugged(int32_t *plugged)
{
    return BatteryGetSnapshotValue(BATTERY_PLUG, &g_manager.snapshot.published.plugged, plugged, sizeof(*plugged));
}

int32_t BatteryGetSequence(uint64_t *sequence)
{
    return BatteryGetSnapshotValue(0, &g_manager.snapshot.published.sequence, sequence, sizeof(*sequence));
}

int32_t BatteryGetSampledAtMs(uint64_t *sampledAtMs)
{
    return BatteryGetSnapshotValue(0, &g_manager.snapshot.published.sampledAtMs, sampledAtMs, sizeof(*sampledAtMs));
}

int32_t BatteryGetCurrentAverageUa(int32_t *currentAverageUa)
{
    return BatteryGetSnapshotValue(BATTERY_CURRENT_AVERAGE, &g_manager.snapshot.published.currentAverageUa,
        currentAverageUa, sizeof(*currentAverageUa));
}

int32_t BatteryGetFullCapacityUah(int32_t *fullCapacityUah)
{
    return BatteryGetSnapshotValue(BATTERY_FULL_CAPACITY, &g_manager.snapshot.published.fullCapacityUah,
        fullCapacityUah, sizeof(*fullCapacityUah));
}

int32_t BatteryGetTechnology(char *technology, size_t bufferSize)
{
    const char *value = g_manager.snapshot.published.technology;
    int32_t ret;
    size_t size;

    if (technology == NULL || bufferSize == 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SNAPSHOT);
    ret = BatterySnapshotFieldStatusLocked(BATTERY_TECHNOLOGY);
    if (ret == HDF_SUCCESS) {
        size = strlen(value) + 1;
        if (size <= bufferSize) {
            memcpy(technology, value, size);
        } else {
            ret = HDF_ERR_OUT_OF_RANGE;
        }
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SNAPSHOT);
    return ret;
}

int32_t BatteryGetRemainingCapacityUah(int32_t *remainingCapacityUah)
{
    return BatteryGetSnapshotValue(BATTERY_REMAINING_CAPACITY, &g_manager.snapshot.published.remainingCapacityUah,
        remainingCapacityUah, sizeof(*remainingCapacityUah));
}

int32_t BatteryGetPluggedMaxCurrentUa(int32_t *pluggedMaxCurrentUa)
{
    return BatteryGetSnapshotValue(BATTERY_INPUT_LIMITS, &g_manager.snapshot.published.pluggedMaxCurrentUa,
        pluggedMaxCurrentUa, sizeof(*pluggedMaxCurrentUa));
}

int32_t BatteryGetPluggedMaxVoltageUv(int32_t *pluggedMaxVoltageUv)
{
    return BatteryGetSnapshotValue(BATTERY_INPUT_LIMITS, &g_manager.snapshot.published.pluggedMaxVoltageUv,
        pluggedMaxVoltageUv, sizeof(*pluggedMaxVoltageUv));
}

void BatterySystemChanged(uint32_t events)
{
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    BatteryQueueEvent(&g_manager, BATTERY_ROLE_COUNT, events);
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
}

void BatteryChanged(void)
{
    BatterySystemChanged(BATTERY_EVENT_REFRESH);
}

static int32_t BatteryReportSource(enum BatteryRole role, void *context, uint32_t events)
{
    struct BatteryDeviceSlot *slot;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || context == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    slot = &g_manager.devices.slots[role];
    if (slot->context != context) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_INVALID_OBJECT;
    }
    if (slot->preparePending || (events & (BATTERY_EVENT_INPUT_ATTACHED | BATTERY_EVENT_INPUT_DETACHED |
        BATTERY_EVENT_INPUT_CHANGED | BATTERY_EVENT_PRESENT_CHANGED | BATTERY_EVENT_FAULT |
        BATTERY_EVENT_TEMPERATURE_ALARM))) {
        g_manager.scheduler.devices[role].retryAtMs = 0;
    }
    BatteryQueueEvent(&g_manager, role, events);
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    return HDF_SUCCESS;
}

int32_t BatteryReportEvent(enum BatteryRole role, void *context, uint32_t events)
{
    if (events == 0 || events >= BATTERY_EVENT_DEVICE_READY) {
        return HDF_ERR_INVALID_PARAM;
    }
    return BatteryReportSource(role, context, events);
}

int32_t BatterySourceChanged(enum BatteryRole role, void *context)
{
    return BatteryReportSource(role, context, BATTERY_EVENT_SOURCE_CHANGED);
}
