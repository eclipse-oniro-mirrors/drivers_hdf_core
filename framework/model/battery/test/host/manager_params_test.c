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

#include <string.h>
#include "battery_config_parser.h"
#include "native_test.h"

struct Source {
    struct BatterySnapshot sample;
    unsigned int reads;
};

static struct Source owner = {.sample = {
    .validMask = BATTERY_CAPACITY | BATTERY_PRESENT | BATTERY_TECHNOLOGY,
    .capacityPercent = 42, .present = 1, .technology = "Li-ion",
}};
static struct Source stranger;

static int32_t ReadSource(void *context, struct BatteryDeviceSample *sample)
{
    struct Source *source = context;
    ++source->reads;
    sample->snapshot = source->sample;
    return HDF_SUCCESS;
}

static const struct BatteryOps sampling = {.read = ReadSource};

static void AttachGauge(void)
{
    assert(BatteryRegister(BATTERY_GAUGE, TestNode("gauge"), &sampling, &owner) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &owner) == HDF_SUCCESS);
    assert(Advance(0).capacityPercent == 42 && owner.reads == 1);
}

static void DetachGauge(void)
{
    BatteryUnregister(BATTERY_GAUGE, &owner);
    assert(!BatteryGetDeviceCount(false));
}

static void TestBadRole(void)
{
    const enum BatteryRole invalid[] = {(enum BatteryRole)-1, BATTERY_ROLE_COUNT};
    struct BatteryDeviceInfo info = {.deviceId = 99};
    unsigned int before = PendingSampleRequests();
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        enum BatteryRole role = invalid[i];
        assert(BatteryRegister(role, TestNode("gauge"), &sampling, &owner) == HDF_ERR_INVALID_PARAM);
        assert(BatteryDeviceReady(role, &owner) == HDF_ERR_INVALID_PARAM);
        assert(BatteryGetDeviceInfo(role, &info) == HDF_ERR_INVALID_PARAM);
        assert(BatterySourceChanged(role, &owner) == HDF_ERR_INVALID_PARAM);
        assert(BatteryReportEvent(role, &owner, BATTERY_EVENT_FAULT) == HDF_ERR_INVALID_PARAM);
        BatteryUnregister(role, &owner);
        assert(!BatteryDeviceManagerContains(role) && !BatteryDeviceManagerNeedsWork(role));
    }
    assert(info.deviceId == 99 && PendingSampleRequests() == before && !BatteryGetDeviceCount(false));
}

static void TestRegisterArguments(void)
{
    const struct DeviceResourceNode *node = TestNode("gauge");
    struct BatteryOps missingRead = {0};
    assert(BatteryRegister(BATTERY_GAUGE, NULL, &sampling, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, node, NULL, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, node, &missingRead, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, node, &sampling, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_CHARGER, node, &sampling, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegister(BATTERY_GAUGE, TestNode("zero_id"), &sampling, &owner) == HDF_ERR_INVALID_PARAM);
    assert(!BatteryGetDeviceCount(false) && !BatteryManagerSample() && !owner.reads);
}

static void TestReadyOwner(void)
{
    assert(BatteryDeviceReady(BATTERY_GAUGE, &owner) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegister(BATTERY_GAUGE, TestNode("gauge"), &sampling, &owner) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &stranger) == HDF_ERR_INVALID_OBJECT);
    assert(!BatteryManagerSample() && !owner.reads);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &owner) == HDF_SUCCESS);
    unsigned int before = PendingSampleRequests();
    assert(BatteryDeviceReady(BATTERY_GAUGE, &owner) == HDF_SUCCESS);
    assert(PendingSampleRequests() == before && BatteryGetDeviceCount(true) == 0);
    Advance(0);
    assert(BatteryGetDeviceCount(true) == 1 && owner.reads == 1);
    DetachGauge();
}

static void TestDuplicatePreservesOwner(void)
{
    AttachGauge();
    struct BatterySnapshot before, after;
    assert(BatteryGetSnapshot(&before) == HDF_SUCCESS);
    assert(BatteryRegister(BATTERY_GAUGE, TestNode("gauge"), &sampling, &stranger) == HDF_ERR_DEVICE_BUSY);
    BatteryUnregister(BATTERY_GAUGE, NULL);
    BatteryUnregister(BATTERY_GAUGE, &stranger);
    assert(BatteryGetSnapshot(&after) == HDF_SUCCESS && after.sequence == before.sequence);
    assert(after.capacityPercent == 42 && BatteryGetDeviceCount(true) == 1);
    Advance(1000);
    assert(owner.reads == 2 && !stranger.reads);
    DetachGauge();
    DetachGauge();
}

