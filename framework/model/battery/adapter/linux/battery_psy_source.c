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

/* Linux power_supply -> HDF source. Hardware remains owned by the Linux driver. */
#include <linux/errno.h>
#include <linux/jiffies.h>
#include <linux/limits.h>
#include <linux/power_supply.h>
#include <linux/string.h>
#include <linux/workqueue.h>
#include "device_resource_if.h"
#include "hdf_battery_manager.h"
#include "hdf_log.h"
#include "osal_mem.h"
#include "battery_units.h"

#define HDF_LOG_TAG battery_psy_source
#define BATTERY_PSY_SOURCE_CONFIG_VERSION 1U
#define BATTERY_PSY_NAME_SIZE 64
#define BATTERY_PSY_MIN_POLL_MS 1000U
#define BATTERY_PSY_MAX_POLL_MS 3600000U

struct BatteryPsySourceConfig {
    enum BatteryRole role;
    uint32_t fieldMask;
    uint32_t pollIntervalMs; /* 0 disables periodic invalidation. */
    uint32_t invertCurrent;
    uint32_t capacityScale; /* 100: standard percent, 1000: Unisoc FGU permille. */
    uint32_t pluggedType; /* Explicit board mapping for the single ONLINE source. */
    char supplyName[BATTERY_PSY_NAME_SIZE];
    char onlineSupplyName[BATTERY_PSY_NAME_SIZE];
};

struct BatteryPsySource {
    struct BatteryPsySourceConfig config;
    struct notifier_block notifier;
    struct delayed_work changedWork;
    struct delayed_work pollWork;
    bool notifierRegistered;
    bool roleRegistered;
};

