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

/* Pure arithmetic and policy checks. No device registration or simulated I/O. */
#include "battery_units.h"
#include "native_test.h"

static void TestCapacityScales(void)
{
    int32_t percent;
    for (int i = 0; i <= 1000; ++i) {
        assert(BatteryCapacityToPercent(i, 1000, &percent) == HDF_SUCCESS);
        assert(percent == (i + 5) / 10);
        if (i <= 100) {
            assert(BatteryCapacityToPercent(i, 100, &percent) == HDF_SUCCESS && percent == i);
        }
    }
}

static void TestCapacityInvalid(void)
{
    int32_t percent = 41;
    assert(BatteryCapacityToPercent(-1, 100, &percent) == HDF_ERR_INVALID_PARAM);
    assert(BatteryCapacityToPercent(101, 100, &percent) == HDF_ERR_INVALID_PARAM);
    assert(BatteryCapacityToPercent(1001, 1000, &percent) == HDF_ERR_INVALID_PARAM);
    assert(BatteryCapacityToPercent(30, 0, &percent) == HDF_ERR_INVALID_PARAM);
    assert(percent == 41);
}

static void TestOcvSweep(void)
{
    const struct BatteryProfile p = {
        .ocvCount = 3, .ocv = {{3100000, 0}, {3500000, 100}, {4400000, 1000}},
    };
    int32_t soc;
    for (int mv = 3000; mv <= 4500; ++mv) {
        int expected = mv <= 3100 ? 0 : mv < 3500 ? (mv - 3100) / 4 : mv < 4400 ? mv - 3400 : 1000;
        assert(BatteryProfileOcvSoc(&p, mv * 1000, &soc) == HDF_SUCCESS && soc == expected);
    }
}

static void TestOcvRejected(void)
{
    struct BatteryProfile p = {
        .ocvCount = 3, .ocv = {{3100000, 0}, {3500000, 100}, {4400000, 1000}},
    };
    int32_t soc = -1;
    /* Even a clamped query must validate the entire table. */
    const struct BatteryOcvPoint invalid[] = {{3100000, 500}, {4400001, 500}, {3900000, 0}, {3900000, 1000}};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        p.ocv[1] = invalid[i];
        assert(BatteryProfileOcvSoc(&p, 2500000, &soc) == HDF_ERR_INVALID_PARAM && soc == -1);
    }
}

struct PolicyFixture {
    struct BatteryChargeController controller;
    struct BatterySnapshot battery;
    struct BatteryInput input;
    struct BatteryChargerFeedback feedback;
    struct BatteryLimitRequest limit;
};

static const struct BatteryProfile profile = {
    .minVoltageUv = 2600000, .prechargeVoltageUv = 3000000, .voltageUv = 4200000,
    .chargeCurrentUa = 1200000, .inputCurrentUa = 1000000, .prechargeCurrentUa = 100000,
    .terminationCurrentUa = 100000, .rechargeDropUv = 150000, .topOffMarginUv = 50000,
    .topOffCurrentUa = 500000, .voltageHysteresisUv = 30000, .coldDeciC = -50, .hotDeciC = 450,
    .temperatureHysteresisDeciC = 20, .topOffHoldMs = 30000, .prechargeTimeoutMs = 60000,
    .chargeTimeoutMs = 3600000, .sampleMaxAgeMs = 10000,
};

static struct PolicyFixture Ready(void)
{
    return (struct PolicyFixture){
        .battery = {.validMask = BATTERY_PRESENT | BATTERY_VOLTAGE | BATTERY_CURRENT | BATTERY_TEMPERATURE,
            .present = 1, .voltageUv = 3800000, .currentUa = 200000, .temperatureDeciC = 250, .sampledAtMs = 1000},
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true, .sink = true,
            .voltageUv = 5000000, .maxCurrentUa = 500000, .sampledAtMs = 1000},
        .feedback = {.valid = true, .stage = BATTERY_STAGE_ACTIVE, .sampledAtMs = 1000},
    };
}

static struct BatteryChargePlan Evaluate(struct PolicyFixture *f, uint64_t now)
{
    struct BatteryChargePlan plan;
    assert(BatteryChargeEvaluate(&f->controller, &profile, &f->battery, &f->input, &f->feedback,
        &f->limit, now, &plan) == HDF_SUCCESS);
    if (!plan.enable) {
        assert(!plan.chargeCurrentUa && !plan.inputCurrentUa && !plan.voltageUv);
    }
    return plan;
}

