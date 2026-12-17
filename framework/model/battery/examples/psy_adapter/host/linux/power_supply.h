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

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "device.h"

enum power_supply_property {
    POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW,
    POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH,
    POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_ONLINE,
};
/* Deliberately distinct values to check the Linux/HDF translations. */
enum {
    POWER_SUPPLY_STATUS_UNKNOWN = 10, POWER_SUPPLY_STATUS_CHARGING, POWER_SUPPLY_STATUS_DISCHARGING,
    POWER_SUPPLY_STATUS_NOT_CHARGING, POWER_SUPPLY_STATUS_FULL,
};
enum {
    POWER_SUPPLY_HEALTH_UNKNOWN = 20, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_OVERHEAT,
    POWER_SUPPLY_HEALTH_OVERVOLTAGE, POWER_SUPPLY_HEALTH_COLD, POWER_SUPPLY_HEALTH_DEAD,
};
enum { POWER_SUPPLY_TYPE_BATTERY, NOTIFY_DONE = 0, NOTIFY_OK = 1, PSY_EVENT_PROP_CHANGED = 1 };
union power_supply_propval { int intval; };
struct power_supply;
struct power_supply_desc {
    const char *name;
    int type;
    const enum power_supply_property *properties;
    size_t num_properties;
    int (*get_property)(struct power_supply *, enum power_supply_property, union power_supply_propval *);
    bool no_thermal;
};
struct power_supply { const struct power_supply_desc *desc; };
struct power_supply_config { void *drv_data; };
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); };

struct power_supply *power_supply_get_by_name(const char *name);
void power_supply_put(struct power_supply *psy);
int power_supply_get_property(struct power_supply *psy, enum power_supply_property property,
    union power_supply_propval *value);
int power_supply_reg_notifier(struct notifier_block *notifier);
void power_supply_unreg_notifier(struct notifier_block *notifier);
struct power_supply *power_supply_register(struct device *parent, const struct power_supply_desc *desc,
    const struct power_supply_config *config);
void power_supply_unregister(struct power_supply *psy);
void power_supply_changed(struct power_supply *psy);
