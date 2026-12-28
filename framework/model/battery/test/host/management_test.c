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

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battery_units.h"
#include "battery_platform.h"
#include "battery_manager_context.h"
#include "hdf_battery_manager.h"
#include "hdf_battery_management.h"
#include "hdf_battery_service.c"
#undef HDF_LOG_TAG
#include "battery_management_config.c"
#include "hcs_blob_if.h"
#include "hcs_parser.h"
#include "ump9620_fgu_config.h"

static uint64_t nowMs = 1000;
static int events, queued;
static bool failNotify;
unsigned hostInfoLogs;
uint64_t BatteryPlatformNowMs(void) { return nowMs; }
static uint32_t queuedDelay;
void BatteryPlatformQueueSample(uint32_t delayMs) { ++queued; queuedDelay = delayMs; }
int32_t BatteryPlatformRegisterPm(void) { return HDF_SUCCESS; }
void BatteryPlatformUnregisterPm(void) {}
int32_t HdfDeviceSendEvent(const struct HdfDeviceObject *device, uint32_t id, const struct HdfSBuf *data)
{ assert(device && id == HDF_BATTERY_EVENT_CHANGED && data); ++events; return failNotify ? HDF_ERR_IO : HDF_SUCCESS; }

static const struct DeviceResourceNode *Node(const struct DeviceResourceNode *root, const char *name)
{
    const struct DeviceResourceNode *node =
        DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetNodeByMatchAttr(root, name);
    assert(node);
    return node;
}

static struct BatterySnapshot Sample(uint64_t time)
{
    return (struct BatterySnapshot){.validMask = BATTERY_V2_FIELDS,
        .capacityPercent = 80, .voltageUv = 3800000, .currentUa = 1000000,
        .temperatureDeciC = 250, .present = 1, .health = HDF_BATTERY_HEALTH_GOOD,
        .status = HDF_BATTERY_STATUS_CHARGING, .plugged = HDF_BATTERY_PLUG_USB, .sampledAtMs = time};
}

static void TestConfig(const struct DeviceResourceNode *root, struct BatteryManagementConfig *config)
{
    struct BatteryManagementConfig output;
    struct Ump9620FguConfig gauge;
    const char *bad[] = {"bad_capacity", "bad_curve", "bad_curve_count", "bad_timer", "bad_temp",
        "bad_mode", "unverified", "bad_type", "bad_log_interval", "bad_log_type", "bad_confirm", "bad_confirm_high",
        "bad_short", "bad_long", "bad_retry", "bad_hysteresis", "bad_threshold", "bad_event"};
    size_t i;
    int32_t soc = -1;
    assert(BatteryManagementParseConfig(Node(root, "battery_minimal_config"), config) == HDF_SUCCESS);
    assert(config->mode == BATTERY_MANAGEMENT_OBSERVE && config->estimator == BATTERY_ESTIMATOR_SIMPLE);
    assert(config->diagnosticIntervalMs == 0);
    assert(config->profile.fullConfirmMs == 2000);
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        memset(&output, 0x55, sizeof(output));
        assert(BatteryManagementParseConfig(Node(root, bad[i]), &output) == HDF_ERR_INVALID_PARAM);
        assert(output.profile.designCapacityMah == 0x55555555); /* Transactional parser. */
    }
    assert(BatteryManagementParseConfig(Node(root, "negative_temp"), &output) == HDF_SUCCESS);
    assert(output.profile.coldDeciC == -100);
    assert(BatteryManagementParseConfig(Node(root, "control"), &output) == HDF_SUCCESS);
    assert(output.mode == BATTERY_MANAGEMENT_CONTROL && output.profileVerified && output.profile.fullConfirmMs == 3250);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_no_temp"), &gauge) == HDF_SUCCESS);
    assert(gauge.device.enableSampling && strcmp(gauge.device.chipName, "UMP9620") == 0);
    assert(gauge.fullCapacityMah == 5108 && !gauge.hasConstantTemperature && gauge.technology == NULL);
    assert(gauge.bootCalibMinOffSeconds == 0 && gauge.bootCalibOcvRangeCount == 0);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_zero_temp"), &gauge) == HDF_SUCCESS);
    assert(gauge.hasConstantTemperature && gauge.constantTemperatureDeciC == 0);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_negative_temp"), &gauge) == HDF_SUCCESS);
    assert(gauge.hasConstantTemperature && gauge.constantTemperatureDeciC == -100);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_temp"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_version"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_technology"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_missing_profile"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_sense"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_internal"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_ocv_order"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_ocv_end"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_boot_time"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_boot_range"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_bad_boot_range_count"), &gauge) == HDF_ERR_INVALID_PARAM);
    assert(gauge.hasConstantTemperature && gauge.constantTemperatureDeciC == -100);
    assert(BatteryParseUmp9620Config(Node(root, "gauge_sampling_disabled"), &gauge) == HDF_SUCCESS);
    assert(!gauge.device.enableSampling && gauge.i2c.i2cBus == 7 &&
        gauge.i2c.i2cAddress == 0x55 && gauge.i2c.chipId == 0x1234 && gauge.fullCapacityMah == 5108);
    assert(BatteryProfileOcvSoc(&config->profile, 3800000, &soc) == HDF_SUCCESS && soc == 500);
    assert(BatteryProfileOcvSoc(&config->profile, 3900000, &soc) == HDF_SUCCESS && soc == 650);
    assert(BatteryProfileOcvSoc(&config->profile, 1000000, &soc) == HDF_SUCCESS && soc == 0);
    assert(BatteryProfileOcvSoc(&config->profile, 5000000, &soc) == HDF_SUCCESS && soc == 1000);
    assert(BatteryCapacityToPercent(1000, 1000, &soc) == HDF_SUCCESS && soc == 100);
    assert(BatteryCapacityToPercent(523, 1000, &soc) == HDF_SUCCESS && soc == 52);
    assert(BatteryCapacityToPercent(100, 100, &soc) == HDF_SUCCESS && soc == 100);
    soc = -7;
    assert(BatteryCapacityToPercent(1000, 100, &soc) == HDF_ERR_INVALID_PARAM && soc == -7);
    assert(BatteryCapacityToPercent(-22, 1000, &soc) == HDF_ERR_INVALID_PARAM);
    assert(BatteryCapacityToPercent(101, 101, &soc) == HDF_ERR_INVALID_PARAM);
    puts("PASS profile: real HCS, transactional validation, OCV boundaries/interpolation, FGU units");
}

static void TestEstimator(const struct BatteryProfile *profile)
{
    struct BatteryProfile p = *profile;
    struct BatteryEstimator e = {0};
    struct BatterySnapshot s = Sample(1000);
    uint64_t time = 1000;
    int32_t before;
    int i;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    assert(e.result.socPermille == 500 && e.result.source == BATTERY_ESTIMATE_INITIAL_OCV);
    for (i = 0; i < 1800; ++i) {
        time += 2000;
        s.sampledAtMs = time;
        assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    }
    assert(e.result.socPermille == 700); /* 1 A * 1 hour / 5 Ah = 20%. */
    before = e.result.socPermille;
    time += 3600000; /* Suspend with no measured interval. */
    s.sampledAtMs = time;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    assert(e.result.socPermille == before && e.result.unknownInterval);
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, NULL, time + 2000) == HDF_ERR_NOT_SUPPORT);
    assert(!e.result.valid);
    time += 4000;
    s.sampledAtMs = time;
    s.voltageUv = 3000000;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    assert(e.result.socPermille == before); /* An I/O gap must not re-seed from loaded voltage. */
    s.currentUa = 0;
    s.voltageUv = 3800000;
    for (i = 0; i < 152; ++i) {
        time += 2000;
        s.sampledAtMs = time;
        assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    }
    assert(e.result.socPermille == before - 5);
    assert(e.result.unknownInterval); /* Only 0.5% corrected, not all drift. */
    s.present = 0;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_ERR_NOT_SUPPORT);
    assert(!e.seeded);
    s.present = 1;
    s.currentUa = -1000000;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    for (i = 0; i < 1800; ++i) {
        time += 2000; s.sampledAtMs = time;
        assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    }
    assert(e.result.socPermille == 300);
    BatteryEstimatorReset(&e);
    s.voltageUv = 3000000; s.currentUa = 1000000;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    for (i = 0; i < 10; ++i) {
        time += 2000; s.sampledAtMs = time;
        assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_SIMPLE, &s, time) == HDF_SUCCESS);
    }
    assert(e.result.socPermille == 1); /* Fractional charge survives at the 0% boundary. */
    BatteryEstimatorReset(&e);
    s.capacityPercent = 86;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_GAUGE, &s, time) == HDF_SUCCESS);
    assert(e.result.socPermille == 860);
    s.validMask &= ~BATTERY_CAPACITY;
    assert(BatteryEstimatorUpdate(&e, &p, BATTERY_ESTIMATOR_GAUGE, &s, time) == HDF_ERR_NOT_SUPPORT);
    puts("PASS estimator: signed current/charge conservation, rest correction, removal, gaps/suspend and gauge mode");
}

static struct BatteryChargePlan Evaluate(struct BatteryChargeController *c, const struct BatteryProfile *p,
    struct BatterySnapshot *s, struct BatteryInput *in, struct BatteryChargerFeedback *fb,
    struct BatteryLimitRequest *request, uint64_t time)
{
    struct BatteryChargePlan plan;
    s->sampledAtMs = in->sampledAtMs = fb->sampledAtMs = time;
    assert(BatteryChargeEvaluate(c, p, s, in, fb, request, time, &plan) == HDF_SUCCESS);
    return plan;
}

