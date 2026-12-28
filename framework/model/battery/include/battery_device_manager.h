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

#ifndef BATTERY_DEVICE_MANAGER_H
#define BATTERY_DEVICE_MANAGER_H

#include "hdf_battery_device.h"

/* Internal registry: fixed gauge/charger slots, no service or snapshot policy. */
int32_t BatteryDeviceManagerAdd(enum BatteryRole role, const struct DeviceResourceNode *property,
    const struct BatteryOps *ops, void *context);
int32_t BatteryDeviceManagerActivate(enum BatteryRole role, void *context, bool *changed);
bool BatteryDeviceManagerNeedsWork(enum BatteryRole role);
int32_t BatteryDeviceManagerBind(const struct BatteryRelationship *relationship);
void BatteryDeviceManagerUnbind(void);
void BatteryDeviceManagerDescribe(struct BatterySnapshot *snapshot);
void BatteryDeviceManagerSampled(enum BatteryRole role, int32_t error);
bool BatteryDeviceManagerRemove(enum BatteryRole role, void *context);
bool BatteryDeviceManagerContains(enum BatteryRole role);
int32_t BatteryDeviceManagerRead(enum BatteryRole role, struct BatteryDeviceSample *sample, int32_t *temperatureError);
int32_t BatteryDeviceManagerSetSuspended(enum BatteryRole role, bool suspended);
int32_t BatteryDeviceManagerCalibrateFull(void);
int32_t BatteryDeviceManagerSetChargerOps(const struct BatteryChargerOps *ops, void *context);
bool BatteryDeviceManagerOwnsChargerOps(const void *context);
bool BatteryDeviceManagerHasChargerOps(void);
bool BatteryDeviceManagerCanApplyChargePlan(void);
struct BatteryChargerCapabilities BatteryDeviceManagerChargerCapabilities(void);
int32_t BatteryDeviceManagerApplyChargePlan(const struct BatteryChargePlan *requested, struct BatteryChargePlan *applied,
    uint32_t *programmableLimits, bool *switchOnly);

#endif
