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

/* The Linux devices and work queue are simulated. Both adapters and the HDF
 * manager, configuration parser and snapshot dispatcher are production code. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/power_supply.h>
#include <linux/workqueue.h>
#include "example_host.h"
#include "../../charger_template/charger_template.h"
#include "../../fuelgauge_template/fuelgauge_template.h"

static struct notifier_block *listeners[2];
static struct work_struct *pending[3];
static struct delayed_work *poll;
static unsigned long pollDelay;
static struct device parent;
static struct power_supply exported;
static unsigned int references;
static unsigned int notifications;
static unsigned int propertyReads;
static bool batteryAvailable;
static bool missingTemp;
static int capacity = 67;
static int usbOnline;


// Currently, there are three ways to adapt and access;

// 1.Linux driver adapt (Not recommended)
// Linux FuelGauge ──┐
//                   ├── PSY_SOURCE ── HDF BatteryManager ── HDI
// Linux Charger ────┘

// 2. Mix adapt (recommended)
// Linux FuelGauge ── PSY_SOURCE ──┐
//                                 ├── BatteryManager ── HDI
// HDF Charger ────────────────────┘

// 3. HDF to Linux psy adapter (Not recommended)
// HDF FuelGauge ──┐
//                 ├── BatteryManager ── HDI
// HDF Charger ────┘         │
//                           └── PSY Adapter
//                                  │
//                      /sys/class/power_supply/hdf_battery

static const enum power_supply_property batteryFields[] = {
    POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW,
    POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_STATUS,
};
static const enum power_supply_property usbFields[] = {POWER_SUPPLY_PROP_ONLINE};
static const struct power_supply_desc batteryDesc = {
    .name = "battery", .properties = batteryFields, .num_properties = ARRAY_SIZE(batteryFields),
};
static const struct power_supply_desc fguDesc = {
    .name = "sc27xx-fgu", .properties = batteryFields, .num_properties = ARRAY_SIZE(batteryFields),
};
static const struct power_supply_desc usbDesc = {
    .name = "usb", .properties = usbFields, .num_properties = ARRAY_SIZE(usbFields),
};
static struct power_supply battery = {&batteryDesc};
static struct power_supply usb = {&usbDesc};
static struct power_supply fgu = {&fguDesc};

struct power_supply *power_supply_get_by_name(const char *name)
{
    struct power_supply *devices[] = {&battery, &usb, &fgu, &exported};
    for (size_t i = 0; i < ARRAY_SIZE(devices); ++i) {
        struct power_supply *psy = devices[i];
        if (psy == &battery && !batteryAvailable) {
            continue;
        }
        if (psy->desc && !strcmp(psy->desc->name, name)) {
            ++references;
            return psy;
        }
    }
    return NULL;
}

void power_supply_put(struct power_supply *psy)
{
    assert(psy && references);
    --references;
}

int power_supply_get_property(struct power_supply *psy, enum power_supply_property property,
    union power_supply_propval *value)
{
    if (psy == &exported) {
        return psy->desc->get_property(psy, property, value);
    }
    ++propertyReads;
    if (psy == &usb) {
        assert(property == POWER_SUPPLY_PROP_ONLINE);
        value->intval = usbOnline;
        return 0;
    }
    assert(psy == &battery || psy == &fgu);
    switch (property) {
        case POWER_SUPPLY_PROP_CAPACITY:
            value->intval = psy == &fgu ? 653 : capacity;
            break;
        case POWER_SUPPLY_PROP_VOLTAGE_NOW:
            value->intval = 3890000;
            break;
        case POWER_SUPPLY_PROP_CURRENT_NOW:
            value->intval = usbOnline ? 320000 : -240000;
            break;
        case POWER_SUPPLY_PROP_TEMP:
            if (missingTemp) {
                return -ENODATA;
            }
            value->intval = 253;
            break;
        case POWER_SUPPLY_PROP_PRESENT:
            value->intval = 1;
            break;
        case POWER_SUPPLY_PROP_HEALTH:
            value->intval = POWER_SUPPLY_HEALTH_GOOD;
            break;
        case POWER_SUPPLY_PROP_STATUS:
            value->intval = usbOnline ? POWER_SUPPLY_STATUS_CHARGING : POWER_SUPPLY_STATUS_DISCHARGING;
            break;
        default:
            return -EINVAL;
    }
    return 0;
}

int power_supply_reg_notifier(struct notifier_block *notifier)
{
    for (size_t i = 0; i < ARRAY_SIZE(listeners); ++i) {
        if (!listeners[i]) {
            listeners[i] = notifier;
            return 0;
        }
    }
    return -EBUSY;
}

void power_supply_unreg_notifier(struct notifier_block *notifier)
{
    for (size_t i = 0; i < ARRAY_SIZE(listeners); ++i) {
        if (listeners[i] == notifier) {
            listeners[i] = NULL;
            return;
        }
    }
    assert(false);
}

bool schedule_work(struct work_struct *work)
{
    for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
        if (pending[i] == work) {
            return false;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
        if (!pending[i]) {
            pending[i] = work;
            return true;
        }
    }
    abort();
}

bool cancel_work_sync(struct work_struct *work)
{
    for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
        if (pending[i] == work) {
            pending[i] = NULL;
            return true;
        }
    }
    return false;
}

/* Only the mixed scenario has a timer. Fire it explicitly in simulated time. */
bool schedule_delayed_work(struct delayed_work *item, unsigned long delay)
{
    if (!delay) {
        return schedule_work(&item->work);
    }
    assert(!poll);
    poll = item;
    pollDelay = delay;
    return true;
}