static void TestController(const struct BatteryProfile *profile)
{
    struct BatteryProfile p = *profile;
    struct BatteryChargeController c = {0};
    struct BatterySnapshot s = Sample(1000);
    struct BatteryInput in = {.onlineKnown = true, .online = false, .capabilityKnown = true,
        .sink = true, .maxCurrentUa = 600000, .voltageUv = 5000000};
    struct BatteryChargerFeedback fb = {.valid = true, .stage = BATTERY_STAGE_ACTIVE};
    struct BatteryLimitRequest request = {0};
    struct BatteryChargePlan plan;
    uint64_t time = 1000;
    int i;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, time);
    assert(plan.state == BATTERY_CHARGE_NO_INPUT && !plan.enable);
    in.online = true; s.currentUa = -74000; /* Charging permitted despite momentary net discharge. */
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.state == BATTERY_CHARGE_NORMAL && plan.reason == BATTERY_REASON_NONE &&
        plan.enable && plan.chargeCurrentUa == 1500000);
    request.chargeCurrentUa = 700000; request.inputCurrentUa = 300000; request.voltageUv = 4100000;
    in.maxCurrentUa = 500000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.inputCurrentUa == 300000 && plan.chargeCurrentUa == 700000 && plan.voltageUv == 4100000);
    memset(&request, 0, sizeof(request));
    s.voltageUv = 4150000;
    for (i = 0; i <= 15; ++i) {
        time += 2000;
        plan = Evaluate(&c, &p, &s, &in, &fb, &request, time);
    }
    assert(plan.state == BATTERY_CHARGE_TOP_OFF && plan.chargeCurrentUa == p.topOffCurrentUa);
    fb.stage = BATTERY_STAGE_DONE;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.state == BATTERY_CHARGE_FULL_WAIT && plan.enable);
    s.voltageUv = 3900000; fb.stage = BATTERY_STAGE_ACTIVE;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.state == BATTERY_CHARGE_NORMAL);
    s.temperatureDeciC = 0;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_COLD && !plan.enable);
    s.temperatureDeciC = 10;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_COLD);
    s.temperatureDeciC = 20;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.enable);
    s.temperatureDeciC = 450;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_HOT);
    s.temperatureDeciC = 430;
    fb.fault = true;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_FAULT && !plan.enable);
    fb.fault = false; in.capabilityKnown = false;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.state == BATTERY_CHARGE_WAIT_READY && !plan.enable);
    in.capabilityKnown = true; in.sink = false;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_INPUT && !plan.enable);
    in.sink = true; s.validMask &= ~BATTERY_TEMPERATURE;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.state == BATTERY_CHARGE_WAIT_READY);
    s.validMask |= BATTERY_TEMPERATURE; request.disable = true;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_USER);
    request.disable = false;
    assert(BatteryChargeEvaluate(&c, &p, &s, &in, &fb, &request,
        time + p.sampleMaxAgeMs + 1, &plan) == HDF_SUCCESS && !plan.enable);
    BatteryChargeControllerReset(&c);
    p.prechargeTimeoutMs = 5000; p.chargeTimeoutMs = 20000;
    s.voltageUv = 2800000;
    for (i = 0; i < 4; ++i) {
        time += 2000;
        plan = Evaluate(&c, &p, &s, &in, &fb, &request, time);
        if (i == 0) { assert(plan.state == BATTERY_CHARGE_PRECHARGE && plan.chargeCurrentUa == 120000); }
    }
    assert(plan.reason == BATTERY_REASON_PRECHARGE_TIMEOUT && !plan.enable);
    s.voltageUv = 3800000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_PRECHARGE_TIMEOUT); /* Latched until detach. */
    in.online = false;
    (void)Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    in.online = true;
    for (i = 0; i < 12; ++i) {
        time += 2000;
        plan = Evaluate(&c, &p, &s, &in, &fb, &request, time);
    }
    assert(plan.reason == BATTERY_REASON_CHARGE_TIMEOUT && !plan.enable);
    BatteryChargeControllerReset(&c);
    p = *profile;
    p.topOffHoldMs = 6000;
    s.voltageUv = 4150000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, time += 2000);
    assert(plan.state == BATTERY_CHARGE_NORMAL);
    s.validMask &= ~BATTERY_TEMPERATURE;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, time += 2000);
    assert(!plan.enable);
    s.validMask |= BATTERY_TEMPERATURE;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, time += 4000);
    assert(plan.state == BATTERY_CHARGE_NORMAL); /* Missing data interrupted the hold. */
    for (i = 0; i < 3; ++i) {
        plan = Evaluate(&c, &p, &s, &in, &fb, &request, time += 2000);
    }
    assert(plan.state == BATTERY_CHARGE_TOP_OFF);
    s.voltageUv = 2400000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_UNDERVOLTAGE && !plan.enable);
    s.voltageUv = 4300000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_OVERVOLTAGE && !plan.enable);
    s.voltageUv = 3800000; in.voltageUv = 9000000;
    plan = Evaluate(&c, &p, &s, &in, &fb, &request, ++time);
    assert(plan.reason == BATTERY_REASON_INPUT && !plan.enable);
    puts("PASS charge policy: input/minimum limits, precharge, CC/top-off/full/recharge, temperature hysteresis,");
    puts("  missing/stale data, faults, user stop, sink role and latched charge timeouts");
}

struct MockBackend {
    struct BatterySnapshot sample;
    struct BatterySnapshot chargerSensors;
    struct BatteryInput input;
    struct BatteryChargerFeedback feedback;
    int reads, writes, stops, failApply, failRead, failGauge;
    int32_t rechargeAdjustmentUv;
    bool excessiveReadback;
    bool missingTerminationReadback;
    bool failCharger;
    bool staleFeedback;
    bool failTemperature;
    bool unhealthy;
    int healthChecks;
    uint64_t lastCycleMs;
};
static int32_t MockGauge(void *context, struct BatteryDeviceSample *result)
{
    struct MockBackend *b = context;
    if (b->failGauge) { return HDF_ERR_IO; }
    result->snapshot = b->sample;
    result->snapshot.validMask &= BATTERY_GAUGE_FIELDS;
    return HDF_SUCCESS;
}
static int32_t MockCharger(void *context, struct BatteryDeviceSample *result)
{
    struct MockBackend *backend = context;
    struct BatterySnapshot *sample = &result->snapshot;
    ++backend->reads;
    assert(!result->input.onlineKnown && BatteryFeedbackFields(&result->feedback) == 0);
    if (backend->failCharger) {
        return HDF_ERR_IO;
    }
    *sample = backend->sample;
    sample->validMask &= BATTERY_CHARGER_V2_FIELDS | BATTERY_INPUT_LIMITS;
    sample->validMask |= backend->chargerSensors.validMask;
    sample->temperatureDeciC = backend->chargerSensors.temperatureDeciC;
    sample->health = backend->chargerSensors.health;
    backend->lastCycleMs = result->sampledAtMs;
    result->input = backend->input;
    result->feedback = backend->feedback;
    result->input.sampledAtMs = result->feedback.sampledAtMs = result->sampledAtMs;
    if (backend->staleFeedback) {
        result->feedback.sampledAtMs = 0;
    }
    /* Even a late error after filling all fields must discard the entire role. */
    return backend->failRead ? HDF_ERR_IO : HDF_SUCCESS;
}
static int32_t MockApply(void *context, const struct BatteryChargePlan *plan, struct BatteryChargePlan *actual)
{
    struct MockBackend *b = context;
    ++b->writes;
    if (!plan->enable) { ++b->stops; }
    if (b->failApply) { b->failApply = 0; return HDF_ERR_IO; }
    *actual = *plan;
    if (plan->enable) {
        actual->rechargeDropUv = (int32_t)plan->rechargeDropUv + b->rechargeAdjustmentUv;
        if (b->excessiveReadback) {
            actual->inputCurrentUa += 100000;
        }
        if (b->missingTerminationReadback) {
            actual->terminationCurrentUa = 0;
        }
    }
    return HDF_SUCCESS;
}
static const struct BatteryOps gaugeOps = {.read = MockGauge};
static const struct BatteryOps chargerOps = {.read = MockCharger};
static const struct BatteryChargerOps backendOps = {
    .apply = MockApply, .programmableLimits = BATTERY_OPTIONAL_LIMITS,
};

static struct BatteryManagementStatus Tick(void)
{
    struct BatteryManagementStatus status;
    nowMs += 2000;
    assert(BatteryManagerSample());
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.sampledAtMs == nowMs);
    return status;
}

static int32_t MockTemperature(void *context, int32_t *temperatureDeciC)
{
    struct MockBackend *b = context;
    *temperatureDeciC = b->chargerSensors.temperatureDeciC;
    return b->failTemperature ? HDF_ERR_IO : HDF_SUCCESS;
}

static bool MockHealthy(void *context)
{
    struct MockBackend *b = context;
    ++b->healthChecks;
    return !b->unhealthy;
}

static void TestPolicyContextIsolation(struct BatteryManagementConfig config)
{
    struct BatteryStandardPolicyContext first = {0}, second = {0};
    struct BatterySnapshot sample = Sample(nowMs);
    struct BatteryInput input = {.onlineKnown = true, .online = true, .capabilityKnown = true, .sink = true,
        .maxCurrentUa = 500000, .voltageUv = 5000000, .sampledAtMs = nowMs};
    struct BatteryChargerFeedback feedback = {.valid = true, .stage = BATTERY_STAGE_ACTIVE, .sampledAtMs = nowMs};
    struct BatteryLimitRequest request = {0};
    struct BatteryChargePlan plan;
    struct BatteryPolicyCycle cycle = {
        .config = &config, .sample = &sample, .freshGauge = &sample, .input = &input,
        .feedback = &feedback, .request = &request, .nowMs = nowMs,
    };
    config.policy = &g_batteryStandardPolicy;
    config.policyContext = &first;
    sample.temperatureDeciC = config.profile.hotDeciC;
    BatteryPolicyEvaluate(&cycle, &plan);
    assert(!plan.enable && plan.reason == BATTERY_REASON_HOT);

    /* Only the first controller entered the hot hysteresis band. */
    sample.temperatureDeciC--;
    config.policyContext = &second;
    BatteryPolicyEvaluate(&cycle, &plan);
    assert(plan.enable);
    config.policyContext = &first;
    BatteryPolicyEvaluate(&cycle, &plan);
    assert(!plan.enable && plan.reason == BATTERY_REASON_HOT);
    config.policy->reset(&first);
    BatteryPolicyEvaluate(&cycle, &plan);
    assert(plan.enable);
    puts("PASS policy context: temperature hysteresis and reset are isolated");
}

