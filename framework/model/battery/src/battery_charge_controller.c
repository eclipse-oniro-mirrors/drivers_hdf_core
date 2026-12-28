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

#include "battery_management.h"

static uint32_t BatteryMinimum(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

void BatteryChargeControllerReset(struct BatteryChargeController *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
    }
}

static void BatteryPlanStop(struct BatteryChargePlan *plan,
    enum BatteryChargeState state, enum BatteryChargeReason reason)
{
    memset(plan, 0, sizeof(*plan));
    plan->state = state;
    plan->reason = reason;
}

static bool BatteryFresh(uint64_t sampledAt, uint64_t now, const struct BatteryProfile *p)
{
    return sampledAt <= now && now - sampledAt <= p->sampleMaxAgeMs;
}

static enum BatteryChargeReason BatteryTemperature(struct BatteryChargeController *c,
    const struct BatteryProfile *p, int32_t temperature)
{
    if (temperature <= p->coldDeciC) {
        c->temperatureBlock = BATTERY_REASON_COLD;
    } else if (temperature >= p->hotDeciC) {
        c->temperatureBlock = BATTERY_REASON_HOT;
    } else if ((c->temperatureBlock == BATTERY_REASON_COLD &&
        temperature >= p->coldDeciC + (int32_t)p->temperatureHysteresisDeciC) ||
        (c->temperatureBlock == BATTERY_REASON_HOT &&
        temperature <= p->hotDeciC - (int32_t)p->temperatureHysteresisDeciC)) {
        c->temperatureBlock = BATTERY_REASON_NONE;
    }
    return c->temperatureBlock;
}

static void BatteryChargePhase(struct BatteryChargeController *c, const struct BatteryProfile *p,
    const struct BatterySnapshot *s, const struct BatteryChargerFeedback *charger,
    uint64_t now, struct BatteryChargePlan *plan)
{
    uint32_t topOffVoltage = plan->voltageUv - p->topOffMarginUv;
    if (p->fullVoltageUv == 0 && charger->stage == BATTERY_STAGE_DONE &&
        (uint32_t)s->voltageUv >= topOffVoltage) {
        c->full = true;
    } else if (c->full && (uint32_t)s->voltageUv <= plan->voltageUv - p->rechargeDropUv) {
        c->full = false;
        c->chargingSession = false;
        c->precharging = false;
        c->topOff = false;
        c->approachingFull = false;
    }
    if (c->full) {
        plan->state = BATTERY_CHARGE_FULL_WAIT;
        plan->enable = p->fullVoltageUv == 0;
        return;
    }
    if (!c->chargingSession) {
        c->chargingSession = true;
        c->chargeSinceMs = now;
    }
    if (charger->stage == BATTERY_STAGE_PRECHARGE ||
        (uint32_t)s->voltageUv < p->prechargeVoltageUv ||
        (c->precharging && (uint32_t)s->voltageUv < p->prechargeVoltageUv + p->voltageHysteresisUv)) {
        if (!c->precharging) {
            c->precharging = true;
            c->prechargeSinceMs = now;
        }
        c->approachingFull = false;
        c->topOff = false;
        plan->state = BATTERY_CHARGE_PRECHARGE;
        plan->chargeCurrentUa = BatteryMinimum(plan->chargeCurrentUa, p->prechargeCurrentUa);
        if (now - c->prechargeSinceMs >= p->prechargeTimeoutMs) {
            c->timeout = BATTERY_REASON_PRECHARGE_TIMEOUT;
        }
    } else {
        c->precharging = false;
        // When the voltage reaches 4.370 V for the first time, start timing.
        if ((uint32_t)s->voltageUv >= topOffVoltage && !c->approachingFull) {
            c->approachingFull = true;
            c->topOffSinceMs = now;
        // The voltage drops below 4.370 - 0.030 = 4.340 V , exit, with a hysteresis band of 30 mV
        } else if ((uint32_t)s->voltageUv < topOffVoltage - p->voltageHysteresisUv) {
            c->approachingFull = false;
            c->topOff = false;
        }
        // Maintain a voltage above 4.370 V for 30 seconds continuously,
        if (c->approachingFull && now - c->topOffSinceMs >= p->topOffHoldMs) {
            c->topOff = true;
        }
        plan->state = c->topOff ? BATTERY_CHARGE_TOP_OFF : BATTERY_CHARGE_NORMAL;
        // enter TOP_OFF mode, and adjust the charging current to topOffCurrentUa
        if (c->topOff) {
            plan->chargeCurrentUa = BatteryMinimum(plan->chargeCurrentUa, p->topOffCurrentUa);
        }
    }
    // The total duration (pre-charge plus regular plus closing) exceeds the chargeTimeoutMs (6 hours) and is latched.
    if (now - c->chargeSinceMs >= p->chargeTimeoutMs) {
        c->timeout = BATTERY_REASON_CHARGE_TIMEOUT;
    }
    // BatteryPlanStop will reset the entire plan, so when enable is set to false and all limits are set to 0, it means to stop charging
    if (c->timeout != BATTERY_REASON_NONE) {
        BatteryPlanStop(plan, BATTERY_CHARGE_INHIBITED, c->timeout);
    }
}

