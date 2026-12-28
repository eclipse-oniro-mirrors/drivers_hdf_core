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

#include "battery_device_manager.h"
#include "battery_manager_context.h"
#include "battery_config_parser.h"
#include "hdf_battery_manager.h"
#include "battery_platform.h"

static struct BatteryDeviceSlot *BatterySlot(enum BatteryRole role)
{
    return &BatteryGetDeviceManager()->slots[role];
}

/* Registration, binding and lifecycle changes are serialized by SAMPLE. */
static bool BatteryMatches(const struct BatteryRelationship *relationship, enum BatteryRole role,
    uint32_t deviceId, uint32_t batteryId)
{
    uint32_t expected = relationship->expectedId[role];
    return relationship->batteryId == 0 || (deviceId != relationship->batteryId &&
        (batteryId == 0 || batteryId == relationship->batteryId) &&
        (expected == 0 || expected == deviceId) &&
        deviceId != relationship->expectedId[role == BATTERY_GAUGE ? BATTERY_CHARGER : BATTERY_GAUGE]);
}

int32_t BatteryDeviceManagerBind(const struct BatteryRelationship *relationship)
{
    struct BatteryDeviceManager *manager = BatteryGetDeviceManager();
    int role;
    if (relationship == NULL || relationship->batteryId == 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (manager->relationship.batteryId != 0) {
        return HDF_ERR_DEVICE_BUSY;
    }
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        const struct BatteryDeviceSlot *slot = &manager->slots[role];
        if (slot->ops != NULL && !BatteryMatches(relationship, role, slot->info.deviceId, slot->batteryId)) {
            return HDF_ERR_INVALID_OBJECT;
        }
    }
    manager->relationship = *relationship;
    return HDF_SUCCESS;
}

void BatteryDeviceManagerUnbind(void)
{
    BatteryGetDeviceManager()->relationship = (struct BatteryRelationship){0};
}

int32_t BatteryGetRelationship(struct BatteryRelationship *relationship)
{
    if (relationship == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    *relationship = BatteryGetDeviceManager()->relationship;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    return relationship->batteryId != 0 ? HDF_SUCCESS : HDF_ERR_NOT_SUPPORT;
}

void BatteryDeviceManagerDescribe(struct BatterySnapshot *snapshot)
{
    const struct BatteryDeviceManager *manager = BatteryGetDeviceManager();
    int role;
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        snapshot->devices[role] = manager->slots[role].info;
        if (manager->slots[role].ops == NULL) {
            snapshot->devices[role].state = BATTERY_DEVICE_EMPTY;
        }
    }
}

void BatteryDeviceManagerSampled(enum BatteryRole role, int32_t error)
{
    struct BatteryDeviceSlot *slot = BatterySlot(role);
    if (slot->preparePending && error == HDF_ERR_DEVICE_BUSY) {
        slot->info.state = slot->activated ? BATTERY_DEVICE_OFFLINE : BATTERY_DEVICE_REGISTERED;
    } else {
        slot->info.state = error == HDF_SUCCESS ? BATTERY_DEVICE_READY :
            (error == HDF_ERR_NOT_SUPPORT ? BATTERY_DEVICE_OFFLINE : BATTERY_DEVICE_ERROR);
    }
}

static enum BatteryPlatformLock BatteryDeviceLock(enum BatteryRole role)
{
    return role == BATTERY_GAUGE ? BATTERY_LOCK_GAUGE : BATTERY_LOCK_CHARGER;
}

