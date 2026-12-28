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
#include "battery_device_manager.h"
#include "hdf_battery_manager.h"
#include "battery_platform.h"
#include "hdf_log.h"

#define HDF_LOG_TAG battery_management

static bool BatteryAppliedWithinPlan(const struct BatteryChargePlan *actual, const struct BatteryChargePlan *plan,
    uint32_t programmableLimits)
{
    if (!plan->enable) {
        return !actual->enable;
    }
    return actual->enable && actual->chargeCurrentUa != 0 && actual->chargeCurrentUa <= plan->chargeCurrentUa &&
        actual->inputCurrentUa != 0 && actual->inputCurrentUa <= plan->inputCurrentUa &&
        actual->voltageUv != 0 && actual->voltageUv <= plan->voltageUv &&
        (!(programmableLimits & BATTERY_LIMIT_PRECHARGE_CURRENT) ||
        (actual->prechargeCurrentUa != 0 && actual->prechargeCurrentUa <= plan->prechargeCurrentUa)) &&
        (!(programmableLimits & BATTERY_LIMIT_TERMINATION_CURRENT) ||
        (actual->terminationCurrentUa != 0 && actual->terminationCurrentUa <= plan->terminationCurrentUa)) &&
        (!(programmableLimits & BATTERY_LIMIT_RECHARGE_DROP) ||
        (actual->rechargeDropUv != 0 && actual->rechargeDropUv < actual->voltageUv &&
        plan->rechargeDropUv < plan->voltageUv &&
        actual->voltageUv - actual->rechargeDropUv <= plan->voltageUv - plan->rechargeDropUv));
}

static int32_t BatteryManagementApplyPlan(const struct BatteryChargePlan *plan, struct BatteryChargePlan *applied)
{
    uint32_t programmableLimits = 0;
    bool switchOnly = false;
    int32_t ret = BatteryDeviceManagerApplyChargePlan(plan, applied, &programmableLimits, &switchOnly);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (switchOnly) {
        return applied->enable == plan->enable ? HDF_SUCCESS : HDF_ERR_IO;
    }
    /* Policies requesting only the base limits leave the other hardware settings autonomous. */
    if (plan->prechargeCurrentUa == 0) {
        programmableLimits &= ~BATTERY_LIMIT_PRECHARGE_CURRENT;
    }
    if (plan->terminationCurrentUa == 0) {
        programmableLimits &= ~BATTERY_LIMIT_TERMINATION_CURRENT;
    }
    if (plan->rechargeDropUv == 0) {
        programmableLimits &= ~BATTERY_LIMIT_RECHARGE_DROP;
    }
    if (!BatteryAppliedWithinPlan(applied, plan, programmableLimits)) {
        return HDF_ERR_IO;
    }
    if (!(programmableLimits & BATTERY_LIMIT_PRECHARGE_CURRENT)) {
        applied->prechargeCurrentUa = 0;
    }
    if (!(programmableLimits & BATTERY_LIMIT_TERMINATION_CURRENT)) {
        applied->terminationCurrentUa = 0;
    }
    if (!(programmableLimits & BATTERY_LIMIT_RECHARGE_DROP)) {
        applied->rechargeDropUv = 0;
    }
    return HDF_SUCCESS;
}

static int32_t BatteryManagementDisable(struct BatteryManagementContext *ctx)
{
    struct BatteryChargePlan stop = {.state = BATTERY_CHARGE_INHIBITED, .reason = BATTERY_REASON_ACTUATOR};
    struct BatteryChargePlan applied = {0};
    int32_t ret = BatteryManagementApplyPlan(&stop, &applied);
    ctx->status.appliedKnown = ret == HDF_SUCCESS;
    if (ret == HDF_SUCCESS) {
        ctx->status.applied = applied;
    }
    return ret;
}

