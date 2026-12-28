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

#ifndef BATTERY_MANAGER_CONTEXT_H
#define BATTERY_MANAGER_CONTEXT_H

#include "hdf_battery_device.h"
#include "hdf_battery_management.h"

struct BatteryDeviceSlot {
    struct BatteryDeviceInfo info;
    uint32_t batteryId;
    const struct BatteryOps *ops;
    const struct BatteryChargerOps *chargerOps;
    void *context;
    bool activated;
    bool preparePending;
    bool resumePending;
};

struct BatteryDeviceManager {
    struct BatteryDeviceSlot slots[BATTERY_ROLE_COUNT];
    struct BatteryRelationship relationship;
};

struct BatterySample {
    struct BatteryDeviceSample data;
    int32_t error;
    int32_t temperatureError;
};

struct BatterySnapshotContext {
    struct BatterySample samples[BATTERY_ROLE_COUNT]; /* SAMPLE */
    struct BatterySnapshot published; /* SNAPSHOT */
    int32_t error; /* SNAPSHOT */
    struct BatterySnapshot notified; /* Last successful invalidation, under SAMPLE. */
    uint64_t notifiedAtMs;
    bool hasNotified;
    bool notificationPending;
};

struct BatteryStandardPolicyContext {
    struct BatteryChargeController controller;
    uint64_t fullCandidateAtMs;
    uint64_t lastFullSampleMs;
    bool fullCandidate;
    bool fullCalibrated;
};

struct BatteryManagementContext {
    void *owner;
    struct BatteryManagementConfig config;
    struct BatteryStandardPolicyContext standard;
    struct BatteryEstimator estimator;
    struct BatteryLimitRequest request;
    struct BatteryHdiLimits hdiLimits;
    struct BatteryManagementStatus status;
    bool actuatorFailed;
    bool actuatorUsed;
    bool stopPending;
    bool requestPending;
    bool diagnosticIssued;
    uint64_t diagnosticAtMs;
};

struct BatteryDeviceSchedule {
    uint64_t retryAtMs;
    uint32_t retryDelayMs;
    bool preparing;
};

struct BatteryAdaptiveState {
    bool low;
    bool critical;
};

struct BatteryEventContext {
    uint32_t pending[BATTERY_ROLE_COUNT];
    uint32_t system;
    uint64_t firstMs;
    uint64_t dueMs;
    uint64_t recheckMs;
    uint32_t cycleEvents;
    uint32_t cycleSources;
};

struct BatterySchedulerContext {
    void *owner;
    struct BatterySamplingConfig config;
    struct BatteryAdaptiveState adaptive;
    struct BatteryDeviceSchedule devices[BATTERY_ROLE_COUNT];
    uint64_t normalAtMs;
    uint64_t nextWorkAtMs;
    struct BatteryEventContext events;
    const struct BatterySamplingPolicyOps *customOps;
    void *customContext;
    bool customInitialized;
};

/* One logical battery. SAMPLE serializes slot changes, sampling, management
 * and suspend. Snapshot readers only take SNAPSHOT, never a chip lock. */
struct BatteryManagerContext {
    struct BatteryDeviceManager devices;
    struct BatterySnapshotContext snapshot;
    struct BatteryManagementContext management;
    struct BatterySchedulerContext scheduler;
    bool suspended;
};

/* Private to the framework. The manager owns both for its entire lifetime. */
struct BatteryDeviceManager *BatteryGetDeviceManager(void);
struct BatteryManagementContext *BatteryGetManagementContext(void);
struct BatterySchedulerContext *BatteryGetSchedulerContext(void);
void BatterySchedulerReset(struct BatterySchedulerContext *scheduler);
const struct BatterySamplingConfig *BatterySchedulerConfig(const struct BatteryManagerContext *manager);
extern const struct BatteryEventConfig g_batteryDefaultEvents;
bool BatteryEventConfigValid(const struct BatteryEventConfig *config);
void BatteryQueueEvent(struct BatteryManagerContext *manager, int role, uint32_t events);
uint32_t BatteryConsumeEvents(struct BatteryManagerContext *manager, uint64_t now);
bool BatteryNotificationDue(const struct BatteryManagerContext *manager, bool urgent, uint64_t now);
void BatterySystemChanged(uint32_t events);
void BatterySchedulerRecord(struct BatteryManagerContext *manager, enum BatteryRole role,
    int32_t error, bool preparing, uint64_t nowMs);
uint32_t BatterySchedulerNextDelayMs(struct BatteryManagerContext *manager, uint64_t nowMs, bool normalCycle);

#endif
