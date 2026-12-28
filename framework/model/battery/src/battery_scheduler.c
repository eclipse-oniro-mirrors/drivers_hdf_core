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

#include "battery_manager_context.h"
#include "battery_platform.h"
#include "hdf_battery_manager.h"
#include "battery_device_manager.h"

static const struct BatteryRetryConfig DEFAULT_RETRY = {
    .prepareRetryMs = 1000, .maxPrepareRetryMs = 30000,
    .errorRetryMs = 500, .maxErrorRetryMs = 8000,
};

static int32_t FixedEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    (void)context;
    plan->intervalMs = input->defaultIntervalMs;
    return HDF_SUCCESS;
}

const struct BatterySamplingPolicyOps g_batteryFixedSamplingPolicy = {
    .name = "fixed",
    .evaluate = FixedEvaluate,
};

/* HCS may load before the product driver. Never store the driver's pointer
 * in a parsed config that could outlive its registration. */
static int32_t CustomEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    struct BatterySchedulerContext *scheduler = context;
    const struct BatterySamplingPolicyOps *ops = scheduler->customOps;
    if (ops == NULL) {
        return HDF_ERR_NOT_SUPPORT;
    }
    if (!scheduler->customInitialized) {
        if (ops->validate != NULL && ops->validate(input->config) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
        if (ops->reset != NULL) {
            ops->reset(scheduler->customContext);
        }
        scheduler->customInitialized = true;
    }
    return ops->evaluate(scheduler->customContext, input, plan);
}

const struct BatterySamplingPolicyOps g_batteryCustomSamplingPolicy = {
    .name = "custom",
    .evaluate = CustomEvaluate,
};

int32_t BatteryRegisterCustomSamplingPolicy(const struct BatterySamplingPolicyOps *ops, void *context)
{
    struct BatterySchedulerContext *scheduler = BatteryGetSchedulerContext();
    if (ops == NULL || ops->evaluate == NULL || ops == &g_batteryCustomSamplingPolicy ||
        ops == &g_batteryAdaptiveSamplingPolicy || ops == &g_batteryFixedSamplingPolicy) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (scheduler->customOps != NULL) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_DEVICE_BUSY;
    }
    scheduler->customOps = ops;
    scheduler->customContext = context;
    scheduler->customInitialized = false;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatteryChanged();
    return HDF_SUCCESS;
}

int32_t BatteryUnregisterCustomSamplingPolicy(const struct BatterySamplingPolicyOps *ops, void *context)
{
    struct BatterySchedulerContext *scheduler = BatteryGetSchedulerContext();
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (ops == NULL || scheduler->customOps != ops || scheduler->customContext != context) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_INVALID_OBJECT;
    }
    scheduler->customOps = NULL;
    scheduler->customContext = NULL;
    scheduler->customInitialized = false;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatteryChanged();
    return HDF_SUCCESS;
}

static bool ValidInterval(uint32_t intervalMs)
{
    return intervalMs >= BATTERY_MIN_INTERVAL_MS && intervalMs <= BATTERY_MAX_INTERVAL_MS;
}

void BatterySamplingDefaults(struct BatterySamplingConfig *config)
{
    if (config == NULL) {
        return;
    }
    *config = (struct BatterySamplingConfig){
        .defaultIntervalMs = BATTERY_SAMPLE_INTERVAL_MS,
        .policy = &g_batteryFixedSamplingPolicy,
        .adaptive = {
            .prechargeIntervalMs = 1000, .chargingIntervalMs = 2000, .topOffIntervalMs = 1000,
            .fullIntervalMs = 5000, .dischargingIntervalMs = 5000, .absentIntervalMs = 5000,
            .lowCapacityIntervalMs = 2000, .criticalCapacityIntervalMs = 1000,
            .lowCapacityPercent = 15, .criticalCapacityPercent = 5, .capacityHysteresisPercent = 3,
        },
        .retry = DEFAULT_RETRY,
        .events = g_batteryDefaultEvents,
    };
}