bool cancel_delayed_work_sync(struct delayed_work *item)
{
    if (poll == item) {
        poll = NULL;
        return true;
    }
    return cancel_work_sync(&item->work);
}

static unsigned int DrainWork(void)
{
    unsigned int count = 0;
    for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
        struct work_struct *work = pending[i];
        if (work) {
            pending[i] = NULL;
            work->func(work);
            ++count;
        }
    }
    return count;
}

static void Notify(struct power_supply *supply)
{
    unsigned int before = propertyReads;
    for (size_t i = 0; i < ARRAY_SIZE(listeners); ++i) {
        struct notifier_block *listener = listeners[i];
        if (listener) {
            listener->notifier_call(listener, PSY_EVENT_PROP_CHANGED, supply);
        }
    }
    assert(propertyReads == before); /* Notifier only queues work. */
}

struct device *root_device_register(const char *name)
{
    assert(!parent.name);
    parent.name = name;
    return &parent;
}

void root_device_unregister(struct device *dev)
{
    assert(dev == &parent && !exported.desc);
    parent.name = NULL;
}

struct power_supply *power_supply_register(struct device *dev, const struct power_supply_desc *desc,
    const struct power_supply_config *config)
{
    assert(dev == &parent && parent.name && config->drv_data && !exported.desc);
    assert(desc->type == POWER_SUPPLY_TYPE_BATTERY && desc->get_property && desc->num_properties == 7);
    exported.desc = desc;
    return &exported;
}

void power_supply_unregister(struct power_supply *psy)
{
    assert(psy == &exported && !references);
    exported.desc = NULL;
}

void power_supply_changed(struct power_supply *psy)
{
    assert(psy == &exported && psy->desc);
    ++notifications;
}

void CheckPsyCleanup(void)
{
    assert(!references && !parent.name && !exported.desc && !poll);
    for (size_t i = 0; i < ARRAY_SIZE(listeners); ++i) {
        assert(!listeners[i]);
    }
    for (size_t i = 0; i < ARRAY_SIZE(pending); ++i) {
        assert(!pending[i]);
    }
}

static void ImportLinux(struct HdfDeviceObject *manager)
{
    /* The USB supply exists, but neither role can finish prepare until
     * the provider of the battery properties appears. */
    assert(listeners[0] && listeners[1]);
    Step("waiting for PSY");
    struct BatterySnapshot s = ReadService(manager);
    assert(!s.validMask && !BatteryGetDeviceCount(true));
    batteryAvailable = true;
    Notify(&battery);
    Notify(&battery);
    assert(DrainWork() == 2); /* Coalesced once per role. */
    struct BatteryManagementStatus status = Step("Linux battery");
    assert(status.mode == BATTERY_MANAGEMENT_OBSERVE && !status.appliedKnown);
    s = ReadService(manager);
    assert(s.validMask == BATTERY_V2_FIELDS && s.capacityPercent == 67 && s.currentUa == -240000);
    assert(s.health == HDF_BATTERY_HEALTH_GOOD && s.status == HDF_BATTERY_STATUS_DISCHARGING);
    assert(s.plugged == HDF_BATTERY_PLUG_NONE && s.temperatureDeciC == 253 && !references);
    printf("  Linux battery -> HDF: capacity=%d%% current=%duA temp=%d dC\n",
        s.capacityPercent, s.currentUa, s.temperatureDeciC);

    usbOnline = 1;
    Notify(&usb);
    assert(DrainWork() == 1);
    Step("Linux USB online");
    s = ReadService(manager);
    assert(s.plugged == HDF_BATTERY_PLUG_USB && s.status == HDF_BATTERY_STATUS_CHARGING);
    assert(s.currentUa == 320000 && !(s.validMask & BATTERY_INPUT_LIMITS));
    missingTemp = true;
    capacity = 0;
    Notify(&battery);
    assert(DrainWork() == 2);
    Step("missing TEMP");
    s = ReadService(manager);
    assert(s.validMask == (BATTERY_V2_FIELDS & ~BATTERY_TEMPERATURE));
    assert(s.capacityPercent == 0 && s.present);
    printf("  TEMP unavailable, true 0%% preserved, mask=0x%x\n", s.validMask);
    /* Leave work pending to check that Release drains it. */
    Notify(&usb);
}