static void TestOptionalProtection(struct BatteryManagementConfig config, const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *gaugeNode = Node(root, "wukong100_ump9620_fgu");
    const struct DeviceResourceNode *chargerNode = Node(root, "wukong100_sc8960x_charger");
    struct MockBackend b = {.sample = Sample(0),
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true,
            .sink = true, .maxCurrentUa = 500000, .voltageUv = 5000000},
        .feedback = {.validFields = BATTERY_FEEDBACK_STAGE, .stage = BATTERY_STAGE_ACTIVE}};
    const struct BatteryOps sensor = {.read = MockGauge, .readTemperature = MockTemperature};
    struct BatteryChargerOps checked = backendOps;
    struct BatteryManagementStatus status;
    struct BatterySnapshot snapshot;
    int owner;
    config.mode = BATTERY_MANAGEMENT_CONTROL;
    config.profileVerified = true;
    b.sample.validMask &= ~BATTERY_TEMPERATURE;
    assert(BatteryRegister(BATTERY_GAUGE, gaugeNode, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    assert(Tick().applied.enable && b.healthChecks == 0);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && !(snapshot.validMask & BATTERY_TEMPERATURE));
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_FAULT) == HDF_SUCCESS);
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_CHARGE_CHANGED) == HDF_SUCCESS && !queuedDelay);
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_FAULT && status.appliedKnown && !status.applied.enable);
    assert(Tick().applied.enable); /* A transient event cannot require an unsupported fault register. */
    b.feedback.validFields = 0;
    assert(!Tick().applied.enable); /* Stage is still required. */
    b.feedback.validFields = BATTERY_FEEDBACK_STAGE;
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    BatteryUnregister(BATTERY_CHARGER, &b);
    BatteryUnregister(BATTERY_GAUGE, &b);

    b.sample.validMask |= BATTERY_TEMPERATURE;
    checked.isChargeHealthy = MockHealthy;
    assert(BatteryRegister(BATTERY_GAUGE, gaugeNode, &sensor, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&checked, &b) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    b.chargerSensors.temperatureDeciC = config.profile.hotDeciC;
    assert(Tick().requested.reason == BATTERY_REASON_HOT && b.healthChecks == 1);
    b.chargerSensors.temperatureDeciC = 220;
    assert(Tick().applied.enable);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.temperatureDeciC == 220);
    b.failTemperature = true;
    assert(!Tick().applied.enable);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && (snapshot.validMask & BATTERY_VOLTAGE) &&
        !(snapshot.validMask & BATTERY_TEMPERATURE));
    b.failTemperature = false;
    b.unhealthy = true;
    assert(Tick().requested.reason == BATTERY_REASON_FAULT);
    b.unhealthy = false;
    b.feedback.validFields |= BATTERY_FEEDBACK_FAULT;
    b.feedback.fault = true;
    assert(Tick().requested.reason == BATTERY_REASON_FAULT);
    b.feedback.fault = false;
    assert(Tick().applied.enable);
    b.failRead = 1;
    assert(!Tick().applied.enable && b.healthChecks == 6);
    b.failRead = 0;
    nowMs += config.profile.sampleMaxAgeMs + 1;
    b.staleFeedback = true;
    assert(Tick().requested.reason == BATTERY_REASON_DATA);
    b.staleFeedback = false;
    assert(Tick().applied.enable);
    nowMs += config.profile.sampleMaxAgeMs + 1;
    BatteryManagerSuspend();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown && !status.applied.enable);
    BatteryManagerResume();
    assert(Tick().applied.enable);
    struct BatteryLimitRequest disable = {.disable = true};
    assert(BatteryManagementSetLimit(&disable) == HDF_SUCCESS);
    assert(Tick().requested.reason == BATTERY_REASON_USER);
    b.failApply = 1;
    assert(BatteryManagementStop(&owner) == HDF_ERR_IO);
    assert(BatteryManagementStart(&config, &owner) == HDF_ERR_DEVICE_BUSY);
    assert(BatteryManagerSample());
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    uint64_t sequence;
    assert(BatteryGetDeviceCount(true) == 2 && BatteryGetSequence(&sequence) == HDF_SUCCESS &&
        sequence == snapshot.sequence);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && !status.appliedKnown &&
        status.requested.state == BATTERY_CHARGE_WAIT_READY);
    assert(Tick().applied.enable);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    BatteryUnregister(BATTERY_CHARGER, &b);
    BatteryUnregister(BATTERY_GAUGE, &b);
    puts("PASS optional protection: no providers, sensor failure, health veto, stale suspend and stop retry");
}

static void TestChargeLimitCommand(struct HdfDeviceObject *service, const struct MockBackend *backend)
{
    struct HdfDeviceIoClient client = {.device = service};
    struct HdfSBuf *data = HdfSbufObtainDefaultSize();
    struct BatteryLimitRequest limit = {.chargeCurrentUa = 600000, .inputCurrentUa = 200000, .voltageUv = 4100000};
    struct BatteryManagementStatus status;
    int writesBefore = backend->writes;
    int queuedBefore = queued;

    assert(data && BatteryWriteLimitRequest(data, &limit));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_SUCCESS);
    assert(queued == queuedBefore + 1 && backend->writes == writesBefore);
    status = Tick();
    assert(status.appliedKnown && status.applied.enable && status.applied.chargeCurrentUa == 600000 &&
        status.applied.inputCurrentUa == 200000 && status.applied.voltageUv == 4100000);

    queuedBefore = queued;
    HdfSbufFlush(data);
    assert(HdfSbufWriteUint32(data, HDF_BATTERY_VERSION));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_ERR_INVALID_PARAM);
    HdfSbufFlush(data);
    assert(HdfSbufWriteUint32(data, HDF_BATTERY_VERSION) && HdfSbufWriteUint32(data, 2) &&
        HdfSbufWriteUint32(data, 0) && HdfSbufWriteUint32(data, 0) && HdfSbufWriteUint32(data, 0));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_ERR_INVALID_PARAM);
    HdfSbufFlush(data);
    limit.voltageUv = 4500001;
    assert(BatteryWriteLimitRequest(data, &limit));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_ERR_INVALID_PARAM);
    assert(queued == queuedBefore && Tick().applied.inputCurrentUa == 200000);

    HdfSbufFlush(data);
    limit = (struct BatteryLimitRequest){.disable = true};
    assert(BatteryWriteLimitRequest(data, &limit));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_SUCCESS);
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_USER && status.appliedKnown && !status.applied.enable);
    HdfSbufFlush(data);
    limit = (struct BatteryLimitRequest){0};
    assert(BatteryWriteLimitRequest(data, &limit));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, data, NULL) == HDF_SUCCESS);
    status = Tick();
    assert(status.appliedKnown && status.applied.enable && status.applied.inputCurrentUa == 500000);
    HdfSbufRecycle(data);
    puts("PASS charge limit IPC: async submission, validation, control, disable and clear");
}

