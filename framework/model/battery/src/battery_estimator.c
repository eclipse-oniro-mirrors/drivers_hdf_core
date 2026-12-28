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

static int32_t BatteryAbsCurrent(int32_t current)
{
    return current < 0 ? -current : current;
}

void BatteryEstimatorReset(struct BatteryEstimator *e)
{
    if (e != NULL) {
        memset(e, 0, sizeof(*e));
    }
}

static void BatteryEstimatorDisplay(struct BatteryEstimator *e, const struct BatteryProfile *p, uint64_t now)
{
    int32_t target = (e->result.socPermille + 5) / 10;
    uint64_t steps;
    int32_t difference = target - e->result.displayPercent;
    if (p->displayStepMs == 0) {
        e->result.displayPercent = target;
        return;
    }
    steps = (now - e->displayAtMs) / p->displayStepMs;
    if (steps == 0) {
        return;
    }
    if (steps >= (uint32_t)(difference < 0 ? -difference : difference)) {
        e->result.displayPercent = target;
    } else {
        e->result.displayPercent += difference < 0 ? -(int32_t)steps : (int32_t)steps;
    }
    e->displayAtMs = now; /* Do not accumulate unused display credits. */
}

static void BatteryEstimatorRest(struct BatteryEstimator *e, const struct BatteryProfile *p,
    const struct BatterySnapshot *s, uint64_t now)
{
    int32_t target;
    int32_t difference;
    if (!e->previousCurrentValid || BatteryAbsCurrent(s->currentUa) > (int32_t)p->restCurrentUa ||
        !(s->validMask & BATTERY_TEMPERATURE) || s->temperatureDeciC <= p->coldDeciC ||
        s->temperatureDeciC >= p->hotDeciC) {
        e->resting = false;
        return;
    }
    if (!e->resting) {
        e->resting = true;
        e->restSinceMs = now;
        e->correctedAtMs = now;
    }
    if (now - e->restSinceMs < p->restTimeMs ||
        now - e->correctedAtMs < p->restCorrectionIntervalMs) {
        return;
    }
    (void)BatteryProfileOcvSoc(p, s->voltageUv, &target);
    difference = target - e->result.socPermille;
    if (difference > (int32_t)p->restCorrectionPermille) {
        difference = (int32_t)p->restCorrectionPermille;
    } else if (difference < -(int32_t)p->restCorrectionPermille) {
        difference = -(int32_t)p->restCorrectionPermille;
    }
    e->result.socPermille += difference;
    e->remainderUaMs = 0;
    e->correctedAtMs = now;
    e->result.source = BATTERY_ESTIMATE_RESTED_OCV;
    /* A bounded correction is not proof that all missing charge is recovered. */
    if (e->result.socPermille == target) {
        e->result.unknownInterval = false;
    }
}

int32_t BatteryEstimatorUpdate(struct BatteryEstimator *e, const struct BatteryProfile *p,
    enum BatteryEstimatorMode mode, const struct BatterySnapshot *s, uint64_t now)
{
    bool continuous;
    bool currentValid;
    bool initialized;
    int64_t accumulated;
    int64_t denominator;
    uint64_t elapsed;
    if (e == NULL || BatteryEstimatorProfileValidate(p, mode) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (!BatterySnapshotValid(s) || s->validMask == 0 || s->sampledAtMs > now ||
        now - s->sampledAtMs > p->sampleMaxAgeMs ||
        !(s->validMask & BATTERY_PRESENT) || !s->present ||
        (mode == BATTERY_ESTIMATOR_GAUGE && !(s->validMask & BATTERY_CAPACITY)) ||
        (mode == BATTERY_ESTIMATOR_SIMPLE && (!(s->validMask & BATTERY_VOLTAGE) ||
        s->voltageUv < 1000000 || s->voltageUv > 6000000))) {
        if (s != NULL && (s->validMask & BATTERY_PRESENT) && !s->present) {
            BatteryEstimatorReset(e); /* A replacement battery must not inherit SOC. */
        } else {
            e->result.valid = false;
            e->result.unknownInterval = e->seeded;
            e->previousCurrentValid = false;
            e->resting = false;
        }
        return HDF_ERR_NOT_SUPPORT;
    }
    initialized = e->seeded;
    if (mode == BATTERY_ESTIMATOR_GAUGE) {
        e->result.socPermille = s->capacityPercent * 10;
        e->result.source = BATTERY_ESTIMATE_GAUGE;
        e->result.unknownInterval = false;
    } else if (!initialized) {
        (void)BatteryProfileOcvSoc(p, s->voltageUv, &e->result.socPermille);
        e->result.source = BATTERY_ESTIMATE_INITIAL_OCV;
    }
    if (!initialized) {
        e->seeded = true;
        e->result.displayPercent = (e->result.socPermille + 5) / 10;
        e->displayAtMs = now;
    }
    e->result.valid = true;
    continuous = initialized && now > e->previousMs && now - e->previousMs <= p->integrationMaxGapMs;
    currentValid = (s->validMask & BATTERY_CURRENT) && s->currentUa >= -100000000 &&
        s->currentUa <= 100000000;
    if (mode == BATTERY_ESTIMATOR_SIMPLE) {
        if (continuous && e->previousCurrentValid && currentValid) {
            elapsed = now - e->previousMs;
            accumulated = e->remainderUaMs +
                ((int64_t)e->previousCurrentUa + s->currentUa) * (int64_t)elapsed / 2;
            /* Q(mAh)*3,600,000 is the uA*ms per one permille of SOC. */
            denominator = (int64_t)p->designCapacityMah * 3600000;
            e->result.socPermille += accumulated / denominator;
            e->remainderUaMs = accumulated % denominator;
            if (e->result.socPermille < 0 || e->result.socPermille > 1000 ||
                (e->result.socPermille == 0 && e->remainderUaMs < 0) ||
                (e->result.socPermille == 1000 && e->remainderUaMs > 0)) {
                e->result.socPermille = e->result.socPermille <= 0 ? 0 : 1000;
                e->remainderUaMs = 0;
            }
            e->result.source = BATTERY_ESTIMATE_INTEGRATED;
        } else if (initialized) {
            e->result.unknownInterval = true;
            e->resting = false;
        }
        e->previousCurrentValid = currentValid;
        BatteryEstimatorRest(e, p, s, now);
    }
    if (now < e->previousMs) {
        e->displayAtMs = now;
    }
    BatteryEstimatorDisplay(e, p, now);
    e->previousCurrentUa = currentValid ? s->currentUa : 0;
    e->previousCurrentValid = currentValid;
    e->previousMs = now;
    return HDF_SUCCESS;
}
