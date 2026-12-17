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

#include "hdf_battery_management.h"

static uint32_t LimitTo(uint32_t value, uint32_t ceiling)
{
    return ceiling && ceiling < value ? ceiling : value;
}

static int32_t HardwareValidate(const struct BatteryProfile *profile)
{
    return profile->maxInputVoltageUv != 0 ? HDF_SUCCESS : HDF_ERR_INVALID_PARAM;
}

static int32_t HardwareEvaluate(void *context, const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan)
{
    (void)context;
    plan->enable = true;
    plan->state = BATTERY_CHARGE_NORMAL;
    if (!cycle->capabilities.autonomousCharging) {
        plan->enable = false;
        plan->state = BATTERY_CHARGE_WAIT_READY;
        plan->reason = BATTERY_REASON_LIMIT_UNSUPPORTED;
    } else if (cycle->input->voltageUv > cycle->config->profile.maxInputVoltageUv) {
        plan->enable = false;
        plan->state = BATTERY_CHARGE_INHIBITED;
        plan->reason = BATTERY_REASON_INPUT;
    }
    return HDF_SUCCESS;
}

const struct BatteryChargePolicyOps g_batteryHardwarePolicy = {
    .name = "hardware",
    .evaluate = HardwareEvaluate,
    .validate = HardwareValidate,
};

/* Management without an authorized charging profile can still report SOC
 * and presence, even before either device has registered. */
static int32_t MonitorEvaluate(void *context, const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan)
{
    (void)context;
    memset(plan, 0, sizeof(*plan));
    plan->state = BATTERY_CHARGE_WAIT_READY;
    plan->reason = BATTERY_REASON_DATA;
    if (cycle->sample != NULL && (cycle->sample->validMask & BATTERY_PRESENT) && !cycle->sample->present) {
        plan->state = BATTERY_CHARGE_INHIBITED;
        plan->reason = BATTERY_REASON_NO_BATTERY;
    } else if (cycle->input->onlineKnown && !cycle->input->online) {
        plan->state = BATTERY_CHARGE_NO_INPUT;
        plan->reason = BATTERY_REASON_NO_INPUT;
    }
    return HDF_SUCCESS;
}

const struct BatteryChargePolicyOps g_batteryMonitorPolicy = {
    .name = "monitor",
    .evaluate = MonitorEvaluate,
};