static void TestRuntime(struct BatteryManagementConfig config, const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *gaugeNode = Node(root, "wukong100_ump9620_fgu");
    const struct DeviceResourceNode *chargerNode = Node(root, "wukong100_sc8960x_charger");
    struct HdfDeviceObject service = {0};
    struct MockBackend b = {.sample = Sample(0),
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true,
            .sink = true, .maxCurrentUa = 500000, .voltageUv = 5000000},
        .feedback = {.valid = true, .stage = BATTERY_STAGE_ACTIVE}};
    struct BatteryManagementStatus status;
    struct BatterySnapshot published;
    struct BatteryChargerOps fixedLimitsOps = backendOps;
    struct BatteryLimitRequest limit = {.disable = true};
    struct HdfSBuf *request, *reply;
    uint32_t version, mode, valid;
    int beforeEvents, beforeWrites, other;
    unsigned afterStart, afterFirst;
    config.diagnosticIntervalMs = 10000;
    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_GAUGE, gaugeNode, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &other) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_ERR_DEVICE_BUSY);
    assert(BatteryManagementStart(&config, &service) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &other) == HDF_ERR_DEVICE_BUSY);
    afterStart = hostInfoLogs;
    status = Tick();
    assert(hostInfoLogs == afterStart + 3); /* First observation is visible immediately. */
    afterFirst = hostInfoLogs;
    assert(status.requested.enable && status.requested.inputCurrentUa == 500000);
    assert(status.estimate.socPermille == 500 && b.writes == 0 && !status.appliedKnown);
    assert(BatteryGetSnapshot(&published) == HDF_SUCCESS && published.capacityPercent == 80);
    beforeEvents = events;
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    status = Tick();
    assert(hostInfoLogs == afterFirst); /* A 2-second sample does not flood 10-second diagnostics. */
    assert(status.requested.reason == BATTERY_REASON_USER && b.writes == 0 && events > beforeEvents);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    b.sample.validMask &= ~BATTERY_TEMPERATURE;
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_WAIT_READY);
    b.sample.validMask |= BATTERY_TEMPERATURE;
    request = HdfSbufObtainDefaultSize(); reply = HdfSbufObtainDefaultSize();
    assert(request && reply);
    assert(BatteryDispatch(NULL, -1, request, reply) == HDF_ERR_NOT_SUPPORT);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION + 1));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_MANAGEMENT, request, reply) == HDF_ERR_INVALID_PARAM);
    HdfSbufFlush(request);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_MANAGEMENT, request, reply) == HDF_SUCCESS);
    assert(HdfSbufReadUint32(reply, &version) && version == HDF_BATTERY_VERSION);
    assert(HdfSbufReadUint32(reply, &mode) && mode == BATTERY_MANAGEMENT_OBSERVE);
    assert(HdfSbufReadUint32(reply, &valid) && valid == 1);
    HdfSbufRecycle(request); HdfSbufRecycle(reply);
    assert(BatteryManagementStop(&other) == HDF_ERR_INVALID_OBJECT && b.writes == 0);
    assert(BatteryManagementStop(&service) == HDF_SUCCESS && b.writes == 0);
    config.mode = BATTERY_MANAGEMENT_CONTROL;
    assert(BatteryManagementStart(&config, &service) == HDF_ERR_INVALID_PARAM);
    config.profileVerified = true;
    b.rechargeAdjustmentUv = 50000;
    assert(BatteryManagementStart(&config, &service) == HDF_SUCCESS);
    status = Tick();
    assert(b.writes == 1 && status.appliedKnown && status.applied.enable && status.applyError == HDF_SUCCESS);
    assert(status.applied.rechargeDropUv == status.requested.rechargeDropUv + 50000);
    b.rechargeAdjustmentUv = 0;
    TestChargeLimitCommand(&service, &b);
    b.sample.validMask &= ~BATTERY_TEMPERATURE;
    b.chargerSensors.validMask = BATTERY_TEMPERATURE | BATTERY_HEALTH;
    b.chargerSensors.temperatureDeciC = config.profile.hotDeciC;
    b.chargerSensors.health = HDF_BATTERY_HEALTH_GOOD;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_HOT && !status.applied.enable);
    b.sample.validMask |= BATTERY_TEMPERATURE;
    b.chargerSensors.temperatureDeciC = b.sample.temperatureDeciC + 10;
    b.sample.health = HDF_BATTERY_HEALTH_OVERVOLTAGE;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_HEALTH && !status.applied.enable);
    assert(BatteryGetSnapshot(&published) == HDF_SUCCESS &&
        published.temperatureDeciC == b.chargerSensors.temperatureDeciC &&
        published.health == b.sample.health);
    b.sample.health = HDF_BATTERY_HEALTH_GOOD;
    b.failCharger = true;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_DATA && !status.applied.enable && status.estimate.valid);
    assert(BatteryGetSnapshot(&published) == HDF_SUCCESS && published.validMask == BATTERY_GAUGE_V2_FIELDS &&
        published.capacityPercent == b.sample.capacityPercent && published.voltageUv == b.sample.voltageUv &&
        published.temperatureDeciC == b.sample.temperatureDeciC);
    b.failCharger = false;
    status = Tick();
    assert(status.applied.enable);
    b.failRead = 1;
    status = Tick();
    assert(!status.requested.enable && status.appliedKnown && !status.applied.enable);
    b.failRead = 0; b.failGauge = 1;
    status = Tick();
    assert(!status.requested.enable && !status.estimate.valid);
    assert(BatteryGetSnapshot(&published) == HDF_SUCCESS &&
        published.validMask == (BATTERY_CHARGER_V2_FIELDS | BATTERY_CHARGER_SENSOR_FIELDS));
    b.failCharger = true;
    status = Tick();
    assert(!status.applied.enable && BatteryGetSnapshot(&published) == HDF_ERR_IO);
    b.failCharger = false;
    b.failGauge = 0;
    status = Tick();
    assert(status.requested.enable);
    b.failApply = 1;
    beforeWrites = b.writes;
    status = Tick();
    assert(b.writes == beforeWrites + 2 && status.requested.reason == BATTERY_REASON_ACTUATOR);
    assert(status.applyError == HDF_ERR_IO && status.appliedKnown && !status.applied.enable);
    status = Tick();
    assert(!status.requested.enable && status.applyError == HDF_ERR_IO);
    b.input.online = false;
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_NO_INPUT && !status.applied.enable);
    b.input.online = true;
    status = Tick();
    assert(status.applied.enable);
    b.excessiveReadback = true;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_ACTUATOR && !status.applied.enable);
    b.excessiveReadback = false;
    b.input.online = false;
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_NO_INPUT);
    b.input.online = true;
    b.rechargeAdjustmentUv = -50000;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_ACTUATOR && status.applyError == HDF_ERR_IO &&
        !status.applied.enable);
    b.rechargeAdjustmentUv = 0;
    b.input.online = false;
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_NO_INPUT);
    b.input.online = true;
    b.missingTerminationReadback = true;
    status = Tick();
    assert(status.requested.reason == BATTERY_REASON_ACTUATOR && status.applyError == HDF_ERR_IO &&
        !status.applied.enable);
    b.missingTerminationReadback = false;
    beforeWrites = b.writes;
    BatteryUnregister(BATTERY_CHARGER, &other);
    assert(b.writes == beforeWrites);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(b.writes == beforeWrites + 1);
    status = Tick();
    assert(!status.appliedKnown && status.applyError == HDF_ERR_NOT_SUPPORT);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    fixedLimitsOps.programmableLimits = 0;
    assert(BatteryRegisterChargerOps(&fixedLimitsOps, &b) == HDF_SUCCESS);
    b.missingTerminationReadback = true;
    b.rechargeAdjustmentUv = -50000;
    status = Tick();
    assert(status.requested.enable && status.requested.prechargeCurrentUa > 0 &&
        status.requested.terminationCurrentUa > 0 && status.requested.rechargeDropUv > 0);
    assert(status.appliedKnown && status.applied.enable && status.applyError == HDF_SUCCESS &&
        status.applied.prechargeCurrentUa == 0 && status.applied.terminationCurrentUa == 0 &&
        status.applied.rechargeDropUv == 0);
    assert(BatteryManagementStop(&service) == HDF_SUCCESS);
    config.mode = BATTERY_MANAGEMENT_OBSERVE;
    config.publishEstimate = true;
    assert(BatteryManagementStart(&config, &service) == HDF_SUCCESS);
    beforeWrites = b.writes;
    status = Tick();
    assert(BatteryGetSnapshot(&published) == HDF_SUCCESS && published.capacityPercent == 50 && b.writes == beforeWrites);
    BatteryUnregister(BATTERY_GAUGE, &b);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(!BatteryManagerSample());
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS);
    assert(!status.estimate.valid && !status.requested.enable);
    assert(BatteryManagementStop(&service) == HDF_SUCCESS);
    assert(!BatteryManagerSample());
    BatteryRelease(&service);
    assert(queued > 0 && BatteryManagementGetStatus(&status) == HDF_SUCCESS &&
        status.mode == BATTERY_MANAGEMENT_OBSERVE);
    puts("PASS runtime: HDF registration/sampling/events/service, observe makes zero writes, explicit SOC publication,");
    puts("  backend ownership, submit/withdraw, fail-closed execution/readback, retry latch and lifecycle cleanup");
    puts("  charger NTC/health, role failure isolation and programmable limit readback");
}

struct DeferredGauge {
    int preparations;
    int reads;
    int32_t prepareResult;
    int32_t readResult;
};

static int32_t PrepareGauge(void *context)
{
    struct DeferredGauge *gauge = context;
    ++gauge->preparations;
    return gauge->prepareResult;
}

static int32_t ReadDeferredGauge(void *context, struct BatteryDeviceSample *sample)
{
    struct DeferredGauge *gauge = context;
    ++gauge->reads;
    sample->snapshot.validMask = BATTERY_PRESENT;
    sample->snapshot.present = 0;
    return gauge->readResult;
}

static void TestDeviceReadiness(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *node = Node(root, "wukong100_ump9620_fgu");
    const struct BatteryOps deferred = {.read = ReadDeferredGauge, .prepare = PrepareGauge};
    const struct BatteryOps immediate = {.read = ReadDeferredGauge};
    struct DeferredGauge old = {0}, gauge = {0};
    struct BatteryDeviceInfo info;
    int before = queued;
    int32_t present;

    assert(BatteryRegister(BATTERY_GAUGE, node, &immediate, &old) == HDF_SUCCESS);
    assert(queued == before && !BatteryManagerSample() && old.reads == 0);
    BatteryUnregister(BATTERY_GAUGE, &old);
    assert(BatteryRegister(BATTERY_GAUGE, node, &immediate, &gauge) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &old) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &gauge) == HDF_ERR_INVALID_OBJECT);
    assert(!BatteryManagerSample() && gauge.reads == 0);
    BatteryManagerSuspend();
    assert(BatteryDeviceReady(BATTERY_GAUGE, &gauge) == HDF_SUCCESS);
    assert(queued == before && !BatteryManagerSample() && gauge.reads == 0);
    BatteryManagerResume();
    assert(BatteryDeviceReady(BATTERY_GAUGE, &gauge) == HDF_SUCCESS && queued == before + 1);
    assert(BatteryGetDeviceCount(true) == 0);
    assert(BatteryManagerSample() && gauge.reads == 1 && BatteryGetDeviceCount(true) == 1);
    assert(BatteryGetPresent(&present) == HDF_SUCCESS && present == 0);
    BatteryUnregister(BATTERY_GAUGE, &gauge);

    gauge = (struct DeferredGauge){.prepareResult = HDF_ERR_DEVICE_BUSY};
    assert(BatteryRegister(BATTERY_GAUGE, node, &deferred, &gauge) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &gauge) == HDF_ERR_NOT_SUPPORT);
    assert(BatteryManagerSample() && gauge.preparations == 1 && gauge.reads == 0);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_REGISTERED);
    gauge.prepareResult = HDF_ERR_IO;
    nowMs += 1000;
    assert(BatteryManagerSample() && gauge.reads == 0);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_ERROR);
    gauge.prepareResult = HDF_SUCCESS;
    nowMs += 2000;
    assert(BatteryManagerSample() && BatteryManagerSample());
    assert(gauge.preparations == 3 && gauge.reads == 2 && BatteryGetDeviceCount(true) == 1);
    gauge.readResult = HDF_ERR_INVALID_OBJECT;
    assert(BatteryManagerSample() && BatteryGetDeviceCount(true) == 0);
    gauge.prepareResult = HDF_ERR_DEVICE_BUSY;
    nowMs += 500;
    assert(BatteryManagerSample() && gauge.preparations == 4 && gauge.reads == 3);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_OFFLINE);
    gauge.readResult = HDF_SUCCESS;
    gauge.prepareResult = HDF_SUCCESS;
    assert(BatterySourceChanged(BATTERY_GAUGE, &old) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryManagerSampleAndPlan() == 1000 && gauge.preparations == 4);
    assert(BatterySourceChanged(BATTERY_GAUGE, &gauge) == HDF_SUCCESS);
    assert(BatteryManagerSample() && gauge.preparations == 5 && gauge.reads == 4);
    BatteryUnregister(BATTERY_GAUGE, &gauge);

    gauge.prepareResult = HDF_ERR_INVALID_OBJECT;
    assert(BatteryRegister(BATTERY_GAUGE, node, &deferred, &gauge) == HDF_SUCCESS);
    assert(!BatteryManagerSample() && !BatteryManagerSample());
    assert(gauge.preparations == 6 && gauge.reads == 4);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_ERROR);
    BatteryUnregister(BATTERY_GAUGE, &gauge);
    puts("PASS readiness: owner, suspend, deferred retry, no cell, provider replacement and terminal failure");
}