int32_t BatteryDeviceManagerAdd(enum BatteryRole role, const struct DeviceResourceNode *property,
    const struct BatteryOps *ops, void *context)
{
    uint32_t id, batteryId;
    struct BatteryDeviceManager *manager = BatteryGetDeviceManager();
    struct BatteryDeviceSlot *slot;
    const struct BatteryDeviceSlot *other;
    int32_t ret = HDF_SUCCESS;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || ops == NULL || ops->read == NULL || context == NULL ||
        BatteryParseIdentity(property, role, &id, &batteryId) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    slot = &manager->slots[role];
    other = &manager->slots[role == BATTERY_GAUGE ? BATTERY_CHARGER : BATTERY_GAUGE];
    if (!BatteryMatches(&manager->relationship, role, id, batteryId) || other->info.deviceId == id ||
        other->batteryId == id || (batteryId && (other->info.deviceId == batteryId ||
        (other->batteryId && other->batteryId != batteryId)))) {
        return HDF_ERR_INVALID_OBJECT;
    }
    BatteryPlatformLock(BatteryDeviceLock(role));
    if (slot->ops != NULL) {
        ret = HDF_ERR_DEVICE_BUSY;
    } else {
        slot->ops = ops;
        slot->context = context;
        slot->preparePending = ops->prepare != NULL;
        slot->batteryId = batteryId;
        slot->info.deviceId = id;
        slot->info.state = BATTERY_DEVICE_REGISTERED;
        slot->info.capabilities = BATTERY_CAP_SAMPLE |
            (ops->calibrateFull != NULL ? BATTERY_CAP_CALIBRATE_FULL : 0) |
            (ops->readTemperature != NULL ? BATTERY_CAP_TEMPERATURE : 0);
    }
    BatteryPlatformUnlock(BatteryDeviceLock(role));
    return ret;
}

/* SAMPLE serializes this transition with removal, suspend and the worker. */
int32_t BatteryDeviceManagerActivate(enum BatteryRole role, void *context, bool *changed)
{
    struct BatteryDeviceSlot *slot;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || context == NULL || changed == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    slot = BatterySlot(role);
    if (slot->ops == NULL || slot->context != context) {
        return HDF_ERR_INVALID_OBJECT;
    }
    if (slot->ops->prepare != NULL) {
        return HDF_ERR_NOT_SUPPORT;
    }
    *changed = !slot->activated;
    slot->activated = true;
    return HDF_SUCCESS;
}

/* Caller holds SAMPLE. Only pending preparation or enabled sampling needs a timer. */
bool BatteryDeviceManagerNeedsWork(enum BatteryRole role)
{
    const struct BatteryDeviceSlot *slot;
    if (role < 0 || role >= BATTERY_ROLE_COUNT) {
        return false;
    }
    slot = BatterySlot(role);
    return slot->preparePending || slot->activated;
}

bool BatteryDeviceManagerRemove(enum BatteryRole role, void *context)
{
    struct BatteryDeviceSlot *slot;
    bool removed = false;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || context == NULL) {
        return false;
    }
    slot = BatterySlot(role);
    BatteryPlatformLock(BatteryDeviceLock(role));
    if (slot->context == context) {
        memset(slot, 0, sizeof(*slot));
        removed = true;
    }
    BatteryPlatformUnlock(BatteryDeviceLock(role));
    return removed;
}

bool BatteryDeviceManagerContains(enum BatteryRole role)
{
    bool present;
    if (role < 0 || role >= BATTERY_ROLE_COUNT) {
        return false;
    }
    BatteryPlatformLock(BatteryDeviceLock(role));
    present = BatterySlot(role)->ops != NULL;
    BatteryPlatformUnlock(BatteryDeviceLock(role));
    return present;
}

/* The slot lock protects the callback and its context across a resume retry. */
static int32_t BatteryDeviceResume(struct BatteryDeviceSlot *slot)
{
    int32_t ret;
    if (!slot->resumePending) {
        return HDF_SUCCESS;
    }
    ret = slot->ops->resume(slot->context);
    slot->resumePending = ret != HDF_SUCCESS;
    return ret;
}

int32_t BatteryDeviceManagerSetSuspended(enum BatteryRole role, bool suspended)
{
    struct BatteryDeviceSlot *slot;
    int32_t ret = HDF_SUCCESS;
    if (role < 0 || role >= BATTERY_ROLE_COUNT) {
        return HDF_ERR_INVALID_PARAM;
    }
    slot = BatterySlot(role);
    BatteryPlatformLock(BatteryDeviceLock(role));
    if (!slot->activated) {
        BatteryPlatformUnlock(BatteryDeviceLock(role));
        return HDF_SUCCESS;
    }
    if (!suspended) {
        ret = BatteryDeviceResume(slot);
        if (slot->ops != NULL) {
            slot->info.state = ret == HDF_SUCCESS ? BATTERY_DEVICE_REGISTERED : BATTERY_DEVICE_ERROR;
        }
    } else if (slot->ops != NULL) {
        slot->info.state = BATTERY_DEVICE_SUSPENDED;
        slot->resumePending = slot->ops->resume != NULL;
        if (slot->ops->suspend != NULL) {
            ret = slot->ops->suspend(slot->context);
        }
    }
    BatteryPlatformUnlock(BatteryDeviceLock(role));
    return ret;
}