static void TestCrossRoleConflict(void)
{
    AttachGauge();
    assert(BatteryRegister(BATTERY_CHARGER, TestNode("same_id"), &sampling, &stranger) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegister(BATTERY_CHARGER, TestNode("cell_as_charger"), &sampling, &stranger) ==
        HDF_ERR_INVALID_OBJECT);
    assert(BatteryGetDeviceCount(true) == 1 && !BatteryDeviceManagerContains(BATTERY_CHARGER));
    DetachGauge();
}

static void TestBindingErrors(void)
{
    struct BatteryRelationship relationship = {0};
    assert(BatteryDeviceManagerBind(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryDeviceManagerBind(&relationship) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetRelationship(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetRelationship(&relationship) == HDF_ERR_NOT_SUPPORT);
    assert(BatteryParseRelationship(TestNode("cell"), &relationship) == HDF_SUCCESS);
    assert(BatteryDeviceManagerBind(&relationship) == HDF_SUCCESS);
    assert(BatteryDeviceManagerBind(&relationship) == HDF_ERR_DEVICE_BUSY);
    assert(BatteryRegister(BATTERY_GAUGE, TestNode("foreign_gauge"), &sampling, &owner) ==
        HDF_ERR_INVALID_OBJECT);
    assert(!BatteryGetDeviceCount(false));
    BatteryDeviceManagerUnbind();
    assert(BatteryGetRelationship(&relationship) == HDF_ERR_NOT_SUPPORT);
}

static void TestDeviceLookup(void)
{
    enum BatteryRole role = BATTERY_CHARGER;
    struct BatteryDeviceInfo info = {.deviceId = 1};
    AttachGauge();
    assert(BatteryGetDeviceById(0, &role, &info) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetDeviceById(11, NULL, &info) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetDeviceById(11, &role, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetDeviceById(UINT32_MAX, &role, &info) == HDF_ERR_INVALID_OBJECT);
    assert(role == BATTERY_CHARGER && info.deviceId == 1);
    assert(BatteryGetDeviceById(11, &role, &info) == HDF_SUCCESS);
    assert(role == BATTERY_GAUGE && info.deviceId == 11 && info.state == BATTERY_DEVICE_READY);
    DetachGauge();
    assert(BatteryGetDeviceById(11, &role, &info) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryGetDeviceInfo(BATTERY_GAUGE, &info) == HDF_SUCCESS);
    assert(!info.deviceId && !info.capabilities && info.state == BATTERY_DEVICE_EMPTY);
}

static void TestNullGetters(void)
{
    int32_t (*const fields[])(int32_t *) = {
        BatteryGetCapacityPercent, BatteryGetVoltageUv, BatteryGetCurrentUa, BatteryGetTemperatureDeciC,
        BatteryGetPresent, BatteryGetHealth, BatteryGetStatus, BatteryGetPlugged, BatteryGetCurrentAverageUa,
        BatteryGetFullCapacityUah, BatteryGetRemainingCapacityUah, BatteryGetPluggedMaxCurrentUa,
        BatteryGetPluggedMaxVoltageUv,
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        assert(fields[i](NULL) == HDF_ERR_INVALID_PARAM);
    }
    assert(BatteryGetSnapshot(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetDeviceSnapshot(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetSequence(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetSampledAtMs(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementGetStatus(NULL) == HDF_ERR_INVALID_PARAM);
}

static void TestMissingFields(void)
{
    int32_t value = -777;
    AttachGauge();
    assert(BatteryGetStatus(&value) == HDF_ERR_NOT_SUPPORT && value == -777);
    assert(BatteryGetVoltageUv(&value) == HDF_ERR_NOT_SUPPORT && value == -777);
    assert(BatteryGetCurrentUa(&value) == HDF_ERR_NOT_SUPPORT && value == -777);
    assert(BatteryGetRemainingCapacityUah(&value) == HDF_ERR_NOT_SUPPORT && value == -777);
    assert(BatteryGetCapacityPercent(&value) == HDF_SUCCESS && value == 42);
    assert(owner.reads == 1);
    DetachGauge();
}

static void TestTechnologyBuffer(void)
{
    char buffer[10] = "unchanged";
    AttachGauge();
    assert(BatteryGetTechnology(NULL, sizeof(buffer)) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetTechnology(buffer, 0) == HDF_ERR_INVALID_PARAM);
    assert(BatteryGetTechnology(buffer, strlen("Li-ion")) == HDF_ERR_OUT_OF_RANGE);
    assert(!strcmp(buffer, "unchanged"));
    assert(BatteryGetTechnology(buffer, sizeof("Li-ion")) == HDF_SUCCESS);
    assert(!strcmp(buffer, "Li-ion") && buffer[7] == 'e' && buffer[8] == 'd');
    DetachGauge();
}

static void TestCacheExpiry(void)
{
    struct BatterySnapshot snapshot;
    int32_t value = -7;
    uint64_t stamp;
    AttachGauge();
    assert(BatteryGetSampledAtMs(&stamp) == HDF_SUCCESS && stamp == nowMs);
    nowMs += BATTERY_MAX_SAMPLE_AGE_MS;
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS);
    ++nowMs;
    snapshot.capacityPercent = 77;
    assert(BatteryGetSnapshot(&snapshot) == HDF_ERR_TIMEOUT && snapshot.capacityPercent == 77);
    assert(BatteryGetCapacityPercent(&value) == HDF_ERR_TIMEOUT && value == -7);
    assert(BatteryGetDeviceSnapshot(&snapshot) == HDF_SUCCESS && !snapshot.validMask);
    assert(snapshot.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_STALE && owner.reads == 1);
    assert(Advance(0).devices[BATTERY_GAUGE].state == BATTERY_DEVICE_READY);
    DetachGauge();
}

static void TestInvalidGaugeReport(void)
{
    AttachGauge();
    owner.sample.capacityPercent = 101;
    struct BatterySnapshot s = Advance(2000);
    assert(!s.validMask && s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_ERROR);
    owner.sample.capacityPercent = 0;
    owner.sample.validMask |= BATTERY_STATUS; /* Charger-only field. */
    s = Advance(500);
    assert(!s.validMask && s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_ERROR);
    owner.sample.validMask = BATTERY_CAPACITY;
    s = Advance(1000);
    assert(s.validMask == BATTERY_CAPACITY && !s.capacityPercent);
    DetachGauge();
}

static void TestEmptyRead(void)
{
    AttachGauge();
    owner.sample.validMask = 0;
    struct BatterySnapshot s = Advance(1000);
    assert(!s.validMask && s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_OFFLINE);
    owner.sample.validMask = BATTERY_PRESENT;
    owner.sample.present = 0;
    s = Advance(500);
    assert(s.validMask == BATTERY_PRESENT && !s.present && BatteryGetDeviceCount(true) == 1);
    DetachGauge();
}

static void TestEventAuthorization(void)
{
    AttachGauge();
    unsigned int before = PendingSampleRequests();
    assert(BatterySourceChanged(BATTERY_GAUGE, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatterySourceChanged(BATTERY_GAUGE, &stranger) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryReportEvent(BATTERY_GAUGE, &owner, 0) == HDF_ERR_INVALID_PARAM);
    assert(BatteryReportEvent(BATTERY_GAUGE, &owner, BATTERY_EVENT_FAULT | BATTERY_EVENT_RESUME) ==
        HDF_ERR_INVALID_PARAM);
    assert(BatteryReportEvent(BATTERY_GAUGE, &stranger, BATTERY_EVENT_FAULT) == HDF_ERR_INVALID_OBJECT);
    assert(PendingSampleRequests() == before);
    assert(BatteryReportEvent(BATTERY_GAUGE, &owner, BATTERY_EVENT_TEMPERATURE | BATTERY_EVENT_FAULT) ==
        HDF_SUCCESS);
    assert(PendingSampleRequests() == before + 1);
    DetachGauge();
    assert(BatterySourceChanged(BATTERY_GAUGE, &owner) == HDF_ERR_INVALID_OBJECT);
}

static int32_t Switch(void *context, bool enabled, bool *actual)
{
    assert(context == &owner);
    *actual = enabled;
    return HDF_SUCCESS;
}

static int32_t Apply(void *context, const struct BatteryChargePlan *plan, struct BatteryChargePlan *actual)
{
    assert(context == &owner);
    *actual = *plan;
    return HDF_SUCCESS;
}

static void TestChargerOpsConflicts(void)
{
    struct BatteryChargerOps ops = {.setEnabled = Switch};
    assert(BatteryRegister(BATTERY_CHARGER, TestNode("charger"), &sampling, &owner) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(NULL, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterChargerOps(&ops, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_ERR_INVALID_PARAM);
    ops.capabilities.fixedLimits = (struct BatteryChargeLimits){
        .chargeVoltageUv = 4200000, .inputCurrentUa = 500000, .chargeCurrentUa = 300000,
    };
    ops.apply = Apply;
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_ERR_INVALID_PARAM);
    ops.setEnabled = NULL;
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_ERR_INVALID_PARAM);
    ops.capabilities.fixedLimits = (struct BatteryChargeLimits){0};
    ops.programmableLimits = ~BATTERY_OPTIONAL_LIMITS;
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_ERR_INVALID_PARAM);
    assert(!BatteryDeviceManagerHasChargerOps());
    ops.programmableLimits = BATTERY_LIMIT_TERMINATION_CURRENT;
    assert(BatteryRegisterChargerOps(&ops, &stranger) == HDF_ERR_INVALID_OBJECT);
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&ops, &owner) == HDF_ERR_DEVICE_BUSY);
    assert(!BatteryDeviceManagerCanApplyChargePlan());
    BatteryUnregister(BATTERY_CHARGER, &owner);
    assert(!BatteryDeviceManagerHasChargerOps());
}

static void TestSamplingArguments(void)
{
    struct BatterySamplingConfig cfg;
    BatterySamplingDefaults(&cfg);
    assert(BatterySamplingValidate(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatterySamplingStart(&cfg, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatterySamplingStart(NULL, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatterySamplingStart(&cfg, &owner) == HDF_SUCCESS);
    assert(BatterySamplingStart(&cfg, &stranger) == HDF_ERR_DEVICE_BUSY);
    assert(BatterySamplingStop(NULL) == HDF_ERR_INVALID_OBJECT);
    assert(BatterySamplingStop(&stranger) == HDF_ERR_INVALID_OBJECT);
    assert(BatterySamplingStop(&owner) == HDF_SUCCESS);
    assert(BatterySamplingStop(&owner) == HDF_ERR_INVALID_OBJECT);
}

static void TestRetryBounds(void)
{
    struct BatterySamplingConfig cfg;
    BatterySamplingDefaults(&cfg);
    cfg.retry = (struct BatteryRetryConfig){0};
    assert(BatterySamplingValidate(&cfg) == HDF_SUCCESS);
    cfg.retry.prepareRetryMs = 100;
    assert(BatterySamplingValidate(&cfg) == HDF_ERR_INVALID_PARAM);
    cfg.retry.maxPrepareRetryMs = 60000;
    cfg.retry.errorRetryMs = 100;
    cfg.retry.maxErrorRetryMs = 8000;
    assert(BatterySamplingValidate(&cfg) == HDF_SUCCESS);
    ++cfg.retry.maxPrepareRetryMs;
    assert(BatterySamplingValidate(&cfg) == HDF_ERR_INVALID_PARAM);
    --cfg.retry.maxPrepareRetryMs;
    cfg.retry.errorRetryMs = 8001;
    assert(BatterySamplingValidate(&cfg) == HDF_ERR_INVALID_PARAM);
}

static void TestManagementLimits(void)
{
    const struct BatteryLimitRequest bad[] = {
        {.chargeCurrentUa = 10000001}, {.inputCurrentUa = 10000001}, {.voltageUv = 1999999},
        {.voltageUv = 4500001}, {.disable = true, .voltageUv = UINT32_MAX},
    };
    struct BatteryManagementConfig cfg;
    assert(BatteryManagementParseConfig(TestNode("cell"), &cfg) == HDF_SUCCESS);
    assert(BatteryManagementStart(&cfg, &owner) == HDF_SUCCESS);
    unsigned int before = PendingSampleRequests();
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(BatteryManagementSetLimit(&bad[i]) == HDF_ERR_INVALID_PARAM);
    }
    assert(PendingSampleRequests() == before);
    struct BatteryLimitRequest request = {.inputCurrentUa = 10000000, .chargeCurrentUa = 10000000,
        .voltageUv = 2000000};
    assert(BatteryManagementSetLimit(&request) == HDF_SUCCESS);
    request.voltageUv = 4500000;
    assert(BatteryManagementSetLimit(&request) == HDF_SUCCESS);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    assert(PendingSampleRequests() == before + 3);
    assert(BatteryManagementStop(&owner) == HDF_SUCCESS);
    assert(BatteryManagementSetLimit(&request) == HDF_ERR_NOT_SUPPORT);
}

static void TestDeviceReadArguments(void)
{
    struct BatteryDeviceSample data = {.sampledAtMs = 7};
    int32_t temperatureError = -101;
    AttachGauge();
    assert(BatteryDeviceManagerRead(BATTERY_GAUGE, NULL, &temperatureError) == HDF_ERR_INVALID_PARAM);
    assert(BatteryDeviceManagerRead(BATTERY_GAUGE, &data, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryDeviceManagerRead(BATTERY_ROLE_COUNT, &data, &temperatureError) == HDF_ERR_INVALID_PARAM);
    assert(BatteryDeviceManagerSetSuspended(BATTERY_ROLE_COUNT, true) == HDF_ERR_INVALID_PARAM);
    assert(!BatteryDeviceManagerRemove(BATTERY_GAUGE, NULL));
    assert(owner.reads == 1 && data.sampledAtMs == 7 && temperatureError == -101);
    assert(BatteryGetDeviceCount(true) == 1);
    DetachGauge();
}

static void TestSamplingRegistration(void)
{
    struct BatterySamplingPolicyOps empty = {.name = "empty"};
    assert(BatteryRegisterCustomSamplingPolicy(NULL, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterCustomSamplingPolicy(&empty, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterCustomSamplingPolicy(&g_batteryFixedSamplingPolicy, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterCustomSamplingPolicy(&g_batteryAdaptiveSamplingPolicy, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryRegisterCustomSamplingPolicy(&g_batteryCustomSamplingPolicy, &owner) == HDF_ERR_INVALID_PARAM);
    assert(BatteryUnregisterCustomSamplingPolicy(&empty, &owner) == HDF_ERR_INVALID_OBJECT);
    struct BatterySamplingConfig cfg;
    BatterySamplingDefaults(&cfg);
    cfg.policy = &g_batteryAdaptiveSamplingPolicy;
    cfg.adaptive.chargingIntervalMs = 99;
    assert(BatterySamplingValidate(&cfg) == HDF_ERR_INVALID_PARAM);
    cfg.adaptive.chargingIntervalMs = 8001;
    assert(BatterySamplingValidate(&cfg) == HDF_ERR_INVALID_PARAM);
}

const struct NativeTest managerTests[] = {
    {"manager.DeviceReadArguments", TestDeviceReadArguments},
    {"manager.SamplingRegistration", TestSamplingRegistration},
    {"manager.BadRole", TestBadRole},
    {"manager.RegisterArguments", TestRegisterArguments},
    {"manager.ReadyOwner", TestReadyOwner},
    {"manager.DuplicatePreservesOwner", TestDuplicatePreservesOwner},
    {"manager.CrossRoleConflict", TestCrossRoleConflict},
    {"manager.BindingErrors", TestBindingErrors},
    {"manager.DeviceLookup", TestDeviceLookup},
    {"manager.NullGetters", TestNullGetters},
    {"manager.MissingFields", TestMissingFields},
    {"manager.TechnologyBuffer", TestTechnologyBuffer},
    {"manager.CacheExpiry", TestCacheExpiry},
    {"manager.InvalidGaugeReport", TestInvalidGaugeReport},
    {"manager.EmptyRead", TestEmptyRead},
    {"manager.EventAuthorization", TestEventAuthorization},
    {"manager.ChargerOpsConflicts", TestChargerOpsConflicts},
    {"manager.SamplingArguments", TestSamplingArguments},
    {"manager.RetryBounds", TestRetryBounds},
    {"manager.ManagementLimits", TestManagementLimits},
    {NULL, NULL},
};