static void TestFreshnessBoundary(void)
{
    struct PolicyFixture f = Ready();
    uint64_t *stamps[] = {&f.input.sampledAtMs, &f.battery.sampledAtMs, &f.feedback.sampledAtMs};
    for (int i = 0; i < 3; ++i) {
        f = Ready();
        assert(Evaluate(&f, 11000).enable);
        *stamps[i] = 999;
        assert(Evaluate(&f, 11000).reason == BATTERY_REASON_DATA);
        *stamps[i] = 11001;
        assert(!Evaluate(&f, 11000).enable);
        *stamps[i] = 11000;
        assert(Evaluate(&f, 11000).enable);
    }
}

static void TestColdHysteresis(void)
{
    struct PolicyFixture f = Ready();
    f.battery.temperatureDeciC = -50;
    assert(Evaluate(&f, 1000).reason == BATTERY_REASON_COLD);
    f.battery.temperatureDeciC = -31;
    assert(Evaluate(&f, 1001).reason == BATTERY_REASON_COLD);
    f.battery.temperatureDeciC = -30;
    assert(Evaluate(&f, 1002).enable);
}

static void TestHotHysteresis(void)
{
    struct PolicyFixture f = Ready();
    f.battery.temperatureDeciC = 450;
    assert(Evaluate(&f, 1000).reason == BATTERY_REASON_HOT);
    f.battery.temperatureDeciC = 431;
    assert(Evaluate(&f, 1001).reason == BATTERY_REASON_HOT);
    f.battery.temperatureDeciC = 430;
    assert(Evaluate(&f, 1002).enable);
}

static void TestLimitCrossProduct(void)
{
    struct PolicyFixture f = Ready();
    const uint32_t budgets[] = {100000, 500000, 1500000, 2000000};
    const uint32_t requests[] = {0, 300000, 475000, 900000, 1200000};
    for (size_t i = 0; i < sizeof(budgets) / sizeof(budgets[0]); ++i) {
        for (size_t j = 0; j < sizeof(requests) / sizeof(requests[0]); ++j) {
            f.input.maxCurrentUa = budgets[i];
            f.limit.inputCurrentUa = requests[j];
            struct BatteryChargePlan plan = Evaluate(&f, 1000);
            assert(plan.enable && plan.inputCurrentUa && plan.inputCurrentUa <= profile.inputCurrentUa);
            assert(plan.inputCurrentUa <= budgets[i] && (!requests[j] || plan.inputCurrentUa <= requests[j]));
            assert(plan.inputCurrentUa == profile.inputCurrentUa || plan.inputCurrentUa == budgets[i] ||
                plan.inputCurrentUa == requests[j]);
        }
    }
}

static void TestPrechargeExit(void)
{
    struct PolicyFixture f = Ready();
    f.battery.voltageUv = 2999999;
    struct BatteryChargePlan plan = Evaluate(&f, 1000);
    assert(plan.state == BATTERY_CHARGE_PRECHARGE && plan.chargeCurrentUa == profile.prechargeCurrentUa);
    f.battery.voltageUv = 3029999;
    assert(Evaluate(&f, 1001).state == BATTERY_CHARGE_PRECHARGE);
    f.battery.voltageUv = 3030000;
    assert(Evaluate(&f, 1002).state == BATTERY_CHARGE_NORMAL);
}

static void TestFullNeedsEvidence(void)
{
    struct PolicyFixture f = Ready();
    f.battery.capacityPercent = 100;
    f.battery.validMask |= BATTERY_CAPACITY;
    f.battery.voltageUv = 4150000;
    assert(Evaluate(&f, 1000).state != BATTERY_CHARGE_FULL_WAIT);
    f.feedback.stage = BATTERY_STAGE_DONE;
    assert(Evaluate(&f, 1001).state == BATTERY_CHARGE_FULL_WAIT);
    f.feedback.stage = BATTERY_STAGE_ACTIVE;
    f.battery.voltageUv = 4050001;
    assert(Evaluate(&f, 1002).state == BATTERY_CHARGE_FULL_WAIT);
    f.battery.voltageUv = 4050000;
    assert(Evaluate(&f, 1003).state == BATTERY_CHARGE_NORMAL);
}

const struct NativeTest algorithmTests[] = {
    {"algorithm.CapacityScales", TestCapacityScales},
    {"algorithm.CapacityInvalid", TestCapacityInvalid},
    {"algorithm.OcvSweep", TestOcvSweep},
    {"algorithm.OcvRejected", TestOcvRejected},
    {"algorithm.FreshnessBoundary", TestFreshnessBoundary},
    {"algorithm.ColdHysteresis", TestColdHysteresis},
    {"algorithm.HotHysteresis", TestHotHysteresis},
    {"algorithm.LimitCrossProduct", TestLimitCrossProduct},
    {"algorithm.PrechargeExit", TestPrechargeExit},
    {"algorithm.FullNeedsEvidence", TestFullNeedsEvidence},
    {NULL, NULL},
};