int32_t BatteryManagementStart(const struct BatteryManagementConfig *config, void *owner)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    int32_t ret = HDF_SUCCESS;
    if (owner == NULL || BatteryManagementValidateConfig(config) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (ctx->owner != NULL || ctx->stopPending) {
        ret = HDF_ERR_DEVICE_BUSY;
    } else {
        ret = BatteryDeviceManagerBind(&config->relationship);
    }
    if (ret == HDF_SUCCESS) {
        memset(ctx, 0, sizeof(*ctx));
        ctx->owner = owner;
        ctx->config = *config;
        BatterySchedulerReset(BatteryGetSchedulerContext());
        if (ctx->config.profile.fullConfirmMs == 0) {
            ctx->config.profile.fullConfirmMs = BATTERY_DEFAULT_FULL_CONFIRM_MS;
        }
        if (config->policy == NULL || config->policy == &g_batteryStandardPolicy) {
            ctx->config.policy = &g_batteryStandardPolicy;
            ctx->config.policyContext = &ctx->standard;
        }
        BatteryEstimatorReset(&ctx->estimator);
        if (ctx->config.policy->reset != NULL) {
            ctx->config.policy->reset(ctx->config.policyContext);
        }
        ctx->status.mode = config->mode;
        ctx->status.requested.state = BATTERY_CHARGE_WAIT_READY;
        ctx->status.requested.reason = BATTERY_REASON_DATA;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (ret == HDF_SUCCESS) {
        HDF_LOGE("HdfBatteryObserve started mode=%{public}u estimator=%{public}u capacity_mah=%{public}u "
            "ocv_points=%{public}u publish=%{public}u log_ms=%{public}u", config->mode, config->estimator,
            config->profile.designCapacityMah, config->profile.ocvCount, config->publishEstimate,
            config->diagnosticIntervalMs);
        BatteryChanged();
    }
    return ret;
}

int32_t BatteryManagementStop(void *owner)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    int32_t ret = HDF_SUCCESS;
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (owner == NULL || owner != ctx->owner) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_INVALID_OBJECT;
    }
    if (ctx->config.mode == BATTERY_MANAGEMENT_CONTROL &&
        (ctx->actuatorUsed || BatteryDeviceManagerCanApplyChargePlan())) {
        ret = BatteryManagementDisable(ctx);
    }
    BatteryDeviceManagerUnbind();
    /* The owner may free its policy context now. Only the outstanding
     * stop belongs to the registered actuator beyond this session. */
    memset(ctx, 0, sizeof(*ctx));
    ctx->stopPending = ret != HDF_SUCCESS;
    ctx->status.requested.state = BATTERY_CHARGE_WAIT_READY;
    ctx->status.requested.reason = BATTERY_REASON_DATA;
    BatterySchedulerReset(BatteryGetSchedulerContext());
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatteryChanged();
    return ret;
}

void BatteryExpansionChargerAttached(void)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    ctx->actuatorFailed = false;
}

void BatteryExpansionChargerRemoving(void)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    if ((ctx->stopPending ||
        (ctx->owner != NULL && ctx->config.mode == BATTERY_MANAGEMENT_CONTROL)) &&
        BatteryDeviceManagerCanApplyChargePlan()) {
        int32_t ret = BatteryManagementDisable(ctx);
        if (ret != HDF_SUCCESS) {
            HDF_LOGE("Failed to stop charger before removal ret=%{public}d", ret);
        }
    }
    ctx->stopPending = false;
    ctx->actuatorUsed = false;
    ctx->status.appliedKnown = false;
    if (ctx->owner != NULL && ctx->config.policy->reset != NULL) {
        ctx->config.policy->reset(ctx->config.policyContext);
    }
}

/* Called under SAMPLE, before device suspend callbacks disable bus access. */
void BatteryManagementPrepareSuspend(void)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    struct BatteryManagementStatus *status = &ctx->status;
    uint64_t now = BatteryPlatformNowMs();
    int32_t ret;
    if (ctx->stopPending) {
        ctx->stopPending = BatteryManagementDisable(ctx) != HDF_SUCCESS;
        return;
    }
    if (ctx->owner == NULL || ctx->config.mode != BATTERY_MANAGEMENT_CONTROL ||
        !BatteryDeviceManagerCanApplyChargePlan()) {
        return;
    }
    /* Keep the normal charging path only with a recent, confirmed plan. */
    if (!ctx->requestPending && status->appliedKnown && !ctx->actuatorFailed &&
        status->sampledAtMs <= now && now - status->sampledAtMs <= ctx->config.profile.sampleMaxAgeMs) {
        return;
    }
    ret = BatteryManagementDisable(ctx);
    if (ret != HDF_SUCCESS) {
        status->applyError = ret;
        ctx->actuatorFailed = true;
        HDF_LOGE("Failed to stop charger before suspend ret=%{public}d", status->applyError);
    }
}

