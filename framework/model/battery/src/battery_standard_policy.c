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

static void BatteryStandardReset(void *context)
{
    struct BatteryStandardPolicyContext *state = context;
    if (state != NULL) {
        memset(state, 0, sizeof(*state));
    }
}

static bool BatteryManagementConfirmFull(struct BatteryStandardPolicyContext *state,
    uint64_t sampledAt, const struct BatteryProfile *profile)
{
    /* A long confirmation window is valid if consecutive samples remain fresh. */
    if (!state->fullCandidate || sampledAt < state->lastFullSampleMs ||
        sampledAt - state->lastFullSampleMs > profile->sampleMaxAgeMs) {
        state->fullCandidate = true;
        state->fullCandidateAtMs = sampledAt;
    }
    state->lastFullSampleMs = sampledAt;
    return sampledAt - state->fullCandidateAtMs >= profile->fullConfirmMs;
}

static void BatteryManagementStopAtFull(struct BatteryStandardPolicyContext *state,
    const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan)
{
    const struct BatteryProfile *profile = &cycle->config->profile;
    const struct BatterySnapshot *sample = cycle->sample;
    const struct BatterySnapshot *freshGauge = cycle->freshGauge;
    const struct BatteryChargerFeedback *charger = cycle->feedback;

    if (profile->fullVoltageUv == 0) {
        return;
    }
    if (!plan->enable || plan->voltageUv != profile->voltageUv || cycle->actuatorFailed ||
        !(BatteryFeedbackFields(charger) & BATTERY_FEEDBACK_POWER_GOOD) || charger->inputPowerNotGood ||
        sample == NULL || freshGauge == NULL || !(sample->validMask & BATTERY_STATUS) ||
        (sample->status != HDF_BATTERY_STATUS_CHARGING && sample->status != HDF_BATTERY_STATUS_FULL) ||
        sample->voltageUv < (int32_t)profile->fullVoltageUv ||
        sample->currentUa < 0 || (uint32_t)sample->currentUa > profile->fullCurrentUa) {
        state->fullCandidate = false;
        return;
    }
    if (BatteryManagementConfirmFull(state, freshGauge->sampledAtMs, profile)) {
        state->controller.full = true;
        plan->state = BATTERY_CHARGE_FULL_WAIT;
        plan->enable = false;
    }
}

static bool BatteryManagementConfirmHardwareFull(struct BatteryStandardPolicyContext *state,
    const struct BatteryPolicyCycle *cycle, const struct BatteryManagementStatus *status)
{
    const struct BatteryChargePlan *plan = &status->requested;
    const struct BatteryProfile *profile = &cycle->config->profile;
    const struct BatterySnapshot *sample = cycle->sample;
    const struct BatterySnapshot *freshGauge = cycle->freshGauge;
    const struct BatteryChargerFeedback *charger = cycle->feedback;

    if (!(sample->validMask & BATTERY_STATUS) || sample->status != HDF_BATTERY_STATUS_FULL ||
        charger->stage != BATTERY_STAGE_DONE ||
        status->applied.terminationCurrentUa == 0 ||
        sample->voltageUv < (int32_t)(plan->voltageUv - profile->topOffMarginUv) ||
        sample->currentUa < 0 || (uint32_t)sample->currentUa > status->applied.terminationCurrentUa) {
        state->fullCandidate = false;
        return false;
    }
    return BatteryManagementConfirmFull(state, freshGauge->sampledAtMs, profile);
}

static bool BatteryStandardAfterApply(void *context, const struct BatteryPolicyCycle *cycle,
    const struct BatteryManagementStatus *status, struct BatterySnapshot *sample, struct BatterySnapshot *freshGauge)
{
    struct BatteryStandardPolicyContext *state = context;
    const struct BatteryManagementConfig *config = cycle->config;
    const struct BatteryChargePlan *plan = &status->requested;
    bool softwareFull = config->profile.fullVoltageUv != 0;
    bool fullApplied = plan->state == BATTERY_CHARGE_FULL_WAIT && status->appliedKnown &&
        status->applied.enable == !softwareFull && status->applyError == HDF_SUCCESS;
    int32_t ret;
    if (state == NULL) {
        return false;
    }

    if (plan->state == BATTERY_CHARGE_NO_INPUT || plan->reason == BATTERY_REASON_NO_BATTERY ||
        (plan->enable && plan->state != BATTERY_CHARGE_FULL_WAIT) ||
        !BatteryDeviceManagerContains(BATTERY_GAUGE)) {
        state->fullCalibrated = false;
    }
    if (softwareFull && config->mode == BATTERY_MANAGEMENT_CONTROL && sample != NULL && fullApplied) {
        sample->status = HDF_BATTERY_STATUS_FULL;
        sample->validMask |= BATTERY_STATUS;
    }
    if (config->mode != BATTERY_MANAGEMENT_CONTROL || config->estimator != BATTERY_ESTIMATOR_GAUGE ||
        state->fullCalibrated || sample == NULL || freshGauge == NULL ||
        !(sample->validMask & BATTERY_CAPACITY) || !fullApplied || plan->voltageUv != config->profile.voltageUv) {
        if (!softwareFull) {
            state->fullCandidate = false;
        }
        return false;
    }
    if (!softwareFull && !BatteryManagementConfirmHardwareFull(state, cycle, status)) {
        return false;
    }

    ret = BatteryDeviceManagerCalibrateFull();
    state->fullCalibrated = ret == HDF_SUCCESS || ret == HDF_ERR_NOT_SUPPORT;
    if (ret == HDF_SUCCESS) {
        freshGauge->capacityPercent = 100;
        sample->capacityPercent = 100;
        if (sample->validMask & BATTERY_REMAINING_CAPACITY) {
            freshGauge->remainingCapacityUah = freshGauge->fullCapacityUah;
            sample->remainingCapacityUah = sample->fullCapacityUah;
        }
        return true;
    }
    return false;
}

static int32_t BatteryStandardEvaluate(void *context, const struct BatteryPolicyCycle *cycle,
    struct BatteryChargePlan *plan)
{
    struct BatteryStandardPolicyContext *state = context;
    int32_t ret;
    if (state == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryChargeEvaluate(&state->controller, &cycle->config->profile, cycle->sample,
        cycle->input, cycle->feedback, cycle->request, cycle->nowMs, plan);
    if (ret == HDF_SUCCESS) {
        BatteryManagementStopAtFull(state, cycle, plan);
    }
    return ret;
}

const struct BatteryChargePolicyOps g_batteryStandardPolicy = {
    .name = "standard",
    .requiredFields = BATTERY_VOLTAGE | BATTERY_CURRENT | BATTERY_PRESENT,
    .requiredFeedback = BATTERY_FEEDBACK_STAGE,
    .validate = BatteryStandardProfileValidate,
    .reset = BatteryStandardReset,
    .evaluate = BatteryStandardEvaluate,
    .afterApply = BatteryStandardAfterApply,
};