int32_t BatteryManagementValidateConfig(const struct BatteryManagementConfig *config)
{
    const struct BatteryChargePolicyOps *policy;
    const struct BatteryProfile *p;
    if (config == NULL || (config->mode != BATTERY_MANAGEMENT_OBSERVE && config->mode != BATTERY_MANAGEMENT_CONTROL) ||
        (config->mode == BATTERY_MANAGEMENT_CONTROL && !config->profileVerified) ||
        (config->sampling.policy != NULL && BatterySamplingValidate(&config->sampling) != HDF_SUCCESS) ||
        (config->diagnosticIntervalMs != 0 && config->diagnosticIntervalMs < 1000) ||
        config->diagnosticIntervalMs > 3600000) {
        return HDF_ERR_INVALID_PARAM;
    }
    policy = config->policy != NULL ? config->policy : &g_batteryStandardPolicy;
    p = &config->profile;
    if (policy == &g_batteryMonitorPolicy) {
        return config->mode == BATTERY_MANAGEMENT_OBSERVE ?
            BatteryEstimatorProfileValidate(p, config->estimator) : HDF_ERR_INVALID_PARAM;
    }
    if (policy->evaluate == NULL || (policy->requiredFields & ~BATTERY_ALL_FIELDS) ||
        (policy->requiredFeedback & ~(BATTERY_FEEDBACK_STAGE | BATTERY_FEEDBACK_FAULT | BATTERY_FEEDBACK_POWER_GOOD)) ||
        p->voltageUv < 2000000 || p->voltageUv > 4500000 || p->chargeCurrentUa == 0 || p->chargeCurrentUa > 10000000 ||
        p->inputCurrentUa == 0 || p->inputCurrentUa > 10000000 ||
        BatteryEstimatorProfileValidate(p, config->estimator) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    return policy->validate == NULL ? HDF_SUCCESS : policy->validate(p);
}

static bool Fresh(uint64_t stamp, const struct BatteryPolicyCycle *cycle)
{
    return stamp <= cycle->nowMs && cycle->nowMs - stamp <= cycle->config->profile.sampleMaxAgeMs;
}

static enum BatteryChargeReason CheckInputs(const struct BatteryPolicyCycle *cycle)
{
    const struct BatterySnapshot *s = cycle->sample;
    const struct BatteryInput *in = cycle->input;
    const struct BatteryChargePolicyOps *policy = cycle->config->policy;
    uint32_t fields = BatteryFeedbackFields(cycle->feedback);
    if (!in->onlineKnown || !Fresh(in->sampledAtMs, cycle)) {
        return BATTERY_REASON_DATA;
    }
    if (!in->online) {
        return BATTERY_REASON_NO_INPUT;
    }
    if (!BatterySnapshotValid(s) || !Fresh(s->sampledAtMs, cycle) ||
        (s->validMask & policy->requiredFields) != policy->requiredFields ||
        (fields & policy->requiredFeedback) != policy->requiredFeedback ||
        ((fields & BATTERY_FEEDBACK_STAGE) && (cycle->feedback->stage < BATTERY_STAGE_IDLE ||
        cycle->feedback->stage > BATTERY_STAGE_DONE)) ||
        (fields != 0 && !Fresh(cycle->feedback->sampledAtMs, cycle))) {
        return BATTERY_REASON_DATA;
    }
    if ((s->validMask & BATTERY_PRESENT) && !s->present) {
        return BATTERY_REASON_NO_BATTERY;
    }
    if ((fields & BATTERY_FEEDBACK_FAULT) && cycle->feedback->fault) {
        return BATTERY_REASON_FAULT;
    }
    if ((s->validMask & BATTERY_HEALTH) && s->health != HDF_BATTERY_HEALTH_GOOD &&
        s->health != HDF_BATTERY_HEALTH_UNKNOWN) {
        return BATTERY_REASON_HEALTH;
    }
    if (!in->capabilityKnown || !in->sink || in->maxCurrentUa == 0 || in->voltageUv == 0) {
        return BATTERY_REASON_INPUT;
    }
    return cycle->request->disable ? BATTERY_REASON_USER : BATTERY_REASON_NONE;
}

static void StopPlan(struct BatteryChargePlan *plan, enum BatteryChargeReason reason)
{
    memset(plan, 0, sizeof(*plan));
    plan->reason = reason;
    plan->state = BATTERY_CHARGE_INHIBITED;
    if (reason == BATTERY_REASON_DATA) {
        plan->state = BATTERY_CHARGE_WAIT_READY;
    } else if (reason == BATTERY_REASON_NO_INPUT) {
        plan->state = BATTERY_CHARGE_NO_INPUT;
    }
}

void BatteryPolicyEvaluate(const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan)
{
    const struct BatteryProfile *p = &cycle->config->profile;
    const struct BatteryChargePolicyOps *ops = cycle->config->policy;
    const struct BatteryChargeLimits *fixed = &cycle->capabilities.fixedLimits;
    enum BatteryChargeReason reason;
    struct BatteryChargeLimits ceilings = {
        .chargeCurrentUa = LimitTo(p->chargeCurrentUa, cycle->request->chargeCurrentUa),
        .inputCurrentUa = LimitTo(p->inputCurrentUa, cycle->request->inputCurrentUa),
        .chargeVoltageUv = LimitTo(p->voltageUv, cycle->request->voltageUv),
    };
    ceilings.inputCurrentUa = LimitTo(ceilings.inputCurrentUa, cycle->input->maxCurrentUa);
    memset(plan, 0, sizeof(*plan));
    plan->chargeCurrentUa = ceilings.chargeCurrentUa;
    plan->inputCurrentUa = ceilings.inputCurrentUa;
    plan->voltageUv = ceilings.chargeVoltageUv;
    /* Stateful policies also see unplug and sample gaps to update their timers. */
    if (ops->evaluate(cycle->config->policyContext, cycle, plan) != HDF_SUCCESS) {
        StopPlan(plan, BATTERY_REASON_DATA);
        return;
    }
    if (!plan->enable) {
        return;
    }
    reason = CheckInputs(cycle);
    if (reason != BATTERY_REASON_NONE) {
        StopPlan(plan, reason);
        return;
    }
    plan->chargeCurrentUa = LimitTo(plan->chargeCurrentUa, ceilings.chargeCurrentUa);
    plan->inputCurrentUa = LimitTo(plan->inputCurrentUa, ceilings.inputCurrentUa);
    plan->voltageUv = LimitTo(plan->voltageUv, ceilings.chargeVoltageUv);
    plan->prechargeCurrentUa = LimitTo(plan->prechargeCurrentUa, p->prechargeCurrentUa);
    plan->prechargeCurrentUa = LimitTo(plan->prechargeCurrentUa, plan->chargeCurrentUa);
    plan->terminationCurrentUa = LimitTo(plan->terminationCurrentUa, p->terminationCurrentUa);
    if (!plan->chargeCurrentUa || !plan->inputCurrentUa || plan->voltageUv < 2000000 ||
        plan->chargeCurrentUa < cycle->capabilities.minChargeCurrentUa ||
        plan->voltageUv < cycle->capabilities.minChargeVoltageUv ||
        (fixed->chargeCurrentUa != 0 && (fixed->chargeCurrentUa > plan->chargeCurrentUa ||
        fixed->inputCurrentUa > plan->inputCurrentUa || fixed->chargeVoltageUv > plan->voltageUv))) {
        StopPlan(plan, BATTERY_REASON_LIMIT_UNSUPPORTED);
    }
}