static void TestWaitingCharger(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *node = Node(root, "wukong100_sc8960x_charger");
    struct MockBackend charger = {.sample = Sample(0)};
    struct BatteryManagementConfig config;
    int owner;
    int before = queued;

    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    assert(config.mode == BATTERY_MANAGEMENT_CONTROL);
    assert(BatteryRegister(BATTERY_CHARGER, node, &chargerOps, &charger) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &charger) == HDF_SUCCESS && queued == before);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    assert(!BatteryManagerSample());
    BatteryManagerSuspend();
    BatteryManagerResume();
    assert(!BatteryManagerSample());
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    BatteryUnregister(BATTERY_CHARGER, &charger);
    assert(charger.reads == 0 && charger.writes == 0);
    puts("PASS waiting charger: no sampling or actuator calls during control, suspend or removal");
}

static int32_t TestSamplingEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    assert(input->snapshot->devices[BATTERY_GAUGE].state == BATTERY_DEVICE_READY);
    assert(input->nowMs == nowMs && input->defaultIntervalMs == 1200);
    plan->intervalMs = *(uint32_t *)context;
    assert(input->management != NULL);
    return plan->intervalMs == 999 ? HDF_FAILURE : HDF_SUCCESS;
}

static void TestScheduler(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *node = Node(root, "wukong100_ump9620_fgu");
    struct HdfDeviceObject service = {.property = Node(root, "bad_schedule")};
    struct MockBackend gauge = {.sample = Sample(0)};
    struct BatteryManagementConfig config;
    const struct BatterySamplingPolicyOps policy = {.name = "test", .evaluate = TestSamplingEvaluate};
    uint32_t customDelay = 500;
    struct BatterySamplingConfig custom = {.policy = &policy, .policyContext = &customDelay, .defaultIntervalMs = 1200};
    int owner;
    assert(BatteryManagerSampleAndPlan() == 0);
    assert(BatteryRegister(BATTERY_GAUGE, node, &gaugeOps, &gauge) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &gauge) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 2000);
    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_ERR_INVALID_PARAM);
    BatteryRelease(&service);
    service.property = Node(root, "sample_only");
    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 3500);
    assert(BatterySamplingStart(&custom, &owner) == HDF_ERR_DEVICE_BUSY);
    BatteryRelease(&service);
    assert(BatteryManagerSampleAndPlan() == 2000);
    assert(BatteryManagementParseConfig(Node(root, "schedule"), &config) == HDF_SUCCESS);
    assert(config.sampling.defaultIntervalMs == 6000);
    config.sampling.defaultIntervalMs = 1;
    assert(BatteryManagementStart(&config, &owner) == HDF_ERR_INVALID_PARAM);
    config.sampling.defaultIntervalMs = 6000;
    config.profile.integrationMaxGapMs = 5000;
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 4000); /* 80% of the integration window. */
    assert(BatterySamplingStart(&custom, &owner) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 500);
    customDelay = 0;
    assert(BatteryManagerSampleAndPlan() == 1200); /* Invalid result cannot stop the timer. */
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    customDelay = 999;
    assert(BatteryManagerSampleAndPlan() == 1200); /* Callback error falls back to the configured period. */
    assert(BatterySamplingStop(&service) == HDF_ERR_INVALID_OBJECT);
    BatteryManagerSuspend();
    assert(BatteryManagerSampleAndPlan() == 0);
    BatteryManagerResume();
    assert(BatterySamplingStop(&owner) == HDF_SUCCESS && BatteryManagerSampleAndPlan() == 2000);
    BatteryUnregister(BATTERY_GAUGE, &gauge);
    assert(BatteryManagerSampleAndPlan() == 0);
    puts("PASS scheduler: observer HCS, managed interval, custom override, fallback, freshness, suspend and idle");
}

struct CustomTiming {
    uint32_t resets;
    uint32_t events;
    uint32_t sources;
    uint32_t delay;
};

static void CustomSamplingReset(void *context)
{
    struct CustomTiming *timing = context;
    ++timing->resets;
}

static int32_t CustomSamplingEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    struct CustomTiming *timing = context;
    timing->events = input->pendingEvents;
    timing->sources = input->eventSourceMask;
    plan->intervalMs = timing->delay;
    return timing->delay == 999 ? HDF_FAILURE : HDF_SUCCESS;
}

static void TestCustomEvents(const struct DeviceResourceNode *root)
{
    const struct BatterySamplingPolicyOps custom = {
        .name = "product", .evaluate = CustomSamplingEvaluate, .reset = CustomSamplingReset,
    };
    struct CustomTiming timing = {.delay = 3600};
    struct BatteryManagementConfig config;
    struct HdfDeviceObject service = {0};
    struct MockBackend b = {.sample = Sample(0)};
    int owner, before;
    int32_t voltage;
    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_SUCCESS);
    assert(BatteryManagementParseConfig(Node(root, "custom_schedule"), &config) == HDF_SUCCESS);
    assert(config.sampling.policy == &g_batteryCustomSamplingPolicy);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "wukong100_ump9620_fgu"), &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "wukong100_sc8960x_charger"), &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 1800); /* No product implementation yet. */
    assert(BatteryRegisterCustomSamplingPolicy(&custom, &timing) == HDF_SUCCESS);
    assert(BatteryRegisterCustomSamplingPolicy(&custom, &timing) == HDF_ERR_DEVICE_BUSY);
    assert(BatteryManagerSampleAndPlan() == 3600 && timing.resets == 1);
    timing.delay = 999;
    assert(BatteryManagerSampleAndPlan() == 1800);
    timing.delay = 3600;
    assert(BatteryReportEvent(BATTERY_GAUGE, &owner, BATTERY_EVENT_TEMPERATURE) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryReportEvent(BATTERY_GAUGE, &b, BATTERY_EVENT_RESUME) == HDF_ERR_INVALID_PARAM);
    assert(BatteryReportEvent(BATTERY_GAUGE, &b, BATTERY_EVENT_CAPACITY_CHANGED) == HDF_SUCCESS && queuedDelay == 30);
    nowMs += 20;
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_CHARGE_CHANGED) == HDF_SUCCESS && queuedDelay == 80);
    nowMs += 60;
    assert(BatteryReportEvent(BATTERY_GAUGE, &b, BATTERY_EVENT_TEMPERATURE) == HDF_SUCCESS && queuedDelay == 80);
    nowMs += 60;
    assert(BatteryReportEvent(BATTERY_GAUGE, &b, BATTERY_EVENT_TEMPERATURE) == HDF_SUCCESS && queuedDelay == 40);
    nowMs += 40;
    assert(BatteryManagerSampleAndPlan() == 3600 && timing.sources == 3);
    assert(timing.events == (BATTERY_EVENT_CAPACITY_CHANGED | BATTERY_EVENT_CHARGE_CHANGED | BATTERY_EVENT_TEMPERATURE));
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_INPUT_ATTACHED) == HDF_SUCCESS && !queuedDelay);
    assert(BatteryManagerSampleAndPlan() == 250 && (timing.events & BATTERY_EVENT_INPUT_ATTACHED));
    nowMs += 250;
    assert(BatteryManagerSampleAndPlan() == 3600 && timing.events == BATTERY_EVENT_INPUT_CHANGED);
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_FAULT) == HDF_SUCCESS && !queuedDelay);
    assert(BatteryReportEvent(BATTERY_GAUGE, &b, BATTERY_EVENT_TEMPERATURE) == HDF_SUCCESS && !queuedDelay);
    assert(BatteryManagerSampleAndPlan() == 3600 && (timing.events & BATTERY_EVENT_FAULT));
    before = events;
    assert(BatteryManagerSample() && !timing.events && events == before + 1); /* Protection cleared. */

    before = events;
    b.sample.voltageUv += 3000;
    assert(BatteryManagerSample() && events == before);
    assert(BatteryGetVoltageUv(&voltage) == HDF_SUCCESS && voltage == b.sample.voltageUv);
    b.sample.voltageUv += 2000;
    assert(BatteryManagerSample() && events == before + 1);
    b.sample.voltageUv++;
    nowMs += 4000;
    assert(BatteryManagerSampleAndPlan() == 1000 && events == before + 1);
    nowMs += 1000;
    assert(BatteryManagerSample() && events == before + 2);
    failNotify = true;
    b.sample.capacityPercent--;
    assert(BatteryManagerSample() && events == before + 3);
    failNotify = false;
    assert(BatteryManagerSample() && events == before + 4);
    assert(BatteryManagerSample() && events == before + 4);
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_INPUT_ATTACHED) == HDF_SUCCESS);
    assert(BatteryReportEvent(BATTERY_CHARGER, &b, BATTERY_EVENT_FAULT) == HDF_SUCCESS);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "wukong100_sc8960x_charger"), &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 3600 && !(timing.events & BATTERY_EVENT_FAULT));
    assert(BatteryUnregisterCustomSamplingPolicy(&custom, &owner) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryUnregisterCustomSamplingPolicy(&custom, &timing) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 1800);
    BatteryUnregister(BATTERY_CHARGER, &b);
    BatteryUnregister(BATTERY_GAUGE, &b);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    BatteryRelease(&service);
    puts("PASS custom HCS, late registration, coalescing, alarm priority, recheck, thresholds and notification retry");
}