static int32_t BatteryPrepareSlot(struct BatteryDeviceSlot *slot)
{
    int32_t ret;
    if (!slot->preparePending) {
        return slot->activated ? HDF_SUCCESS : HDF_ERR_DEVICE_BUSY;
    }
    ret = slot->ops->prepare(slot->context);
    slot->preparePending = ret == HDF_ERR_DEVICE_BUSY || ret == HDF_ERR_IO;
    /* While retrying a previously active charger, keep its stop path available. */
    if (!slot->preparePending) {
        slot->activated = ret == HDF_SUCCESS;
    }
    return ret;
}

static void BatteryCheckChargerHealth(const struct BatteryDeviceSlot *slot, struct BatteryDeviceSample *sample)
{
    struct BatteryChargerFeedback *feedback = &sample->feedback;
    uint32_t fields = BatteryFeedbackFields(feedback);
    if (slot->chargerOps == NULL || slot->chargerOps->isChargeHealthy == NULL) {
        return;
    }
    /* A hook cannot clear an existing fault or refresh stale stage data. */
    feedback->fault = !slot->chargerOps->isChargeHealthy(slot->context) ||
        ((fields & BATTERY_FEEDBACK_FAULT) && feedback->fault);
    feedback->validFields = fields | BATTERY_FEEDBACK_FAULT;
    if (fields == 0) {
        feedback->sampledAtMs = sample->sampledAtMs;
    }
}

