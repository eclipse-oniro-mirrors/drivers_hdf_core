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

#ifndef HDF_BATTERY_MANAGER_H
#define HDF_BATTERY_MANAGER_H

#include "hdf_battery_device.h"
#include "battery_scheduler.h"

/* One owner per role. Drivers enter the framework through these APIs.
 * Unregister waits for sampling before the driver may free its context.
 * Do not register/unregister from a read callback. */
int32_t BatteryRegister(enum BatteryRole role, const struct DeviceResourceNode *property,
    const struct BatteryOps *ops, void *context);
/* Synchronous drivers call once after setup, outside chip locks. This permits
 * sampling; READY is published only after a valid sample. Cancel asynchronous
 * notifications before unregistering and releasing the context. */
int32_t BatteryDeviceReady(enum BatteryRole role, void *context);
/* Consistent copies, including empty slots; no pointers to driver contexts. */
int32_t BatteryGetDeviceInfo(enum BatteryRole role, struct BatteryDeviceInfo *info);
int32_t BatteryGetDeviceById(uint32_t deviceId, enum BatteryRole *role, struct BatteryDeviceInfo *info);
uint32_t BatteryGetDeviceCount(bool readyOnly);
int32_t BatteryGetRelationship(struct BatteryRelationship *relationship);
/* Register feedback and optional control using the sampling context.
 * Registration alone does not start charge management. */
int32_t BatteryRegisterChargerOps(const struct BatteryChargerOps *ops, void *context);
void BatteryUnregister(enum BatteryRole role, void *context);
int32_t BatteryGetSnapshot(struct BatterySnapshot *snapshot);
int32_t BatteryGetDeviceSnapshot(struct BatterySnapshot *snapshot);
/* Read one cached field. The output is assigned only on success.
 * An unavailable field returns HDF_ERR_NOT_SUPPORT. */
int32_t BatteryGetCapacityPercent(int32_t *capacityPercent);
int32_t BatteryGetVoltageUv(int32_t *voltageUv);
int32_t BatteryGetCurrentUa(int32_t *currentUa);
int32_t BatteryGetTemperatureDeciC(int32_t *temperatureDeciC);
int32_t BatteryGetPresent(int32_t *present);
int32_t BatteryGetHealth(int32_t *health);
int32_t BatteryGetStatus(int32_t *status);
int32_t BatteryGetPlugged(int32_t *plugged);
int32_t BatteryGetSequence(uint64_t *sequence);
int32_t BatteryGetSampledAtMs(uint64_t *sampledAtMs);
int32_t BatteryGetCurrentAverageUa(int32_t *currentAverageUa);
int32_t BatteryGetFullCapacityUah(int32_t *fullCapacityUah);
/* bufferSize includes the terminating NUL. A short buffer returns HDF_ERR_OUT_OF_RANGE. */
int32_t BatteryGetTechnology(char *technology, size_t bufferSize);
int32_t BatteryGetRemainingCapacityUah(int32_t *remainingCapacityUah);
int32_t BatteryGetPluggedMaxCurrentUa(int32_t *pluggedMaxCurrentUa);
int32_t BatteryGetPluggedMaxVoltageUv(int32_t *pluggedMaxVoltageUv);
/* Sleepable invalidation notification; call after releasing chip locks. */
void BatteryChanged(void);
/* A provider notification can wake its own deferred initialization early.
 * Call from sleepable work, never under a chip lock or from a driver callback. */
int32_t BatterySourceChanged(enum BatteryRole role, void *context);

/* Platform worker entry. Returns the next delay in ms, or zero when idle. */
uint32_t BatteryManagerSampleAndPlan(void);
bool BatteryManagerSample(void);
/* Platform system sleep notifications. */
void BatteryManagerSuspend(void);
void BatteryManagerResume(void);

#endif
