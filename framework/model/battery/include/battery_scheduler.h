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

#ifndef HDF_BATTERY_SCHEDULER_H
#define HDF_BATTERY_SCHEDULER_H

#include "hdf_base.h"
#include "hdf_battery_protocol.h"
#include "battery_event.h"

#define BATTERY_SAMPLE_INTERVAL_MS 2000U
#define BATTERY_MAX_SAMPLE_AGE_MS 10000U
#define BATTERY_MIN_INTERVAL_MS 100U
#define BATTERY_MAX_INTERVAL_MS (BATTERY_MAX_SAMPLE_AGE_MS * 4U / 5U)

struct BatteryAdaptiveConfig {
    uint32_t prechargeIntervalMs;
    uint32_t chargingIntervalMs;
    uint32_t topOffIntervalMs;
    uint32_t fullIntervalMs;
    uint32_t dischargingIntervalMs;
    uint32_t lowCapacityIntervalMs;
    uint32_t criticalCapacityIntervalMs;
    uint32_t absentIntervalMs;
    uint32_t lowCapacityPercent;
    uint32_t criticalCapacityPercent;
    uint32_t capacityHysteresisPercent;
};

struct BatteryRetryConfig {
    uint32_t prepareRetryMs;
    uint32_t maxPrepareRetryMs;
    uint32_t errorRetryMs;
    uint32_t maxErrorRetryMs;
};

struct BatteryManagementStatus;
struct BatterySamplingConfig;
struct BatterySamplingInput {
    const struct BatterySnapshot *snapshot;
    const struct BatteryManagementStatus *management; /* Always available, including observation. */
    const struct BatterySamplingConfig *config;
    uint64_t nowMs;
    uint32_t defaultIntervalMs;
    uint32_t pendingEvents;
    uint32_t eventSourceMask; /* Bit per BatteryRole. */
};

struct BatterySamplingPlan {
    uint32_t intervalMs; /* Shared gauge/charger cycle. Only the framework may stop polling. */
};

/* Called under SAMPLE. Do not perform I/O, retain input pointers or re-enter the manager. */
struct BatterySamplingPolicyOps {
    const char *name;
    int32_t (*validate)(const struct BatterySamplingConfig *config);
    int32_t (*evaluate)(void *context, const struct BatterySamplingInput *input, struct BatterySamplingPlan *plan);
    void (*reset)(void *context);
};

struct BatterySamplingConfig {
    uint32_t defaultIntervalMs;
    const struct BatterySamplingPolicyOps *policy;
    void *policyContext;
    struct BatteryAdaptiveConfig adaptive;
    struct BatteryRetryConfig retry;
    struct BatteryEventConfig events;
};

extern const struct BatterySamplingPolicyOps g_batteryFixedSamplingPolicy;
extern const struct BatterySamplingPolicyOps g_batteryAdaptiveSamplingPolicy;
extern const struct BatterySamplingPolicyOps g_batteryCustomSamplingPolicy;
/* One product implementation for HCS policy="custom". Unregister before
 * freeing ops or context. Registration does not override fixed/adaptive. */
int32_t BatteryRegisterCustomSamplingPolicy(const struct BatterySamplingPolicyOps *ops, void *context);
int32_t BatteryUnregisterCustomSamplingPolicy(const struct BatterySamplingPolicyOps *ops, void *context);
void BatterySamplingDefaults(struct BatterySamplingConfig *config);
int32_t BatterySamplingValidate(const struct BatterySamplingConfig *config);
/* Product-owned policy and context must outlive the registration. */
int32_t BatterySamplingStart(const struct BatterySamplingConfig *config, void *owner);
int32_t BatterySamplingStop(void *owner);

#endif