static void ImportGauge(struct HdfDeviceObject *manager, struct ExampleCharger *charger)
{
    charger->registers.attached = true;
    charger->registers.powerGood = true;
    struct BatteryManagementStatus status = Step("Linux FGU + HDF");
    struct BatterySnapshot s = ReadService(manager);
    assert(s.devices[BATTERY_GAUGE].deviceId == 104 && s.devices[BATTERY_CHARGER].deviceId == 103);
    assert(s.capacityPercent == 65 && s.voltageUv == 3890000 && s.currentUa == -240000);
    assert((s.validMask & BATTERY_TEMPERATURE) == 0 && s.plugged == HDF_BATTERY_PLUG_USB);
    assert(s.pluggedMaxCurrentUa == 500000 && !charger->writes && !status.appliedKnown);
    assert(status.mode == BATTERY_MANAGEMENT_OBSERVE);
    printf("  Linux FGU 653/1000 -> HDF %d%%, virtual USB limit=%duA\n",
        s.capacityPercent, s.pluggedMaxCurrentUa);
    Notify(&usb); /* This role belongs to the HDF charger. */
    assert(DrainWork() == 0);
    Notify(&fgu);
    assert(DrainWork() == 1);
    Step("FGU notification");
    struct delayed_work *timer = poll;
    assert(timer && pollDelay == 30000);
    poll = NULL;
    unsigned int before = propertyReads;
    timer->work.func(&timer->work);
    assert(poll == timer && pollDelay == 30000 && propertyReads == before);
    Step("FGU poll expiry");
    assert(propertyReads > before && !charger->writes);
}

static int GetExport(enum power_supply_property property, int *out)
{
    struct power_supply *psy = power_supply_get_by_name("hdf_battery");
    union power_supply_propval value = {0};
    assert(psy);
    int ret = power_supply_get_property(psy, property, &value);
    power_supply_put(psy);
    if (!ret) {
        *out = value.intval;
    }
    return ret;
}

static void ExportHdf(struct HdfDeviceObject *manager, struct ExampleGauge *gauge, struct ExampleCharger *charger)
{
    struct HdfDeviceObject bridge = {0};
    const struct HdfDriverEntry *entry = LoadDevice("psy_export", &bridge);
    int value = -1;
    Step("gauge preparing");
    assert(GetExport(POWER_SUPPLY_PROP_CAPACITY, &value) == -ENODATA && value == -1);
    Step("HDF battery");
    assert(DrainWork() == 1 && notifications == 1);
    struct BatterySnapshot s = ReadService(manager);
    unsigned int reads = gauge->reads + charger->reads;
    assert(GetExport(POWER_SUPPLY_PROP_CAPACITY, &value) == 0 && value == s.capacityPercent && value == 65);
    assert(GetExport(POWER_SUPPLY_PROP_VOLTAGE_NOW, &value) == 0 && value == s.voltageUv);
    assert(GetExport(POWER_SUPPLY_PROP_CURRENT_NOW, &value) == 0 && value == -240000);
    assert(GetExport(POWER_SUPPLY_PROP_TEMP, &value) == 0 && value == 250);
    assert(GetExport(POWER_SUPPLY_PROP_PRESENT, &value) == 0 && value == 1);
    assert(GetExport(POWER_SUPPLY_PROP_STATUS, &value) == 0 && value == POWER_SUPPLY_STATUS_DISCHARGING);
    assert(GetExport(POWER_SUPPLY_PROP_HEALTH, &value) == -ENODATA);
    assert(GetExport(POWER_SUPPLY_PROP_ONLINE, &value) == -EINVAL);
    assert(gauge->reads + charger->reads == reads);
    printf("  HDF -> Linux hdf_battery: %d%%, seven published properties, no extra chip reads\n", s.capacityPercent);

    gauge->registers.socPermille = 0;
    assert(BatteryReportEvent(BATTERY_GAUGE, gauge, BATTERY_EVENT_CAPACITY_CHANGED) == HDF_SUCCESS);
    Step("SOC changed");
    assert(DrainWork() == 1 && notifications == 2);
    assert(GetExport(POWER_SUPPLY_PROP_CAPACITY, &value) == 0 && value == 0);
    gauge->registers.present = false;
    Step("cell removed");
    assert(GetExport(POWER_SUPPLY_PROP_PRESENT, &value) == 0 && value == 0);
    assert(GetExport(POWER_SUPPLY_PROP_CAPACITY, &value) == -ENODATA);
    entry->Release(&bridge);
    assert(!bridge.priv && !power_supply_get_by_name("hdf_battery"));
    assert(!DrainWork() && notifications == 2);
    gauge->registers.present = true;
    Step("bridge released");
    assert(!DrainWork() && !charger->writes);
}

void RunPsyExample(const char *mode, struct HdfDeviceObject *manager, void *gauge, void *charger)
{
    if (!strcmp(mode, "psy-source")) {
        ImportLinux(manager);
    } else if (!strcmp(mode, "psy-mixed")) {
        ImportGauge(manager, charger);
    } else {
        assert(!strcmp(mode, "psy-export"));
        ExportHdf(manager, gauge, charger);
    }
}