int32_t BatteryDeviceManagerRead(enum BatteryRole role, struct BatteryDeviceSample *sample, int32_t *temperatureError)
{
    struct BatteryDeviceSlot *slot;
    int32_t ret = HDF_ERR_NOT_SUPPORT;
    if (role < 0 || role >= BATTERY_ROLE_COUNT || sample == NULL || temperatureError == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    slot = BatterySlot(role);
    *temperatureError = HDF_SUCCESS;
    BatteryPlatformLock(BatteryDeviceLock(role));
    if (slot->ops != NULL) {
        ret = BatteryDeviceResume(slot);
        if (ret == HDF_SUCCESS) {
            ret = BatteryPrepareSlot(slot);
        }
        if (ret == HDF_SUCCESS) {
            ret = slot->ops->read(slot->context, sample);
            if (slot->ops->prepare != NULL && (ret == HDF_ERR_INVALID_OBJECT || ret == HDF_ERR_IO)) {
                slot->preparePending = true;
            }
        }
        if (ret == HDF_SUCCESS && role == BATTERY_CHARGER) {
            BatteryCheckChargerHealth(slot, sample);
        }
        if (ret == HDF_SUCCESS && slot->ops->readTemperature != NULL) {
            struct BatterySnapshot *snapshot = &sample->snapshot;
            snapshot->validMask &= ~BATTERY_TEMPERATURE;
            *temperatureError = slot->ops->readTemperature(slot->context, &snapshot->temperatureDeciC);
            if (*temperatureError == HDF_SUCCESS) {
                snapshot->validMask |= BATTERY_TEMPERATURE;
            }
        }
    }
    BatteryPlatformUnlock(BatteryDeviceLock(role));
    return ret;
}

int32_t BatteryDeviceManagerCalibrateFull(void)
{
    const struct BatteryDeviceSlot *gauge = BatterySlot(BATTERY_GAUGE);
    int32_t ret = HDF_ERR_NOT_SUPPORT;

    BatteryPlatformLock(BATTERY_LOCK_GAUGE);
    if (gauge->activated && !gauge->preparePending && !gauge->resumePending && gauge->ops->calibrateFull != NULL) {
        ret = gauge->ops->calibrateFull(gauge->context);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_GAUGE);
    return ret;
}

int32_t BatteryDeviceManagerSetChargerOps(const struct BatteryChargerOps *ops, void *context)
{
    struct BatteryDeviceSlot *charger = BatterySlot(BATTERY_CHARGER);
    const struct BatteryChargeLimits *fixed;
    int32_t ret = HDF_SUCCESS;
    if (ops == NULL || context == NULL ||
        (ops->programmableLimits & ~BATTERY_OPTIONAL_LIMITS) != 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    fixed = &ops->capabilities.fixedLimits;
    if (ops->setEnabled != NULL) {
        if (ops->apply != NULL || ops->programmableLimits != 0 ||
            fixed->chargeCurrentUa == 0 || fixed->inputCurrentUa == 0 || fixed->chargeVoltageUv == 0) {
            return HDF_ERR_INVALID_PARAM;
        }
    } else if (fixed->chargeCurrentUa || fixed->inputCurrentUa || fixed->chargeVoltageUv) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_CHARGER);
    if (charger->context != context) {
        ret = HDF_ERR_INVALID_OBJECT;
    } else if (charger->chargerOps != NULL) {
        ret = HDF_ERR_DEVICE_BUSY;
    } else {
        charger->chargerOps = ops;
        charger->info.capabilities |= BATTERY_CAP_FEEDBACK |
            (ops->apply != NULL || ops->setEnabled != NULL ? BATTERY_CAP_CONTROL : 0) |
            (ops->isChargeHealthy != NULL ? BATTERY_CAP_HEALTH_CHECK : 0);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_CHARGER);
    return ret;
}

bool BatteryDeviceManagerOwnsChargerOps(const void *context)
{
    const struct BatteryDeviceSlot *charger = BatterySlot(BATTERY_CHARGER);
    bool owns;
    BatteryPlatformLock(BATTERY_LOCK_CHARGER);
    owns = charger->chargerOps != NULL && charger->context == context;
    BatteryPlatformUnlock(BATTERY_LOCK_CHARGER);
    return owns;
}

bool BatteryDeviceManagerHasChargerOps(void)
{
    bool available;
    BatteryPlatformLock(BATTERY_LOCK_CHARGER);
    available = BatterySlot(BATTERY_CHARGER)->chargerOps != NULL;
    BatteryPlatformUnlock(BATTERY_LOCK_CHARGER);
    return available;
}

bool BatteryDeviceManagerCanApplyChargePlan(void)
{
    const struct BatteryDeviceSlot *charger = BatterySlot(BATTERY_CHARGER);
    const struct BatteryChargerOps *ops;
    bool canApply;
    BatteryPlatformLock(BATTERY_LOCK_CHARGER);
    ops = charger->chargerOps;
    canApply = charger->activated && ops != NULL && (ops->apply != NULL || ops->setEnabled != NULL) &&
        !charger->resumePending;
    BatteryPlatformUnlock(BATTERY_LOCK_CHARGER);
    return canApply;
}

/* The caller holds SAMPLE, which also serializes registration and removal. */
struct BatteryChargerCapabilities BatteryDeviceManagerChargerCapabilities(void)
{
    const struct BatteryChargerOps *ops = BatterySlot(BATTERY_CHARGER)->chargerOps;
    return ops != NULL ? ops->capabilities : (struct BatteryChargerCapabilities){0};
}

int32_t BatteryDeviceManagerApplyChargePlan(const struct BatteryChargePlan *requested, struct BatteryChargePlan *applied,
    uint32_t *programmableLimits, bool *switchOnly)
{
    const struct BatteryDeviceSlot *charger = BatterySlot(BATTERY_CHARGER);
    int32_t ret = HDF_ERR_NOT_SUPPORT;
    BatteryPlatformLock(BATTERY_LOCK_CHARGER);
    /* A previously active charger may still need to stop after losing its input source. */
    if (charger->activated && !charger->resumePending && charger->chargerOps != NULL &&
        (!charger->preparePending || !requested->enable)) {
        const struct BatteryChargerOps *ops = charger->chargerOps;
        *programmableLimits = ops->programmableLimits;
        *switchOnly = ops->setEnabled != NULL;
        if (*switchOnly) {
            applied->state = requested->state;
            applied->reason = requested->reason;
            applied->enable = !requested->enable;
            ret = ops->setEnabled(charger->context, requested->enable, &applied->enable);
        } else if (ops->apply != NULL) {
            ret = ops->apply(charger->context, requested, applied);
        }
    }
    BatteryPlatformUnlock(BATTERY_LOCK_CHARGER);
    return ret;
}