static void TestAdaptive(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *node = Node(root, "wukong100_ump9620_fgu");
    struct BatteryManagementConfig config;
    struct BatteryManagementStatus status;
    struct MockBackend b = {.sample = Sample(0)};
    const int32_t levels[] = {80, 15, 16, 5, 7, 8, 17, 18, 0};
    const uint32_t intervals[] = {4500, 2000, 2000, 1000, 1000, 2000, 2000, 4500, 1000};
    int owner;
    assert(BatteryManagementParseConfig(Node(root, "unsafe_control"), &config) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementParseConfig(Node(root, "gauge_only"), &config) == HDF_SUCCESS);
    assert(config.policy == &g_batteryMonitorPolicy && config.sampling.policy == &g_batteryAdaptiveSamplingPolicy);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 0 && BatteryManagementGetStatus(&status) == HDF_SUCCESS);
    assert(status.mode == BATTERY_MANAGEMENT_OBSERVE && !status.estimate.valid && !status.requested.enable);
    assert(BatteryRegister(BATTERY_GAUGE, node, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    b.sample.currentUa = -100000;
    for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        b.sample.capacityPercent = levels[i];
        assert(BatteryManagerSampleAndPlan() == intervals[i]);
        assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.estimate.valid &&
            status.estimate.socPermille == levels[i] * 10 && !status.requested.enable);
        nowMs += intervals[i];
    }
    b.sample.validMask = BATTERY_VOLTAGE;
    assert(BatteryManagerSampleAndPlan() == 2000); /* Missing capacity is not zero. */
    b.sample.validMask = BATTERY_PRESENT;
    b.sample.present = 0;
    assert(BatteryManagerSampleAndPlan() == 5000);
    BatteryUnregister(BATTERY_GAUGE, &b);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);

    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    assert(config.sampling.policy == &g_batteryAdaptiveSamplingPolicy);
    config.profile.topOffHoldMs = 3250;
    config.profile.prechargeTimeoutMs = 1500;
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    b.sample = Sample(0);
    b.input = (struct BatteryInput){.onlineKnown = true, .online = true, .capabilityKnown = true,
        .sink = true, .maxCurrentUa = 500000, .voltageUv = 5000000};
    b.feedback = (struct BatteryChargerFeedback){.valid = true, .stage = BATTERY_STAGE_ACTIVE};
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "wukong100_sc8960x_charger"), &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryManagerSampleAndPlan() == 2000 && BatteryManagementGetStatus(&status) == HDF_SUCCESS &&
        !status.applied.enable && !status.estimate.valid);
    assert(BatteryRegister(BATTERY_GAUGE, node, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    b.sample.voltageUv = 2800000;
    assert(BatteryManagerSampleAndPlan() == 1000);
    nowMs += 1000;
    assert(BatteryManagerSampleAndPlan() == 500);
    b.sample.voltageUv = 3800000;
    assert(BatteryManagerSampleAndPlan() == 2000);
    b.sample.voltageUv = 4390000;
    assert(BatteryManagerSampleAndPlan() == 2000);
    nowMs += 2000;
    assert(BatteryManagerSampleAndPlan() == 1250);
    nowMs += 1250;
    assert(BatteryManagerSampleAndPlan() == 1000);
    b.feedback.stage = BATTERY_STAGE_DONE;
    b.sample.status = HDF_BATTERY_STATUS_FULL;
    b.sample.currentUa = 0;
    assert(BatteryManagerSampleAndPlan() == 2000); /* Early confirmation takes priority. */
    nowMs += 2000;
    assert(BatteryManagerSampleAndPlan() == 5000);
    b.feedback.fault = true;
    assert(BatteryManagerSampleAndPlan() == 2000);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && !status.applied.enable);
    BatteryUnregister(BATTERY_GAUGE, &b);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    puts("PASS adaptive: no devices, gauge only, charger only, hysteresis, precharge, top-off, full and protection");
}

static void TestSlotBackoff(const struct DeviceResourceNode *root)
{
    const struct BatteryOps deferred = {.read = ReadDeferredGauge, .prepare = PrepareGauge};
    struct DeferredGauge gauge = {.prepareResult = HDF_ERR_DEVICE_BUSY};
    struct MockBackend charger = {.sample = Sample(0)};
    const uint32_t delays[] = {1000, 2000, 4000, 8000, 16000, 30000, 30000};
    const uint32_t errors[] = {500, 1000, 2000, 4000, 8000, 8000};
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "wukong100_ump9620_fgu"), &deferred, &gauge) == HDF_SUCCESS);
    for (size_t i = 0; i < sizeof(delays) / sizeof(delays[0]); ++i) {
        assert(BatteryManagerSampleAndPlan() == delays[i]);
        nowMs += delays[i];
    }
    gauge.prepareResult = HDF_SUCCESS;
    assert(BatteryManagerSampleAndPlan() == 2000 && gauge.reads == 1);
    gauge.readResult = HDF_ERR_IO;
    for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i) {
        assert(BatteryManagerSampleAndPlan() == errors[i]);
        nowMs += errors[i];
    }
    gauge.readResult = HDF_SUCCESS;
    assert(BatteryManagerSampleAndPlan() == 2000);
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "wukong100_sc8960x_charger"), &chargerOps,
        &charger) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &charger) == HDF_SUCCESS);
    gauge.readResult = HDF_ERR_IO;
    assert(BatteryManagerSampleAndPlan() == 500 && charger.reads == 1);
    nowMs += 500;
    assert(BatteryManagerSampleAndPlan() == 1000 && charger.reads == 1);
    nowMs += 1000;
    assert(BatteryManagerSampleAndPlan() == 500 && charger.reads == 1);
    nowMs += 500;
    assert(BatteryManagerSampleAndPlan() == 1500 && charger.reads == 2);
    gauge.readResult = HDF_SUCCESS;
    nowMs += 1500;
    assert(BatteryManagerSampleAndPlan() == 2000 && charger.reads == 3 && BatteryGetDeviceCount(true) == 2);
    BatteryUnregister(BATTERY_GAUGE, &gauge);
    BatteryUnregister(BATTERY_CHARGER, &charger);
    assert(!BatteryManagerSample());
    puts("PASS backoff: independent deadlines, retry caps, no duplicate peer read and recovery");
}

static void TestDeviceIdentity(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *gauge = Node(root, "wukong100_ump9620_fgu");
    const struct DeviceResourceNode *charger = Node(root, "wukong100_sc8960x_charger");
    const struct DeviceResourceNode *wrong = Node(root, "wrong_gauge");
    struct BatteryManagementConfig config;
    struct BatteryRelationship binding;
    struct BatteryDeviceInfo info;
    struct BatterySnapshot snapshot;
    struct MockBackend b = {.sample = Sample(0)};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    struct HdfSBuf *reply = HdfSbufObtainDefaultSize();
    enum BatteryRole role;
    uint32_t version;
    int owner;
    assert(request && reply && BatteryGetDeviceCount(false) == 0);
    for (version = HDF_BATTERY_VERSION; version <= HDF_BATTERY_DEVICE_SNAPSHOT_VERSION; ++version) {
        assert(HdfSbufWriteUint32(request, version));
    }
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && !snapshot.validMask &&
        snapshot.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_EMPTY);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "no_id"), &gaugeOps, &b) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "zero_id"), &gaugeOps, &b) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, charger, &gaugeOps, &b) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseRelationship(Node(root, "wrong_role"), &binding) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_GAUGE, wrong, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &owner) == HDF_ERR_INVALID_OBJECT);
    BatteryUnregister(BATTERY_GAUGE, &b);
    assert(BatteryRegister(BATTERY_CHARGER, charger, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "duplicate_id"), &gaugeOps, &b) == HDF_ERR_INVALID_OBJECT);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS && !BatteryManagerSample());
    assert(BatteryGetRelationship(&binding) == HDF_SUCCESS && binding.batteryId == 1);
    assert(BatteryRegister(BATTERY_GAUGE, wrong, &gaugeOps, &b) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegister(BATTERY_GAUGE, gauge, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryGetDeviceCount(false) == 1 && BatteryGetDeviceCount(true) == 0);
    assert(BatteryGetDeviceById(binding.expectedId[BATTERY_GAUGE], &role, &info) == HDF_SUCCESS &&
        role == BATTERY_GAUGE && info.state == BATTERY_DEVICE_REGISTERED);
    assert(BatteryManagerSample() && BatteryGetDeviceCount(true) == 1);
    b.failGauge = 1;
    assert(BatteryManagerSample() && BatteryGetDeviceCount(true) == 0);
    assert(BatteryGetDeviceInfo(role, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_ERROR);
    b.failGauge = 0;
    nowMs += 500;
    b.sample.validMask = BATTERY_PRESENT;
    b.sample.present = 0;
    assert(BatteryManagerSample() && BatteryGetDeviceCount(true) == 1);
    assert(BatteryGetDeviceSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_PRESENT &&
        !snapshot.present);
    BatteryManagerSuspend();
    assert(BatteryGetDeviceInfo(role, &info) == HDF_SUCCESS && info.state == BATTERY_DEVICE_SUSPENDED);
    assert(BatteryGetDeviceSnapshot(&snapshot) == HDF_SUCCESS && !snapshot.validMask);
    BatteryManagerResume();
    assert(BatteryGetDeviceSnapshot(&snapshot) == HDF_SUCCESS && !snapshot.validMask &&
        snapshot.devices[role].state == BATTERY_DEVICE_REGISTERED);
    assert(BatteryManagerSample() && BatteryGetDeviceCount(true) == 1);
    nowMs += 10001;
    assert(BatteryGetDeviceSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == 0 &&
        snapshot.devices[role].state == BATTERY_DEVICE_STALE);
    BatteryUnregister(role, &b);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS && !BatteryManagerSample());
    assert(BatteryGetDeviceCount(false) == 0 && BatteryGetRelationship(&binding) == HDF_ERR_NOT_SUPPORT);
    puts("PASS identity: HCS IDs, binding order, lifecycle, V6 empty slots, absent cell and idle polling");
}