static int32_t BatteryPsyReadName(const struct DeviceResourceIface *resource,
    const struct DeviceResourceNode *property, const char *key, char *name, size_t size)
{
    const char *value = NULL;
    if (resource->GetString(property, key, &value, NULL) != HDF_SUCCESS || value == NULL || value[0] == '\0' ||
        strscpy(name, value, size) < 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    /* Reading our HDF -> psy export would recurse under the battery registry mutex. */
    return strcmp(name, HDF_BATTERY_SERVICE) == 0 ? HDF_ERR_INVALID_PARAM : HDF_SUCCESS;
}

static int32_t BatteryPsyParseConfig(const struct DeviceResourceNode *property,
    struct BatteryPsySourceConfig *config)
{
    struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryPsySourceConfig parsed = {.capacityScale = 100};
    const struct DeviceResourceAttr *attr;
    uint32_t version = 0;
    uint32_t role = 0;
    uint32_t allowed;
    if (property == NULL || config == NULL || resource == NULL ||
        resource->GetUint32 == NULL || resource->GetString == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (resource->GetUint32(property, "configVersion", &version, 0) != HDF_SUCCESS ||
        resource->GetUint32(property, "role", &role, 0) != HDF_SUCCESS ||
        resource->GetUint32(property, "fieldMask", &parsed.fieldMask, 0) != HDF_SUCCESS ||
        resource->GetUint32(property, "pollIntervalMs", &parsed.pollIntervalMs, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (version != BATTERY_PSY_SOURCE_CONFIG_VERSION) {
        return HDF_ERR_NOT_SUPPORT;
    }
    if (role >= BATTERY_ROLE_COUNT) {
        return HDF_ERR_INVALID_PARAM;
    }
    parsed.role = (enum BatteryRole)role;
    for (attr = property->attrData; attr != NULL; attr = attr->next) {
        if (attr->name != NULL && strcmp(attr->name, "capacityScale") == 0 &&
            (resource->GetUint32(property, "capacityScale", &parsed.capacityScale, 100) != HDF_SUCCESS ||
            (parsed.capacityScale != 100 && parsed.capacityScale != 1000))) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    allowed = parsed.role == BATTERY_GAUGE ? BATTERY_GAUGE_V2_FIELDS :
        (BATTERY_CHARGER_V2_FIELDS | BATTERY_CHARGER_SENSOR_FIELDS);
    if (parsed.fieldMask == 0 || (parsed.fieldMask & ~allowed) != 0 ||
        (parsed.pollIntervalMs != 0 && parsed.pollIntervalMs < BATTERY_PSY_MIN_POLL_MS) ||
        parsed.pollIntervalMs > BATTERY_PSY_MAX_POLL_MS ||
        BatteryPsyReadName(resource, property, "supplyName", parsed.supplyName,
            sizeof(parsed.supplyName)) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (parsed.role == BATTERY_GAUGE &&
        (resource->GetUint32(property, "invertCurrent", &parsed.invertCurrent, 0) != HDF_SUCCESS ||
        parsed.invertCurrent > 1)) {
        return HDF_ERR_INVALID_PARAM;
    }
    if ((parsed.fieldMask & BATTERY_PLUG) &&
        (BatteryPsyReadName(resource, property, "onlineSupplyName", parsed.onlineSupplyName,
            sizeof(parsed.onlineSupplyName)) != HDF_SUCCESS ||
        resource->GetUint32(property, "pluggedType", &parsed.pluggedType, 0) != HDF_SUCCESS ||
        parsed.pluggedType < HDF_BATTERY_PLUG_AC || parsed.pluggedType > HDF_BATTERY_PLUG_WIRELESS)) {
        return HDF_ERR_INVALID_PARAM;
    }
    *config = parsed;
    return HDF_SUCCESS;
}

static int32_t BatteryPsyStatus(int value)
{
    switch (value) {
        case POWER_SUPPLY_STATUS_CHARGING: return HDF_BATTERY_STATUS_CHARGING;
        case POWER_SUPPLY_STATUS_DISCHARGING: return HDF_BATTERY_STATUS_DISCHARGING;
        case POWER_SUPPLY_STATUS_NOT_CHARGING: return HDF_BATTERY_STATUS_NOT_CHARGING;
        case POWER_SUPPLY_STATUS_FULL: return HDF_BATTERY_STATUS_FULL;
        default: return HDF_BATTERY_STATUS_UNKNOWN;
    }
}

static int32_t BatteryPsyHealth(int value)
{
    switch (value) {
        case POWER_SUPPLY_HEALTH_GOOD: return HDF_BATTERY_HEALTH_GOOD;
        case POWER_SUPPLY_HEALTH_OVERHEAT: return HDF_BATTERY_HEALTH_OVERHEAT;
        case POWER_SUPPLY_HEALTH_OVERVOLTAGE: return HDF_BATTERY_HEALTH_OVERVOLTAGE;
        case POWER_SUPPLY_HEALTH_COLD: return HDF_BATTERY_HEALTH_COLD;
        case POWER_SUPPLY_HEALTH_DEAD: return HDF_BATTERY_HEALTH_DEAD;
        default: return HDF_BATTERY_HEALTH_UNKNOWN;
    }
}

static int BatteryPsyReadProperty(struct power_supply *psy, enum power_supply_property property, int32_t *value)
{
    union power_supply_propval result = {0};
    size_t i;
    int ret;
    /* This tree's power_supply_get_property does not check the advertised properties. */
    for (i = 0; i < psy->desc->num_properties; ++i) {
        if (psy->desc->properties[i] == property) {
            ret = power_supply_get_property(psy, property, &result);
            if (ret == 0) {
                *value = result.intval;
            }
            return ret;
        }
    }
    return -EOPNOTSUPP;
}

static bool BatteryPsyUnavailable(int ret)
{
    return ret == -EINVAL || ret == -ENODATA || ret == -EOPNOTSUPP;
}

static int32_t BatteryPsyReadMeasurements(const struct BatteryPsySourceConfig *config,
    struct BatterySnapshot *snapshot)
{
    struct {
        uint32_t field;
        enum power_supply_property property;
        int32_t *value;
    } fields[] = {
        {BATTERY_CAPACITY, POWER_SUPPLY_PROP_CAPACITY, &snapshot->capacityPercent},
        {BATTERY_VOLTAGE, POWER_SUPPLY_PROP_VOLTAGE_NOW, &snapshot->voltageUv},
        {BATTERY_CURRENT, POWER_SUPPLY_PROP_CURRENT_NOW, &snapshot->currentUa},
        {BATTERY_TEMPERATURE, POWER_SUPPLY_PROP_TEMP, &snapshot->temperatureDeciC},
        {BATTERY_PRESENT, POWER_SUPPLY_PROP_PRESENT, &snapshot->present},
        {BATTERY_HEALTH, POWER_SUPPLY_PROP_HEALTH, &snapshot->health},
        {BATTERY_STATUS, POWER_SUPPLY_PROP_STATUS, &snapshot->status},
    };
    struct power_supply *psy;
    int32_t value;
    int32_t result = HDF_SUCCESS;
    size_t i;
    int ret;
    if ((config->fieldMask & ~BATTERY_PLUG) == 0) {
        return HDF_SUCCESS;
    }
    /* Lookup per query tolerates late registration/replacement; never cache an unowned pointer. */
    psy = power_supply_get_by_name(config->supplyName);
    if (psy == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    for (i = 0; i < ARRAY_SIZE(fields); ++i) {
        if (!(config->fieldMask & fields[i].field)) {
            continue;
        }
        ret = BatteryPsyReadProperty(psy, fields[i].property, &value);
        if (BatteryPsyUnavailable(ret)) {
            continue; /* Unavailable is not a valid zero. */
        }
        if (ret != 0) {
            result = HDF_ERR_IO;
            break;
        }
        if (fields[i].field == BATTERY_CAPACITY) {
            if (BatteryCapacityToPercent(value, config->capacityScale, &value) != HDF_SUCCESS) {
                result = HDF_ERR_INVALID_PARAM;
                break;
            }
        } else if (fields[i].field == BATTERY_CURRENT && config->invertCurrent) {
            if (value == S32_MIN) {
                result = HDF_ERR_INVALID_PARAM;
                break;
            }
            value = -value;
        } else if (fields[i].field == BATTERY_HEALTH) {
            value = BatteryPsyHealth(value);
        } else if (fields[i].field == BATTERY_STATUS) {
            value = BatteryPsyStatus(value);
        }
        *fields[i].value = value;
        snapshot->validMask |= fields[i].field;
    }
    power_supply_put(psy);
    return result;
}

static int32_t BatteryPsyReadPlug(const struct BatteryPsySourceConfig *config,
    struct BatterySnapshot *snapshot)
{
    struct power_supply *psy;
    int32_t online = 0;
    int ret;
    if (!(config->fieldMask & BATTERY_PLUG)) {
        return HDF_SUCCESS;
    }
    psy = power_supply_get_by_name(config->onlineSupplyName);
    if (psy == NULL) {
        return HDF_ERR_INVALID_OBJECT; /* Missing source must not be reported as unplugged. */
    }
    ret = BatteryPsyReadProperty(psy, POWER_SUPPLY_PROP_ONLINE, &online);
    power_supply_put(psy);
    if (BatteryPsyUnavailable(ret)) {
        return HDF_SUCCESS;
    }
    if (ret != 0) {
        return HDF_ERR_IO;
    }
    if (online < 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    snapshot->plugged = online ? (int32_t)config->pluggedType : HDF_BATTERY_PLUG_NONE;
    snapshot->validMask |= BATTERY_PLUG;
    return HDF_SUCCESS;
}

static int32_t BatteryPsyRead(void *context, struct BatteryDeviceSample *sample)
{
    struct BatteryPsySource *source = context;
    struct BatterySnapshot result = {0};
    int32_t ret;
    if (source == NULL || sample == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryPsyReadMeasurements(&source->config, &result);
    if (ret == HDF_SUCCESS) {
        ret = BatteryPsyReadPlug(&source->config, &result);
    }
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (!BatterySnapshotValid(&result)) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (result.validMask == 0) {
        return HDF_ERR_NOT_SUPPORT;
    }
    sample->snapshot = result;
    return HDF_SUCCESS;
}

static bool BatteryPsyAvailable(const char *name)
{
    struct power_supply *psy = power_supply_get_by_name(name);
    if (psy == NULL) {
        return false;
    }
    power_supply_put(psy);
    return true;
}

static int32_t BatteryPsyPrepare(void *context)
{
    const struct BatteryPsySource *source = context;
    const struct BatteryPsySourceConfig *config = &source->config;
    if (((config->fieldMask & ~BATTERY_PLUG) && !BatteryPsyAvailable(config->supplyName)) ||
        ((config->fieldMask & BATTERY_PLUG) && !BatteryPsyAvailable(config->onlineSupplyName))) {
        return HDF_ERR_DEVICE_BUSY;
    }
    return HDF_SUCCESS;
}

static const struct BatteryOps g_batteryPsyOps = {
    .prepare = BatteryPsyPrepare,
    .read = BatteryPsyRead,
};

static void BatteryPsyChangedWork(struct work_struct *work)
{
    struct BatteryPsySource *source = container_of(to_delayed_work(work), struct BatteryPsySource, changedWork);
    /* PSY_EVENT_PROP_CHANGED has no changed-property mask. Only classify
     * single-property sources; mixed sources could include an urgent change. */
    if (source->config.fieldMask == BATTERY_CAPACITY) {
        (void)BatteryReportEvent(source->config.role, source, BATTERY_EVENT_CAPACITY_CHANGED);
        return;
    }
    if (source->config.fieldMask == BATTERY_PLUG) {
        (void)BatteryReportEvent(source->config.role, source, BATTERY_EVENT_INPUT_CHANGED);
        return;
    }
    (void)BatterySourceChanged(source->config.role, source);
}

static void BatteryPsyPollWork(struct work_struct *work)
{
    struct BatteryPsySource *source = container_of(to_delayed_work(work), struct BatteryPsySource, pollWork);
    BatteryChanged();
    if (source->config.pollIntervalMs != 0) {
        schedule_delayed_work(&source->pollWork, msecs_to_jiffies(source->config.pollIntervalMs));
    }
}

static int BatteryPsyNotifier(struct notifier_block *notifier, unsigned long event, void *data)
{
    struct BatteryPsySource *source = container_of(notifier, struct BatteryPsySource, notifier);
    struct power_supply *psy = data;
    if (event != PSY_EVENT_PROP_CHANGED || psy == NULL || psy->desc == NULL || psy->desc->name == NULL) {
        return NOTIFY_DONE;
    }
    if (((source->config.fieldMask & ~BATTERY_PLUG) &&
        strcmp(psy->desc->name, source->config.supplyName) == 0) ||
        ((source->config.fieldMask & BATTERY_PLUG) &&
        strcmp(psy->desc->name, source->config.onlineSupplyName) == 0)) {
        /* psy uses an atomic notifier: do not read properties or enter the HDF registry here. */
        mod_delayed_work(system_wq, &source->changedWork, 0);
        return NOTIFY_OK;
    }
    return NOTIFY_DONE;
}

static void BatteryPsySourceRelease(struct HdfDeviceObject *device)
{
    struct BatteryPsySource *source;
    if (device == NULL || device->priv == NULL) {
        return;
    }
    source = device->priv;
    if (source->notifierRegistered) {
        power_supply_unreg_notifier(&source->notifier);
    }
    /* No new notifier work can be queued; this also drains self-rearming polling work. */
    cancel_delayed_work_sync(&source->changedWork);
    cancel_delayed_work_sync(&source->pollWork);
    if (source->roleRegistered) {
        BatteryUnregister(source->config.role, source);
    }
    OsalMemFree(source);
    device->priv = NULL;
}

static int32_t BatteryPsySourceInit(struct HdfDeviceObject *device)
{
    struct BatteryPsySourceConfig config = {0};
    struct BatteryPsySource *source;
    int32_t ret;
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryPsyParseConfig(device->property, &config);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("psy source: invalid HCS configuration, ret=%{public}d", ret);
        return ret;
    }
    source = OsalMemCalloc(sizeof(*source));
    if (source == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    source->config = config;
    source->notifier.notifier_call = BatteryPsyNotifier;
    INIT_DELAYED_WORK(&source->changedWork, BatteryPsyChangedWork);
    INIT_DELAYED_WORK(&source->pollWork, BatteryPsyPollWork);
    device->priv = source;
    if (power_supply_reg_notifier(&source->notifier) != 0) {
        ret = HDF_ERR_IO;
        goto fail;
    }
    source->notifierRegistered = true;
    ret = BatteryRegister(config.role, device->property, &g_batteryPsyOps, source);
    if (ret != HDF_SUCCESS) {
        goto fail;
    }
    source->roleRegistered = true;
    if (config.pollIntervalMs != 0) {
        schedule_delayed_work(&source->pollWork, msecs_to_jiffies(config.pollIntervalMs));
    }
    return HDF_SUCCESS;
fail:
    BatteryPsySourceRelease(device);
    return ret;
}

static struct HdfDriverEntry g_batteryPsySourceEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_BATTERY_PSY_SOURCE",
    .Init = BatteryPsySourceInit,
    .Release = BatteryPsySourceRelease,
};
HDF_INIT(g_batteryPsySourceEntry);
