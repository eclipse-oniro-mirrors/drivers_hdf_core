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

#ifndef BATTERY_NATIVE_TEST_H
#define BATTERY_NATIVE_TEST_H

#include <assert.h>
#include "battery_device_manager.h"
#include "hdf_battery_manager.h"
#include "hdf_battery_management.h"
#include "ump9620_mock.h"

struct NativeTest {
    const char *name;
    void (*run)(void);
};

extern const struct NativeTest algorithmTests[];
extern const struct NativeTest gaugeTests[];
extern const struct NativeTest deviceTests[];
extern const struct NativeTest configTests[];
extern const struct NativeTest managerTests[];
extern const struct NativeTest mockTests[];
extern const struct NativeTest protocolTests[];
extern const struct NativeTest scApiTests[];
extern const size_t g_ump9620FguEntryHdfEntry;

void FailNextCalloc(void);
unsigned int PendingSampleRequests(void);
const struct DeviceResourceNode *TestNode(const char *name);
int32_t OpenGauge(struct HdfDeviceObject *device);
void StartGauge(void);
void StopGauge(void);
struct BatterySnapshot Advance(uint64_t elapsedMs);

#endif
