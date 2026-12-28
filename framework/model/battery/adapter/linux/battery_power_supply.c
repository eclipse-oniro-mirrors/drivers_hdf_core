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

#include <linux/device.h>
#include <linux/err.h>
#include <linux/power_supply.h>
#include <linux/workqueue.h>
#include "hdf_battery_service.h"
#include "osal_mem.h"

struct BatteryPsy {
    struct device *parent;
    struct power_supply *battery;
    struct work_struct changedWork;
};

static enum power_supply_property g_batteryProperties[] = {
    POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW,
    POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP,
    POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_STATUS,
};

static int BatteryLinuxStatus(int status)
{
    switch (status) {
        case HDF_BATTERY_STATUS_CHARGING: return POWER_SUPPLY_STATUS_CHARGING;
        case HDF_BATTERY_STATUS_DISCHARGING: return POWER_SUPPLY_STATUS_DISCHARGING;
        case HDF_BATTERY_STATUS_NOT_CHARGING: return POWER_SUPPLY_STATUS_NOT_CHARGING;
        case HDF_BATTERY_STATUS_FULL: return POWER_SUPPLY_STATUS_FULL;
        default: return POWER_SUPPLY_STATUS_UNKNOWN;
    }
}

static int BatteryLinuxHealth(int health)
{
    switch (health) {
        case HDF_BATTERY_HEALTH_GOOD: return POWER_SUPPLY_HEALTH_GOOD;
        case HDF_BATTERY_HEALTH_OVERHEAT: return POWER_SUPPLY_HEALTH_OVERHEAT;
        case HDF_BATTERY_HEALTH_OVERVOLTAGE: return POWER_SUPPLY_HEALTH_OVERVOLTAGE;
        case HDF_BATTERY_HEALTH_COLD: return POWER_SUPPLY_HEALTH_COLD;
        case HDF_BATTERY_HEALTH_DEAD: return POWER_SUPPLY_HEALTH_DEAD;
        default: return POWER_SUPPLY_HEALTH_UNKNOWN;
    }
}

static int BatteryPsyGet(struct power_supply *psy, enum power_supply_property property,
    union power_supply_propval *value)
{
    struct BatterySnapshot s = {0};
    uint32_t field;
    int32_t ret = BatteryGetSnapshot(&s);
    (void)psy;
    if (ret != HDF_SUCCESS) {
        return ret == HDF_ERR_NOT_SUPPORT ? -ENODATA : -EIO;
    }
    switch (property) {
        case POWER_SUPPLY_PROP_CAPACITY:
            field = BATTERY_CAPACITY; value->intval = s.capacityPercent; break;
        case POWER_SUPPLY_PROP_VOLTAGE_NOW:
            field = BATTERY_VOLTAGE; value->intval = s.voltageUv; break;
        case POWER_SUPPLY_PROP_CURRENT_NOW:
            field = BATTERY_CURRENT; value->intval = s.currentUa; break;
        case POWER_SUPPLY_PROP_TEMP:
            field = BATTERY_TEMPERATURE; value->intval = s.temperatureDeciC; break;
        case POWER_SUPPLY_PROP_PRESENT:
            field = BATTERY_PRESENT; value->intval = s.present; break;
        case POWER_SUPPLY_PROP_HEALTH:
            field = BATTERY_HEALTH; value->intval = BatteryLinuxHealth(s.health); break;
        case POWER_SUPPLY_PROP_STATUS:
            field = BATTERY_STATUS; value->intval = BatteryLinuxStatus(s.status); break;
        default:
            return -EINVAL;
    }
    return (s.validMask & field) ? 0 : -ENODATA;
}

static const struct power_supply_desc g_batteryDesc = {
    .name = "hdf_battery",
    .type = POWER_SUPPLY_TYPE_BATTERY,
    .properties = g_batteryProperties,
    .num_properties = ARRAY_SIZE(g_batteryProperties),
    .get_property = BatteryPsyGet,
    /* No write API or implicit thermal/charging policy in this example. */
    .no_thermal = true,
};

static void BatteryPsyWork(struct work_struct *work)
{
    struct BatteryPsy *bridge = container_of(work, struct BatteryPsy, changedWork);
    power_supply_changed(bridge->battery);
}

static void BatteryPsyChanged(void *context)
{
    struct BatteryPsy *bridge = context;
    schedule_work(&bridge->changedWork);
}

static void BatteryPsyRelease(struct HdfDeviceObject *device)
{
    struct BatteryPsy *bridge;
    if (device == NULL || device->priv == NULL) {
        return;
    }
    bridge = device->priv;
    BatteryClearObserver(bridge);
    cancel_work_sync(&bridge->changedWork);
    if (bridge->battery != NULL) {
        power_supply_unregister(bridge->battery);
    }
    if (bridge->parent != NULL) {
        root_device_unregister(bridge->parent);
    }
    OsalMemFree(bridge);
    device->priv = NULL;
}

static int32_t BatteryPsyInit(struct HdfDeviceObject *device)
{
    struct BatteryPsy *bridge;
    struct power_supply_config config = {0};
    int32_t ret;
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    bridge = OsalMemCalloc(sizeof(*bridge));
    if (bridge == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    INIT_WORK(&bridge->changedWork, BatteryPsyWork);
    device->priv = bridge;
    bridge->parent = root_device_register("hdf_battery_parent");
    if (IS_ERR(bridge->parent)) {
        bridge->parent = NULL;
        ret = HDF_ERR_IO;
        goto fail;
    }
    config.drv_data = bridge;
    bridge->battery = power_supply_register(bridge->parent, &g_batteryDesc, &config);
    if (IS_ERR(bridge->battery)) {
        bridge->battery = NULL;
        ret = HDF_ERR_IO;
        goto fail;
    }
    ret = BatterySetObserver(BatteryPsyChanged, bridge);
    if (ret != HDF_SUCCESS) {
        goto fail;
    }
    return HDF_SUCCESS;
fail:
    BatteryPsyRelease(device);
    return ret;
}

static struct HdfDriverEntry g_batteryPsyEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_BATTERY_PSY",
    .Init = BatteryPsyInit,
    .Release = BatteryPsyRelease,
};
HDF_INIT(g_batteryPsyEntry);