int32_t BatteryManagementSetLimit(const struct BatteryLimitRequest *request)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    int32_t ret = HDF_SUCCESS;
    if (request != NULL && (request->chargeCurrentUa > HDF_BATTERY_MAX_CURRENT_UA ||
        request->inputCurrentUa > HDF_BATTERY_MAX_CURRENT_UA || (request->voltageUv != 0 &&
        (request->voltageUv < 2000000 || request->voltageUv > HDF_BATTERY_MAX_VOLTAGE_UV)))) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (ctx->owner == NULL || ctx->config.policy == &g_batteryMonitorPolicy) {
        ret = HDF_ERR_NOT_SUPPORT;
    } else if (request == NULL) {
        memset(&ctx->request, 0, sizeof(ctx->request));
    } else {
        ctx->request = *request;
    }
    if (ret == HDF_SUCCESS) {
        ctx->requestPending = true;
    }
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    if (ret == HDF_SUCCESS) {
        BatterySystemChanged(BATTERY_EVENT_LIMIT_CHANGED);
    }
    return ret;
}

int32_t BatteryManagementUpdateHdiLimits(const struct BatteryHdiLimits *limits)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    int i;
    if (!BatteryHdiLimitsValid(limits)) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    if (ctx->owner == NULL || ctx->config.mode != BATTERY_MANAGEMENT_CONTROL) {
        BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
        return HDF_ERR_NOT_SUPPORT;
    }
    /* Thermal sends changed fields only, often in separate current and voltage calls. */
    for (i = 0; i < HDF_BATTERY_LIMIT_CHANNELS; ++i) {
        const struct BatteryChannelLimit *update = &limits->channel[i];
        struct BatteryChannelLimit *saved = &ctx->hdiLimits.channel[i];
        saved->fields |= update->fields;
        if (update->fields & HDF_BATTERY_LIMIT_CURRENT) {
            saved->chargeCurrentUa = update->chargeCurrentUa;
        }
        if (update->fields & HDF_BATTERY_LIMIT_VOLTAGE) {
            saved->voltageUv = update->voltageUv;
        }
    }
    ctx->requestPending = true;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    BatterySystemChanged(BATTERY_EVENT_LIMIT_CHANGED);
    return HDF_SUCCESS;
}

static struct BatteryLimitRequest BatteryCombinedLimits(const struct BatteryManagementContext *ctx)
{
    struct BatteryLimitRequest request = ctx->request;
    int i;
    /* A single charger must satisfy every active ceiling, including command 19. */
    for (i = 0; i < HDF_BATTERY_LIMIT_CHANNELS; ++i) {
        const struct BatteryChannelLimit *limit = &ctx->hdiLimits.channel[i];
        if (limit->chargeCurrentUa && (!request.chargeCurrentUa || limit->chargeCurrentUa < request.chargeCurrentUa)) {
            request.chargeCurrentUa = limit->chargeCurrentUa;
        }
        if (limit->voltageUv && (!request.voltageUv || limit->voltageUv < request.voltageUv)) {
            request.voltageUv = limit->voltageUv;
        }
    }
    return request;
}

int32_t BatteryManagementGetStatus(struct BatteryManagementStatus *status)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    if (status == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlatformLock(BATTERY_LOCK_SAMPLE);
    *status = ctx->status;
    BatteryPlatformUnlock(BATTERY_LOCK_SAMPLE);
    return HDF_SUCCESS;
}