static void TestProductObservation(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceNode *gaugeNode = Node(root, "wukong100_ump9620_fgu");
    const struct DeviceResourceNode *chargerNode = Node(root, "wukong100_sc8960x_charger");
    struct BatteryManagementConfig config;
    struct Ump9620FguConfig gauge;
    struct HdfDeviceObject device = {.property = Node(root, "wukong100_battery")};
    struct MockBackend b = {.sample = Sample(0),
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true,
            .sink = true, .maxCurrentUa = 2000000, .voltageUv = 5000000},
        .feedback = {.valid = true, .stage = BATTERY_STAGE_ACTIVE}};
    struct BatteryManagementStatus status;
    struct BatterySnapshot snapshot;
    unsigned logs;
    assert(BatteryManagementParseConfig(device.property, &config) == HDF_SUCCESS);
    assert(BatteryParseUmp9620Config(Node(root, "wukong100_ump9620_fgu"), &gauge) == HDF_SUCCESS);
    assert(gauge.fullCapacityMah == 5108 && gauge.hasConstantTemperature && gauge.constantTemperatureDeciC == 200);
    assert(gauge.bootCalibMinOffSeconds == 900 && gauge.bootCalibOcvRangeCount == 2);
    assert(gauge.bootCalibOcvRanges[0].lowUv == 3350000 && gauge.bootCalibOcvRanges[0].highUv == 3800000);
    assert(gauge.bootCalibOcvRanges[1].lowUv == 4150000 && gauge.bootCalibOcvRanges[1].highUv == 4350000);
    /* The product runs in control mode: the SC8960x backend applies the plan.
     * The gauge is the UMP9620 coulomb counter, so the estimate comes from it. */
    assert(config.mode == BATTERY_MANAGEMENT_CONTROL && config.estimator == BATTERY_ESTIMATOR_GAUGE &&
        !config.publishEstimate && config.profileVerified && config.diagnosticIntervalMs == 10000);
    assert(config.profile.displayStepMs == 60000 && config.profile.integrationMaxGapMs == 10000 &&
        config.profile.restTimeMs == 300000 && config.profile.restCurrentUa == 50000);
    assert(config.profile.designCapacityMah == 5108 && config.profile.ocvCount == 21 &&
        config.profile.voltageUv == 4432000 && config.profile.terminationCurrentUa == 150000 &&
        config.profile.chargeCurrentUa == 1980000 && config.profile.inputCurrentUa == 2000000);
    assert(gauge.senseResistanceUohm == 4879 && gauge.internalResistanceUohm == 164000);
    assert(gauge.ocvCount == config.profile.ocvCount);
    for (size_t i = 0; i < gauge.ocvCount; ++i) {
        assert(gauge.ocv[i].voltageUv == config.profile.ocv[i].voltageUv);
        assert(gauge.ocv[i].socPermille == config.profile.ocv[i].socPermille);
    }
    /* CAPACITY, VOLTAGE, CURRENT, TEMPERATURE, PRESENT: the product FGU reports
     * the board's constant temperature, so the controller is allowed to act. */
    b.sample.validMask = 0x1f;
    b.sample.voltageUv = 3875000;
    b.sample.currentUa = -685000;
    b.sample.capacityPercent = 52;
    b.sample.temperatureDeciC = gauge.constantTemperatureDeciC;
    b.sample.present = 1;
    assert(BatteryRegister(BATTERY_GAUGE, gaugeNode, &gaugeOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &b) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &b) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &b) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &b) == HDF_SUCCESS);
    assert(g_batteryManagementEntry.Init(&device) == HDF_SUCCESS);
    logs = hostInfoLogs;
    status = Tick();
    /* The gauge estimator takes the fuel gauge percentage as it is. */
    assert(status.estimate.valid && status.estimate.socPermille == 520);
    /* A charger may provide control feedback without any public snapshot fields. */
    assert(status.requested.enable && status.requested.state == BATTERY_CHARGE_NORMAL &&
        status.requested.chargeCurrentUa == 1980000 && status.requested.inputCurrentUa == 2000000 &&
        status.requested.voltageUv == 4432000 && status.requested.prechargeCurrentUa == 120000);
    assert(status.appliedKnown && !status.applyError && b.writes == 1 && b.stops == 0);
    assert(hostInfoLogs == logs + 3);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.capacityPercent == 52 &&
        snapshot.validMask == b.sample.validMask && snapshot.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_READY);
    logs = hostInfoLogs;
    for (int i = 0; i < 15; ++i) {
        status = Tick();
    }
    assert(hostInfoLogs == logs + 9 && status.estimate.socPermille == 520);
    /* The plan must stay put. Feedback that carries a timestamp from the
     * future is rejected as stale, and every rejection stops the charger. */
    assert(b.reads == 16 && b.lastCycleMs == nowMs);
    assert(status.requested.enable && status.requested.state == BATTERY_CHARGE_NORMAL &&
        status.requested.reason == BATTERY_REASON_NONE);
    /* Without a trusted temperature the controller must not drive the charger. */
    b.sample.validMask &= ~BATTERY_TEMPERATURE;
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_WAIT_READY && !status.requested.enable);
    b.sample.validMask |= BATTERY_TEMPERATURE;
    b.failGauge = 1;
    status = Tick();
    assert(!status.estimate.valid && !status.requested.enable);
    int readsBeforeRemoval = b.reads;
    BatteryUnregister(BATTERY_GAUGE, &b);
    assert(b.reads == readsBeforeRemoval);
    g_batteryManagementEntry.Release(&device);
    BatteryUnregister(BATTERY_CHARGER, &b);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS &&
        status.mode == BATTERY_MANAGEMENT_OBSERVE && !BatteryManagerSample());
    puts("PASS product control: full product HCB parses, real Init/Release, 5108 mAh/21-point curve,");
    puts("  gauge estimator, control mode applies the plan, trusted temperature gates the charger");
}

static void TestOtherProduct(const struct DeviceResourceNode *root)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    const struct DeviceResourceNode *gaugeNode = Node(root, "other_gauge");
    const struct DeviceResourceNode *chargerNode = Node(root, "other_charger");
    struct HdfDeviceObject service = {0}, management = {.property = Node(root, "other_battery")};
    struct HdfDeviceIoClient client = {.device = &service};
    struct BatteryDeviceConfig gaugeConfig, chargerConfig;
    struct BatteryManagementConfig config;
    struct BatteryCellConfig cell;
    struct BatteryManagementStatus status;
    struct BatterySnapshot snapshot;
    struct MockBackend gauge = {.sample = Sample(0)};
    struct MockBackend charger = {.sample = Sample(0),
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true, .sink = true,
            .maxCurrentUa = 1500000, .voltageUv = 5000000},
        .feedback = {.valid = true, .stage = BATTERY_STAGE_ACTIVE}};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize(), *reply = HdfSbufObtainDefaultSize();
    uint32_t version;
    int32_t voltage;

    assert(BatteryParseDeviceConfig(gaugeNode, &gaugeConfig) == HDF_SUCCESS && gaugeConfig.enableSampling);
    assert(BatteryParseDeviceConfig(chargerNode, &chargerConfig) == HDF_SUCCESS && chargerConfig.enableSampling);
    assert(BatteryParseCellConfig(resource->GetNodeByRefAttr(gaugeNode, "batteryRef"), &cell) == HDF_SUCCESS);
    assert(cell.fullCapacityMah == 1800 && cell.ocvCount == 3);
    assert(BatteryManagementParseConfig(Node(root, "other_battery_no_policy"), &config) == HDF_SUCCESS);
    assert(config.policy == &g_batteryMonitorPolicy && config.mode == BATTERY_MANAGEMENT_OBSERVE &&
        !config.profileVerified);
    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    assert(config.mode == BATTERY_MANAGEMENT_OBSERVE && !config.profileVerified);
    assert(BatteryManagementParseConfig(Node(root, "legacy_battery"), &config) == HDF_SUCCESS);
    assert(config.mode == BATTERY_MANAGEMENT_OBSERVE && config.publishEstimate &&
        config.profile.sampleMaxAgeMs == 7000);
    assert(BatteryParseDeviceConfig(Node(root, "legacy_charger"), &chargerConfig) == HDF_SUCCESS &&
        chargerConfig.observeOnly);
    assert(BatteryManagementParseConfig(Node(root, "conflicting_battery"), &config) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementParseConfig(Node(root, "bad_estimator"), &config) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementParseConfig(Node(root, "gauge_estimator"), &config) == HDF_SUCCESS);
    assert(config.mode == BATTERY_MANAGEMENT_OBSERVE && config.estimator == BATTERY_ESTIMATOR_SIMPLE &&
        config.publishEstimate && config.profile.restCurrentUa == 30000 && config.profile.ocvCount == 3);
    assert(BatteryManagementStart(&config, &management) == HDF_SUCCESS);
    assert(BatteryManagementStop(&management) == HDF_SUCCESS);
    puts("PASS split policy: charger control, battery estimation, gauge-only, legacy and conflict handling");

    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_SUCCESS);
    gauge.sample.validMask = BATTERY_VOLTAGE;
    assert(BatteryRegister(BATTERY_GAUGE, gaugeNode, &gaugeOps, &gauge) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &gauge) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_CHARGER, chargerNode, &chargerOps, &charger) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &charger) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&backendOps, &charger) == HDF_SUCCESS);
    assert(BatteryManagerSample());
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == (BATTERY_VOLTAGE |
        BATTERY_CHARGER_V2_FIELDS));
    assert(request && reply && HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(service.service->Dispatch(&client, HDF_BATTERY_GET_VOLTAGE_UV, request, reply) == HDF_SUCCESS);
    assert(HdfSbufReadUint32(reply, &version) && version == HDF_BATTERY_VERSION);
    assert(HdfSbufReadInt32(reply, &voltage) && voltage == gauge.sample.voltageUv);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);

    assert(g_batteryManagementEntry.Init(&management) == HDF_SUCCESS);
    status = Tick();
    assert(status.requested.state == BATTERY_CHARGE_WAIT_READY && !status.requested.enable);
    gauge.sample = Sample(0);
    status = Tick();
    assert(status.appliedKnown && status.applied.enable && status.applied.voltageUv == 4200000 &&
        status.applied.chargeCurrentUa == 900000 && status.applied.inputCurrentUa == 1200000 &&
        status.applied.prechargeCurrentUa == 100000 && status.applied.terminationCurrentUa == 80000);
    g_batteryManagementEntry.Release(&management);
    BatteryUnregister(BATTERY_CHARGER, &charger);
    BatteryUnregister(BATTERY_GAUGE, &gauge);
    BatteryRelease(&service);
    puts("PASS independent product: transport-free HCS, partial snapshot IPC, and board charge policy");
}