int32_t BatteryChargeEvaluate(struct BatteryChargeController *c, const struct BatteryProfile *p,
    const struct BatterySnapshot *s, const struct BatteryInput *input,
    const struct BatteryChargerFeedback *charger, const struct BatteryLimitRequest *request,
    uint64_t now, struct BatteryChargePlan *plan)
{
    const uint32_t required = BATTERY_VOLTAGE | BATTERY_CURRENT | BATTERY_PRESENT;
    uint32_t fields;
    enum BatteryChargeReason block;
    bool approachingFull;
    if (plan == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    BatteryPlanStop(plan, BATTERY_CHARGE_WAIT_READY, BATTERY_REASON_DATA);
    if (c == NULL || input == NULL || charger == NULL || request == NULL ||
        BatteryStandardProfileValidate(p) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (now < c->previousMs) {
        /* BOOTTIME should never go backwards. Do not underflow timers or
         * accidentally clear a timeout latch on a clock discontinuity. */
        c->previousMs = now;
        c->chargeSinceMs = now;
        c->prechargeSinceMs = now;
        c->topOffSinceMs = now;
        return HDF_SUCCESS;
    }
    approachingFull = c->approachingFull && now - c->previousMs <= p->sampleMaxAgeMs;
    /* Every WAIT/INHIBITED interval breaks the near-full hold. Restore it
     * only after all data and permission checks passed below. */
    c->approachingFull = false;
    c->previousMs = now;
    if (!input->onlineKnown || !BatteryFresh(input->sampledAtMs, now, p)) {
        return HDF_SUCCESS;
    }
    if (!input->online) {
        BatteryChargeControllerReset(c);
        BatteryPlanStop(plan, BATTERY_CHARGE_NO_INPUT, BATTERY_REASON_NO_INPUT);
        return HDF_SUCCESS;
    }
    if (!BatterySnapshotValid(s) || !BatteryFresh(s->sampledAtMs, now, p)) {
        return HDF_SUCCESS;
    }
    if ((s->validMask & BATTERY_PRESENT) && !s->present) {
        BatteryChargeControllerReset(c);
        BatteryPlanStop(plan, BATTERY_CHARGE_INHIBITED, BATTERY_REASON_NO_BATTERY);
        return HDF_SUCCESS;
    }
    fields = BatteryFeedbackFields(charger);
    /* Optional providers may be absent, but a lost reading during the same
     * session is not permission to ignore a previously active protection. */
    if ((s->validMask & required) != required || !(fields & BATTERY_FEEDBACK_STAGE) ||
        (c->temperatureSeen && !(s->validMask & BATTERY_TEMPERATURE)) ||
        (c->faultFeedbackSeen && !(fields & BATTERY_FEEDBACK_FAULT)) ||
        !BatteryFresh(charger->sampledAtMs, now, p) ||
        charger->stage < BATTERY_STAGE_IDLE || charger->stage > BATTERY_STAGE_DONE) {
        return HDF_SUCCESS;
    }
    c->temperatureSeen = (s->validMask & BATTERY_TEMPERATURE) != 0;
    c->faultFeedbackSeen = (fields & BATTERY_FEEDBACK_FAULT) != 0;
    if (!input->capabilityKnown) {
        BatteryPlanStop(plan, BATTERY_CHARGE_WAIT_READY, BATTERY_REASON_INPUT);
        return HDF_SUCCESS;
    }
    if (!input->sink || input->maxCurrentUa == 0 || input->maxCurrentUa > 10000000 ||
        input->voltageUv < 4000000 || input->voltageUv > 5500000) {
        BatteryPlanStop(plan, BATTERY_CHARGE_INHIBITED, BATTERY_REASON_INPUT);
        return HDF_SUCCESS;
    }
    block = c->temperatureSeen ? BatteryTemperature(c, p, s->temperatureDeciC) : BATTERY_REASON_NONE;
    if (block == BATTERY_REASON_NONE && c->faultFeedbackSeen && charger->fault) {
        block = BATTERY_REASON_FAULT;
    }
    if (block == BATTERY_REASON_NONE && (s->validMask & BATTERY_HEALTH) &&
        s->health != HDF_BATTERY_HEALTH_GOOD && s->health != HDF_BATTERY_HEALTH_UNKNOWN) {
        block = BATTERY_REASON_HEALTH;
    }
    if (block == BATTERY_REASON_NONE && s->voltageUv < (int32_t)p->minVoltageUv) {
        /* The cell profile defines the lower bound for managed precharge. */
        block = BATTERY_REASON_UNDERVOLTAGE;
    }
    if (block == BATTERY_REASON_NONE && s->voltageUv > (int32_t)p->voltageUv + 50000) {
        block = BATTERY_REASON_OVERVOLTAGE;
    }
    if (block == BATTERY_REASON_NONE && (s->currentUa < -100000000 || s->currentUa > 100000000)) {
        block = BATTERY_REASON_DATA;
    }
    if (block == BATTERY_REASON_NONE && request->disable) {
        block = BATTERY_REASON_USER;
    }
    if (block == BATTERY_REASON_NONE) {
        block = c->timeout;
    }
    if (block != BATTERY_REASON_NONE) {
        c->approachingFull = false;
        BatteryPlanStop(plan, BATTERY_CHARGE_INHIBITED, block);
        return HDF_SUCCESS;
    }
    plan->reason = BATTERY_REASON_NONE;
    plan->enable = true;
    plan->voltageUv = request->voltageUv == 0 ? p->voltageUv : BatteryMinimum(p->voltageUv, request->voltageUv);
    plan->chargeCurrentUa = request->chargeCurrentUa == 0 ? p->chargeCurrentUa :
        BatteryMinimum(p->chargeCurrentUa, request->chargeCurrentUa);
    plan->inputCurrentUa = BatteryMinimum(p->inputCurrentUa, input->maxCurrentUa);
    if (request->inputCurrentUa != 0) {
        plan->inputCurrentUa = BatteryMinimum(plan->inputCurrentUa, request->inputCurrentUa);
    }
    if (plan->voltageUv <= p->prechargeVoltageUv + p->topOffMarginUv + p->rechargeDropUv +
        p->voltageHysteresisUv || plan->chargeCurrentUa < p->terminationCurrentUa) {
        BatteryPlanStop(plan, BATTERY_CHARGE_INHIBITED, BATTERY_REASON_USER);
        return HDF_SUCCESS;
    }
    plan->prechargeCurrentUa = BatteryMinimum(p->prechargeCurrentUa, plan->chargeCurrentUa);
    plan->terminationCurrentUa = p->terminationCurrentUa;
    plan->rechargeDropUv = p->rechargeDropUv;
    c->approachingFull = approachingFull;
    BatteryChargePhase(c, p, s, charger, now, plan);
    return HDF_SUCCESS;
}
