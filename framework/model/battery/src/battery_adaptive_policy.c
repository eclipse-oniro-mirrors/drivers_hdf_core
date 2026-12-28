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

static int32_t AdaptiveValidate(const struct BatterySamplingConfig *config)
{
    const struct BatteryAdaptiveConfig *a = &config->adaptive;
    const uint32_t intervals[] = {
        a->prechargeIntervalMs, a->chargingIntervalMs, a->topOffIntervalMs, a->fullIntervalMs,
        a->dischargingIntervalMs, a->lowCapacityIntervalMs, a->criticalCapacityIntervalMs, a->absentIntervalMs,
    };
    size_t i;
    for (i = 0; i < sizeof(intervals) / sizeof(intervals[0]); ++i) {
        if (intervals[i] < BATTERY_MIN_INTERVAL_MS || intervals[i] > BATTERY_MAX_INTERVAL_MS) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    if (a->criticalCapacityPercent >= a->lowCapacityPercent || a->lowCapacityPercent >= 100 ||
        !a->capacityHysteresisPercent || a->capacityHysteresisPercent > 100 - a->lowCapacityPercent ||
        a->criticalCapacityIntervalMs > a->lowCapacityIntervalMs ||
        a->lowCapacityIntervalMs > a->dischargingIntervalMs) {
        return HDF_ERR_INVALID_PARAM;
    }
    return HDF_SUCCESS;
}

static uint32_t StateInterval(const struct BatterySamplingInput *input)
{
    const struct BatteryAdaptiveConfig *a = &input->config->adaptive;
    const struct BatterySnapshot *s = input->snapshot;
    const struct BatteryManagementStatus *m = input->management;
    if ((s->validMask & BATTERY_HEALTH) && s->health != HDF_BATTERY_HEALTH_GOOD &&
        s->health != HDF_BATTERY_HEALTH_UNKNOWN) {
        return input->defaultIntervalMs;
    }
    if ((s->validMask & BATTERY_PRESENT) && !s->present) {
        return a->absentIntervalMs;
    }
    switch (m->requested.state) {
        case BATTERY_CHARGE_PRECHARGE:
            return a->prechargeIntervalMs;
        case BATTERY_CHARGE_TOP_OFF:
            return a->topOffIntervalMs;
        case BATTERY_CHARGE_NORMAL:
            return a->chargingIntervalMs;
        case BATTERY_CHARGE_FULL_WAIT:
            return a->fullIntervalMs;
        case BATTERY_CHARGE_INHIBITED:
            return input->defaultIntervalMs;
        default:
            break;
    }
    /* A single gauge may be the only source of discharge information. */
    if (s->validMask & BATTERY_STATUS) {
        if (s->status == HDF_BATTERY_STATUS_CHARGING) {
            return a->chargingIntervalMs;
        }
        if (s->status == HDF_BATTERY_STATUS_FULL) {
            return a->fullIntervalMs;
        }
        if (s->status == HDF_BATTERY_STATUS_DISCHARGING) {
            return a->dischargingIntervalMs;
        }
    }
    if (((s->validMask & BATTERY_PLUG) && s->plugged == HDF_BATTERY_PLUG_NONE) ||
        (!(s->validMask & BATTERY_PLUG) && (s->validMask & BATTERY_CURRENT) && s->currentUa < 0)) {
        return a->dischargingIntervalMs;
    }
    return input->defaultIntervalMs;
}

static int32_t AdaptiveEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    struct BatteryAdaptiveState *state = context;
    const struct BatteryAdaptiveConfig *a = &input->config->adaptive;
    const struct BatterySnapshot *s = input->snapshot;
    uint32_t capacity;
    uint32_t limit;
    plan->intervalMs = StateInterval(input);
    if ((s->validMask & BATTERY_PRESENT) && !s->present) {
        memset(state, 0, sizeof(*state));
        return HDF_SUCCESS;
    }
    if (!(s->validMask & BATTERY_CAPACITY)) {
        return HDF_SUCCESS;
    }
    capacity = (uint32_t)s->capacityPercent;
    state->low = capacity <= a->lowCapacityPercent ||
        (state->low && capacity < a->lowCapacityPercent + a->capacityHysteresisPercent);
    state->critical = capacity <= a->criticalCapacityPercent ||
        (state->critical && capacity < a->criticalCapacityPercent + a->capacityHysteresisPercent);
    limit = state->critical ? a->criticalCapacityIntervalMs : a->lowCapacityIntervalMs;
    if ((state->low || state->critical) && plan->intervalMs > limit) {
        plan->intervalMs = limit;
    }
    return HDF_SUCCESS;
}

const struct BatterySamplingPolicyOps g_batteryAdaptiveSamplingPolicy = {
    .name = "adaptive",
    .validate = AdaptiveValidate,
    .evaluate = AdaptiveEvaluate,
};
