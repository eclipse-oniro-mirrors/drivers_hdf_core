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

#ifndef HDF_BATTERY_MANAGEMENT_H
#define HDF_BATTERY_MANAGEMENT_H

#include "battery_management.h"
#include "battery_scheduler.h"

struct BatteryChargePolicyOps;
struct BatteryManagementConfig {
    struct BatteryRelationship relationship;
    struct BatteryProfile profile;
    enum BatteryManagementMode mode;
    enum BatteryEstimatorMode estimator;
    bool publishEstimate;
    bool profileVerified;
    uint32_t diagnosticIntervalMs; /* 0: quiet; otherwise 1000..3600000, boot-time milliseconds. */
    const struct BatteryChargePolicyOps *policy; /* NULL selects the standard policy. */
    /* Product policies own this until stop. The standard policy uses manager-owned state. */
    void *policyContext;
    struct BatterySamplingConfig sampling;
};

struct BatteryManagementStatus {
    enum BatteryManagementMode mode;
    struct BatteryEstimate estimate;
    struct BatteryChargePlan requested;
    struct BatteryChargePlan applied;
    bool appliedKnown;
    int32_t applyError;
    uint64_t sampledAtMs;
};

struct BatteryPolicyCycle {
    const struct BatteryManagementConfig *config;
    const struct BatterySnapshot *sample; /* NULL on a failed or unavailable sample. */
    const struct BatterySnapshot *freshGauge;
    const struct BatteryInput *input;
    const struct BatteryChargerFeedback *feedback;
    const struct BatteryLimitRequest *request;
    uint64_t nowMs;
    bool actuatorFailed;
    struct BatteryChargerCapabilities capabilities;
};

/* Called under SAMPLE. evaluate computes a plan without touching the hardware.
 * The framework enforces required fields and ceilings on every enabled plan.
 * reset clears session state on start or charger removal. */
struct BatteryChargePolicyOps {
    const char *name; /* HCS selector for a product-provided policy. */
    uint32_t requiredFields;
    uint32_t requiredFeedback;
    int32_t (*validate)(const struct BatteryProfile *profile);
    void (*reset)(void *context);
    int32_t (*evaluate)(void *context, const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan);
    /* Optional. Reconcile a confirmed full charge after hardware readback.
     * Return true when gauge calibration requires resetting the SOC estimator. */
    bool (*afterApply)(void *context, const struct BatteryPolicyCycle *cycle,
        const struct BatteryManagementStatus *status, struct BatterySnapshot *sample, struct BatterySnapshot *freshGauge);
};

extern const struct BatteryChargePolicyOps g_batteryStandardPolicy;
extern const struct BatteryChargePolicyOps g_batteryMonitorPolicy;
extern const struct BatteryChargePolicyOps g_batteryHardwarePolicy;
int32_t BatteryManagementValidateConfig(const struct BatteryManagementConfig *config);
void BatteryPolicyEvaluate(const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan);

int32_t BatteryManagementStart(const struct BatteryManagementConfig *config, void *owner);
int32_t BatteryManagementStop(void *owner);
/* Registry lifecycle hooks. Caller holds SAMPLE. Stop before removing the callbacks. */
void BatteryExpansionChargerAttached(void);
void BatteryExpansionChargerRemoving(void);
void BatteryManagementPrepareSuspend(void);
int32_t BatteryManagementSetLimit(const struct BatteryLimitRequest *request); /* NULL withdraws. */
int32_t BatteryManagementUpdateHdiLimits(const struct BatteryHdiLimits *limits);
int32_t BatteryManagementGetStatus(struct BatteryManagementStatus *status);
struct BatteryDeviceSample;
/* Internal hook under SAMPLE. Only current, successful reads are passed in.
 * sampleError can report a failed role while snapshot holds other role data. */
bool BatteryManagementProcess(struct BatterySnapshot *snapshot, struct BatterySnapshot *freshGauge,
    const struct BatteryDeviceSample *freshCharger, int32_t sampleError, uint64_t nowMs);

#endif