struct FixedCharger {
    struct MockBackend backend;
    bool enabled;
    bool stuck;
};

static int32_t FixedSetEnabled(void *context, bool enable, bool *actualEnable)
{
    struct FixedCharger *charger = context;
    if (!charger->stuck) {
        charger->enabled = enable;
    }
    *actualEnable = charger->enabled;
    return HDF_SUCCESS;
}

static const struct BatteryChargerOps fixedSwitchOps = {
    .setEnabled = FixedSetEnabled,
    .capabilities = {
        .autonomousCharging = true,
        .fixedLimits = {.chargeCurrentUa = 500000, .inputCurrentUa = 600000, .chargeVoltageUv = 4200000},
    },
};

static int32_t CustomEvaluate(void *context, const struct BatteryPolicyCycle *cycle, struct BatteryChargePlan *plan)
{
    unsigned *calls = context;
    ++*calls;
    (void)cycle;
    plan->state = BATTERY_CHARGE_NORMAL;
    plan->enable = true;
    plan->inputCurrentUa = 3000000; /* The framework must still enforce the board and source ceilings. */
    return HDF_SUCCESS;
}

static void TestSwitchOnlyCharger(const struct DeviceResourceNode *root)
{
    struct HdfDeviceObject owner = {.property = Node(root, "autonomous_cell")};
    struct FixedCharger chip = {.backend = {
        .sample = {.validMask = BATTERY_PLUG, .plugged = HDF_BATTERY_PLUG_USB},
        .input = {.onlineKnown = true, .online = true, .capabilityKnown = true, .sink = true,
            .maxCurrentUa = 900000, .voltageUv = 5000000},
    }};
    struct BatteryManagementConfig config;
    struct BatteryManagementStatus status;
    struct BatteryLimitRequest limit = {.chargeCurrentUa = 300000};
    struct BatteryChargerOps unverified = fixedSwitchOps;
    const struct BatteryChargePolicyOps custom = {
        .name = "test_policy", .requiredFields = BATTERY_PLUG, .requiredFeedback = BATTERY_FEEDBACK_FAULT,
        .evaluate = CustomEvaluate,
    };
    unsigned calls = 0;

    assert(BatteryManagementParseConfig(owner.property, &config) == HDF_SUCCESS &&
        config.policy == &g_batteryHardwarePolicy && !config.profile.ocvCount && !config.profile.prechargeCurrentUa);
    config.estimator = BATTERY_ESTIMATOR_SIMPLE;
    assert(BatteryManagementStart(&config, &owner) == HDF_ERR_INVALID_PARAM);
    assert(g_batteryManagementEntry.Init(&owner) == HDF_SUCCESS);
    unverified.capabilities.autonomousCharging = false;
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "other_charger"), &chargerOps, &chip) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &chip) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&unverified, &chip) == HDF_SUCCESS);
    assert(Tick().requested.reason == BATTERY_REASON_LIMIT_UNSUPPORTED && !chip.enabled);
    BatteryUnregister(BATTERY_CHARGER, &chip);
    assert(BatteryRegister(BATTERY_CHARGER, Node(root, "other_charger"), &chargerOps, &chip) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &chip) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&fixedSwitchOps, &chip) == HDF_SUCCESS);
    status = Tick();
    assert(chip.enabled && status.appliedKnown && status.applied.enable && status.applied.chargeCurrentUa == 0);
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    status = Tick();
    assert(!chip.enabled && status.requested.reason == BATTERY_REASON_LIMIT_UNSUPPORTED && status.appliedKnown);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS && Tick().applied.enable);
    chip.backend.input.maxCurrentUa = 500000; /* Battery current and VBUS input draw have separate ceilings. */
    assert(Tick().requested.reason == BATTERY_REASON_LIMIT_UNSUPPORTED && !chip.enabled);
    chip.backend.input.maxCurrentUa = 900000;
    chip.backend.input.voltageUv = 9000000;
    assert(Tick().requested.reason == BATTERY_REASON_INPUT && !chip.enabled);
    chip.backend.input.voltageUv = 5000000;
    chip.backend.feedback.validFields = BATTERY_FEEDBACK_FAULT;
    chip.backend.feedback.fault = true;
    assert(Tick().requested.reason == BATTERY_REASON_FAULT && !chip.enabled);
    chip.backend.feedback.fault = false;
    chip.backend.failRead = 1;
    assert(!Tick().applied.enable);
    chip.backend.failRead = 0;
    assert(Tick().applied.enable);
    g_batteryManagementEntry.Release(&owner);
    assert(!chip.enabled);

    owner.property = Node(root, "custom_cell");
    assert(BatteryManagementParseConfig(owner.property, &config) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementParseConfigWithPolicy(owner.property, &custom, &config) == HDF_SUCCESS);
    config.policyContext = &calls;
    assert(BatteryManagementStart(&config, &owner) == HDF_SUCCESS);
    chip.backend.feedback.validFields = 0;
    assert(Tick().requested.state == BATTERY_CHARGE_WAIT_READY && !chip.enabled);
    chip.backend.feedback.validFields = BATTERY_FEEDBACK_FAULT;
    chip.backend.sample.validMask = BATTERY_STATUS;
    assert(Tick().requested.reason == BATTERY_REASON_DATA && !chip.enabled);
    chip.backend.sample.validMask = BATTERY_PLUG;
    status = Tick();
    assert(calls > 0 && status.requested.inputCurrentUa == 900000 && chip.enabled);
    limit.disable = true;
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    assert(Tick().requested.reason == BATTERY_REASON_USER && !chip.enabled);
    chip.stuck = true;
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    status = Tick();
    assert(status.applyError == HDF_ERR_IO && !status.applied.enable);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    BatteryUnregister(BATTERY_CHARGER, &chip);
    puts("PASS switch-only charger: minimal HCS, partial feedback, verified protection, fixed limits and custom policy");
}

static void CountNotification(void *context)
{
    ++*(int *)context;
}

static void TestObserverRetry(void)
{
    struct HdfDeviceObject device = {0};
    int calls = 0;
    assert(!BatteryPublishChanged());
    assert(BatterySetObserver(CountNotification, &calls) == HDF_SUCCESS);
    assert(BatteryPublishChanged() && calls == 1);
    assert(BatteryAttachService(&device) == HDF_SUCCESS);
    failNotify = true;
    assert(!BatteryPublishChanged() && calls == 2);
    failNotify = false;
    assert(BatteryPublishChanged() && calls == 3);
    BatteryClearObserver(&calls);
    assert(BatteryPublishChanged() && calls == 3);
    BatteryDetachService(&device);
    puts("PASS observer delivery: HDF failures remain retryable alongside a local observer");
}

static struct DeviceResourceNode *g_testHcsRoot;

static const struct DeviceResourceNode *TestHcsRoot(void)
{
    return g_testHcsRoot;
}

int main(int argc, char **argv)
{
    struct DeviceResourceNode *root = NULL;
    struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryManagementConfig config;
    FILE *file;
    char *blob;
    long size;
    assert(argc == 4);
    resource->GetRootNode = TestHcsRoot;
    for (int input = 1; input < argc; ++input) {
        file = fopen(argv[input], "rb");
        assert(file && fseek(file, 0, SEEK_END) == 0);
        size = ftell(file); assert(size > 0); rewind(file);
        blob = malloc((size_t)size);
        assert(blob && fread(blob, 1, (size_t)size, file) == (size_t)size);
        fclose(file);
        assert(HcsCheckBlobFormat(blob, (uint32_t)size) && HcsDecompile(blob, HBC_HEADER_LENGTH, &root));
        g_testHcsRoot = root;
        if (input == 1) {
            TestConfig(root, &config);
            TestEstimator(&config.profile);
            TestController(&config.profile);
            TestRuntime(config, root);
            TestPolicyContextIsolation(config);
            TestOptionalProtection(config, root);
            TestDeviceIdentity(root);
            TestScheduler(root);
            TestCustomEvents(root);
            TestAdaptive(root);
            TestSlotBackoff(root);
            TestDeviceReadiness(root);
            TestWaitingCharger(root);
        } else if (input == 2) {
            TestProductObservation(root);
        } else {
            TestOtherProduct(root);
            TestSwitchOnlyCharger(root);
            TestObserverRetry();
        }
        g_testHcsRoot = NULL;
        free(root); free(blob);
        root = NULL;
    }
    return 0;
}
