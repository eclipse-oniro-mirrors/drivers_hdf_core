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

#ifndef HDF_BATTERY_EXAMPLE_HOST_H
#define HDF_BATTERY_EXAMPLE_HOST_H

#include "hdf_battery_manager.h"
#include "hdf_battery_management.h"

const struct HdfDriverEntry *LoadDevice(const char *name, struct HdfDeviceObject *device);
struct BatterySnapshot ReadService(struct HdfDeviceObject *service);
struct BatteryManagementStatus Step(const char *label);
void RunPsyExample(const char *mode, struct HdfDeviceObject *service, void *gauge, void *charger);
void CheckPsyCleanup(void);

#endif