static void BatteryManagementExecute(struct BatteryManagementContext *ctx)
{
    struct BatteryManagementStatus *s = &ctx->status;
    struct BatteryChargePlan applied = {0};
    int32_t ret;
    if (ctx->config.mode == BATTERY_MANAGEMENT_OBSERVE) {
        return;
    }
    if (!BatteryDeviceManagerCanApplyChargePlan()) {
        s->appliedKnown = false;
        s->applyError = HDF_ERR_NOT_SUPPORT;
        return;
    }
    if (ctx->actuatorFailed) {
        memset(&s->requested, 0, sizeof(s->requested));
        s->requested.state = BATTERY_CHARGE_INHIBITED;
        s->requested.reason = BATTERY_REASON_ACTUATOR;
    }
    ctx->actuatorUsed = true;
    ctx->requestPending = false;
    ret = BatteryManagementApplyPlan(&s->requested, &applied);
    if (!ctx->actuatorFailed || ret != HDF_SUCCESS) {
        s->applyError = ret;
    }
    s->appliedKnown = ret == HDF_SUCCESS;
    if (ret == HDF_SUCCESS) {
        s->applied = applied;
    } else {
        ctx->actuatorFailed = true;
        (void)BatteryManagementDisable(ctx);
        memset(&s->requested, 0, sizeof(s->requested));
        s->requested.state = BATTERY_CHARGE_INHIBITED;
        s->requested.reason = BATTERY_REASON_ACTUATOR;
    }
}

static bool BatteryManagementPlanSame(const struct BatteryChargePlan *a, const struct BatteryChargePlan *b)
{
    return a->state == b->state && a->reason == b->reason && a->enable == b->enable &&
        a->chargeCurrentUa == b->chargeCurrentUa && a->inputCurrentUa == b->inputCurrentUa &&
        a->voltageUv == b->voltageUv && a->prechargeCurrentUa == b->prechargeCurrentUa &&
        a->terminationCurrentUa == b->terminationCurrentUa && a->rechargeDropUv == b->rechargeDropUv;
}

static void BatteryManagementLog(struct BatteryManagementContext *ctx, const struct BatterySnapshot *sample,
    int32_t error, uint64_t now)
{
    const struct BatteryManagementStatus *status = &ctx->status;
    const struct BatterySnapshot unavailable = {0};
    uint32_t interval = ctx->config.diagnosticIntervalMs;
    if (interval == 0 || (ctx->diagnosticIssued && now >= ctx->diagnosticAtMs &&
        now - ctx->diagnosticAtMs < interval)) {
        return;
    }
    if (sample == NULL) {
        sample = &unavailable;
    }
    ctx->diagnosticAtMs = now;
    ctx->diagnosticIssued = true;
    /* Keep each format small for KHDF's 256-byte format conversion buffer.
     * Values with absent mask bits are unavailable, even if printed as zero. */
    HDF_LOGE("HdfBatteryObserve soc t=%{public}llu err=%{public}d mask=0x%{public}x "
        "fg_pct=%{public}d soc_pm=%{public}d disp_pct=%{public}d valid=%{public}u gap=%{public}u",
        (unsigned long long)now, error, sample->validMask, sample->capacityPercent,
        status->estimate.socPermille, status->estimate.displayPercent,
        status->estimate.valid, status->estimate.unknownInterval);
    HDF_LOGE("HdfBatteryObserve data t=%{public}llu vbat_uv=%{public}d ibat_ua=%{public}d "
        "temp_dc=%{public}d present=%{public}d plug=%{public}d chg_status=%{public}d",
        (unsigned long long)now, sample->voltageUv, sample->currentUa, sample->temperatureDeciC,
        sample->present, sample->plugged, sample->status);
    HDF_LOGE("HdfBatteryObserve plan t=%{public}llu mode=%{public}u state=%{public}u reason=%{public}u "
        "enable=%{public}u applied=%{public}u apply_err=%{public}d",
        (unsigned long long)now, status->mode, status->requested.state, status->requested.reason,
        status->requested.enable, status->appliedKnown, status->applyError);
    /* Some builds compile information logs out. */
    (void)sample;
    (void)status;
    (void)error;
}