int32_t BatterySamplingValidate(const struct BatterySamplingConfig *config)
{
    const struct BatteryRetryConfig *retry;
    if (config == NULL || !ValidInterval(config->defaultIntervalMs) ||
        !BatteryEventConfigValid(&config->events) ||
        config->policy == NULL || config->policy->evaluate == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    retry = &config->retry;
    /* Older C callers leave the whole retry group zero. */
    if ((retry->prepareRetryMs || retry->maxPrepareRetryMs || retry->errorRetryMs || retry->maxErrorRetryMs) &&
        (retry->prepareRetryMs < BATTERY_MIN_INTERVAL_MS || retry->prepareRetryMs > retry->maxPrepareRetryMs ||
        retry->maxPrepareRetryMs > 60000 || retry->errorRetryMs < BATTERY_MIN_INTERVAL_MS ||
        retry->errorRetryMs > retry->maxErrorRetryMs || retry->maxErrorRetryMs > BATTERY_MAX_INTERVAL_MS)) {
        return HDF_ERR_INVALID_PARAM;
    }
    return config->policy->validate == NULL ? HDF_SUCCESS : config->policy->validate(config);
}

void BatterySchedulerReset(struct BatterySchedulerContext *scheduler)
{
    scheduler->normalAtMs = 0;
    scheduler->customInitialized = false;
    memset(&scheduler->adaptive, 0, sizeof(scheduler->adaptive));
    memset(scheduler->devices, 0, sizeof(scheduler->devices));
}

const struct BatterySamplingConfig *BatterySchedulerConfig(const struct BatteryManagerContext *manager)
{
    return manager->scheduler.owner != NULL ? &manager->scheduler.config : &manager->management.config.sampling;
}

int32_t BatterySamplingStart(const struct BatterySamplingConfig *config, void *owner)
{
    struct BatterySchedulerContext *scheduler = BatteryGetSchedulerContext();
    if (owner == NULL || BatterySamplingValidate(config) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (scheduler->owner != NULL) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_DEVICE_BUSY;
    }
    BatterySchedulerReset(scheduler);
    scheduler->owner = owner;
    scheduler->config = *config;
    if (config->policy->reset != NULL) {
        config->policy->reset(config->policyContext);
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatteryChanged();
    return HDF_SUCCESS;
}

int32_t BatterySamplingStop(void *owner)
{
    struct BatterySchedulerContext *scheduler = BatteryGetSchedulerContext();
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (owner == NULL || scheduler->owner != owner) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_INVALID_OBJECT;
    }
    BatterySchedulerReset(scheduler);
    scheduler->owner = NULL;
    memset(&scheduler->config, 0, sizeof(scheduler->config));
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatteryChanged();
    return HDF_SUCCESS;
}

static uint32_t LimitDelay(uint32_t delay, uint32_t limit)
{
    return delay < limit ? delay : limit;
}

void BatterySchedulerRecord(struct BatteryManagerContext *manager, enum BatteryRole role,
    int32_t error, bool preparing, uint64_t nowMs)
{
    struct BatteryDeviceSchedule *device = &manager->scheduler.devices[role];
    const struct BatteryRetryConfig *retry = &BatterySchedulerConfig(manager)->retry;
    uint32_t base, maximum;
    if (error == HDF_SUCCESS || !BatteryDeviceManagerNeedsWork(role)) {
        memset(device, 0, sizeof(*device));
        return;
    }
    if (!retry->prepareRetryMs) {
        retry = &DEFAULT_RETRY;
    }
    base = preparing ? retry->prepareRetryMs : retry->errorRetryMs;
    maximum = preparing ? retry->maxPrepareRetryMs : retry->maxErrorRetryMs;
    device->retryDelayMs = device->retryDelayMs && device->preparing == preparing ?
        LimitDelay(device->retryDelayMs * 2, maximum) : base;
    device->preparing = preparing;
    device->retryAtMs = nowMs + device->retryDelayMs;
}

/* Leave room for dispatch and I/O inside the shortest freshness window. */
static uint32_t FreshnessDelay(const struct BatteryManagementContext *management)
{
    const struct BatteryProfile *profile = &management->config.profile;
    uint32_t windowMs = BATTERY_MAX_SAMPLE_AGE_MS;
    if (management->owner != NULL) {
        windowMs = LimitDelay(windowMs, profile->sampleMaxAgeMs);
        if (management->config.estimator == BATTERY_ESTIMATOR_SIMPLE) {
            windowMs = LimitDelay(windowMs, profile->integrationMaxGapMs);
        }
    }
    return windowMs * 4U / 5U;
}

static uint32_t BeforeDeadline(uint32_t delay, uint64_t now, uint64_t start, uint32_t duration)
{
    if (now < start || now - start >= duration) {
        return 1;
    }
    return LimitDelay(delay, duration - (uint32_t)(now - start));
}

static uint32_t StandardDelay(const struct BatteryManagementContext *management, uint64_t now, uint32_t delay)
{
    const struct BatteryStandardPolicyContext *standard = &management->standard;
    const struct BatteryChargeController *controller = &standard->controller;
    const struct BatteryProfile *p = &management->config.profile;
    const struct BatteryChargePlan *plan = &management->status.requested;
    if (standard->fullCandidate && !standard->fullCalibrated && now >= standard->fullCandidateAtMs &&
        now - standard->fullCandidateAtMs < p->fullConfirmMs) {
        delay = BeforeDeadline(delay, now, standard->fullCandidateAtMs, p->fullConfirmMs);
    }
    if (!plan->enable || plan->state == BATTERY_CHARGE_FULL_WAIT) {
        return delay;
    }
    if (controller->chargingSession) {
        delay = BeforeDeadline(delay, now, controller->chargeSinceMs, p->chargeTimeoutMs);
    }
    if (controller->precharging) {
        delay = BeforeDeadline(delay, now, controller->prechargeSinceMs, p->prechargeTimeoutMs);
    }
    if (controller->approachingFull && !controller->topOff) {
        delay = BeforeDeadline(delay, now, controller->topOffSinceMs, p->topOffHoldMs);
    }
    return delay;
}

/* The sampling worker holds SAMPLE through publication and planning. */
static uint32_t NormalDelay(struct BatteryManagerContext *manager, uint64_t nowMs)
{
    const struct BatteryManagementContext *management = &manager->management;
    const struct BatterySnapshot *snapshot = &manager->snapshot.published;
    const struct BatterySamplingConfig *config = BatterySchedulerConfig(manager);
    const struct BatterySamplingPolicyOps *policy = config->policy != NULL ? config->policy : &g_batteryFixedSamplingPolicy;
    void *context = policy == &g_batteryAdaptiveSamplingPolicy ? &manager->scheduler.adaptive : config->policyContext;
    uint32_t interval = config->defaultIntervalMs;
    struct BatterySamplingInput input = {
        .snapshot = snapshot, .nowMs = nowMs,
        .management = &management->status, .config = config,
        .pendingEvents = manager->scheduler.events.cycleEvents,
        .eventSourceMask = manager->scheduler.events.cycleSources,
        .defaultIntervalMs = ValidInterval(interval) ? interval : BATTERY_SAMPLE_INTERVAL_MS,
    };
    struct BatterySamplingPlan plan = {0};
    uint32_t limit = FreshnessDelay(management);
    uint64_t elapsed = snapshot->validMask && nowMs >= snapshot->sampledAtMs ? nowMs - snapshot->sampledAtMs : 0;
    if (policy == &g_batteryCustomSamplingPolicy) {
        context = &manager->scheduler;
    }
    if (policy->evaluate(context, &input, &plan) != HDF_SUCCESS ||
        !ValidInterval(plan.intervalMs)) {
        plan.intervalMs = input.defaultIntervalMs;
    }
    if (management->config.policy == &g_batteryStandardPolicy) {
        plan.intervalMs = StandardDelay(management, nowMs, plan.intervalMs);
    }
    if (elapsed + BATTERY_MIN_INTERVAL_MS >= limit) {
        return LimitDelay(plan.intervalMs, BATTERY_MIN_INTERVAL_MS);
    }
    return LimitDelay(plan.intervalMs, limit - (uint32_t)elapsed);
}

/* Retry deadlines belong to individual slots. A retry must not push back
 * the normal cycle, and a missing provider has no sample TTL to maintain. */
uint32_t BatterySchedulerNextDelayMs(struct BatteryManagerContext *manager, uint64_t nowMs, bool normalCycle)
{
    struct BatterySchedulerContext *scheduler = &manager->scheduler;
    const struct BatteryManagementContext *m = &manager->management;
    uint64_t next = 0;
    bool normal = false;
    int role;
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        uint64_t retryAt = scheduler->devices[role].retryAtMs;
        if (!BatteryDeviceManagerNeedsWork(role)) {
            continue;
        }
        if (!retryAt) {
            normal = true;
        } else if (!next || retryAt < next) {
            next = retryAt;
        }
    }
    if (!normal) {
        scheduler->normalAtMs = 0;
    } else {
        if (normalCycle || !scheduler->normalAtMs) {
            scheduler->normalAtMs = nowMs + NormalDelay(manager, nowMs);
        }
        if (!next || scheduler->normalAtMs < next) {
            next = scheduler->normalAtMs;
        }
    }
    if (m->stopPending || (m->actuatorUsed && m->actuatorFailed && !m->status.appliedKnown)) {
        uint64_t stopAt = nowMs + DEFAULT_RETRY.errorRetryMs;
        if (!next || stopAt < next) {
            next = stopAt;
        }
    }
    if (scheduler->events.recheckMs && (!next || scheduler->events.recheckMs < next)) {
        next = scheduler->events.recheckMs;
    }
    scheduler->nextWorkAtMs = next;
    if (!next) {
        return 0;
    }
    return next <= nowMs ? 1 : (uint32_t)(next - nowMs);
}