bool BatteryManagementProcess(struct BatterySnapshot *snapshot, struct BatterySnapshot *freshGauge,
    const struct BatteryDeviceSample *freshCharger, int32_t sampleError, uint64_t now)
{
    struct BatteryManagementContext *ctx = BatteryGetManagementContext();
    struct BatteryInput input = {0};
    struct BatteryChargerFeedback charger = {0};
    bool alarm = (BatteryGetSchedulerContext()->events.cycleEvents &
        (BATTERY_EVENT_FAULT | BATTERY_EVENT_TEMPERATURE_ALARM)) != 0;
    struct BatterySnapshot *sample = snapshot->validMask != 0 ? snapshot : NULL;
    struct BatterySnapshot *controlSample = sampleError == HDF_SUCCESS && !alarm ? sample : NULL;
    struct BatteryManagementStatus *status = &ctx->status;
    struct BatteryManagementStatus previous = *status;
    struct BatteryLimitRequest request = BatteryCombinedLimits(ctx);
    struct BatteryPolicyCycle cycle = {
        .config = &ctx->config, .sample = controlSample, .freshGauge = freshGauge,
        .input = &input, .feedback = &charger, .request = &request, .nowMs = now,
    };
    if (ctx->stopPending) {
        ctx->stopPending = BatteryManagementDisable(ctx) != HDF_SUCCESS;
        return !ctx->stopPending;
    }
    if (ctx->config.policy == NULL) {
        ctx->config.policy = &g_batteryMonitorPolicy;
        ctx->config.mode = BATTERY_MANAGEMENT_OBSERVE;
        ctx->config.estimator = BATTERY_ESTIMATOR_GAUGE;
        ctx->config.profile.sampleMaxAgeMs = BATTERY_MAX_SAMPLE_AGE_MS;
    }
    if (freshCharger != NULL) {
        input = freshCharger->input;
        charger = freshCharger->feedback;
        cycle.capabilities = BatteryDeviceManagerChargerCapabilities();
        /* Snapshot-only sources may report attachment, never an input budget. */
        if (!input.onlineKnown && !BatteryDeviceManagerHasChargerOps() && (snapshot->validMask & BATTERY_PLUG)) {
            input.onlineKnown = true;
            input.online = snapshot->plugged != HDF_BATTERY_PLUG_NONE;
            input.sampledAtMs = freshCharger->sampledAtMs;
        }
    }
    if (input.onlineKnown && !input.online && input.sampledAtMs <= now &&
        now - input.sampledAtMs <= ctx->config.profile.sampleMaxAgeMs) {
        ctx->actuatorFailed = false;
    }
    cycle.actuatorFailed = ctx->actuatorFailed;
    BatteryPolicyEvaluate(&cycle, &status->requested);
    /* Preserve a transient alarm for this cycle without declaring a new
     * hardware feedback capability on devices that lack a fault register. */
    if (alarm) {
        status->requested = (struct BatteryChargePlan){
            .state = BATTERY_CHARGE_INHIBITED, .reason = BATTERY_REASON_FAULT,
        };
    }
    status->sampledAtMs = now;
    BatteryManagementExecute(ctx);
    if (cycle.config->mode == BATTERY_MANAGEMENT_CONTROL && cycle.config->policy->afterApply != NULL &&
        cycle.config->policy->afterApply(cycle.config->policyContext, &cycle, status, controlSample, freshGauge)) {
        BatteryEstimatorReset(&ctx->estimator);
    }
    (void)BatteryEstimatorUpdate(&ctx->estimator, &ctx->config.profile,
        ctx->config.estimator, sample, now);
    status->estimate = ctx->estimator.result;
    BatteryManagementLog(ctx, sample, sampleError, now);
    if (sample != NULL && ctx->config.publishEstimate) {
        snapshot->validMask &= ~BATTERY_CAPACITY;
        if (status->estimate.valid) {
            snapshot->validMask |= BATTERY_CAPACITY;
            snapshot->capacityPercent = status->estimate.displayPercent;
        }
    }
    return !BatteryManagementPlanSame(&previous.requested, &status->requested) ||
        !BatteryManagementPlanSame(&previous.applied, &status->applied) ||
        previous.estimate.valid != status->estimate.valid ||
        previous.estimate.socPermille != status->estimate.socPermille ||
        previous.estimate.displayPercent != status->estimate.displayPercent ||
        previous.estimate.source != status->estimate.source ||
        previous.estimate.unknownInterval != status->estimate.unknownInterval ||
        previous.applyError != status->applyError || previous.appliedKnown != status->appliedKnown;
}
