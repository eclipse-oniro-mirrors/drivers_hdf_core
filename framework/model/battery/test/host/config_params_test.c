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

/* Exercise the production HCS parser with compiled nodes from fixtures.hcs. */
#include <string.h>
#include "battery_config_parser.h"
#include "native_test.h"
#include "ump9620_fgu_config.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Invalid inputs must not publish even a prefix of a new configuration. */
#define REJECT_UNCHANGED(output, expression) do { \
    unsigned char original[sizeof(output)]; \
    memcpy(original, &(output), sizeof(output)); \
    assert((expression) == HDF_ERR_INVALID_PARAM); \
    assert(memcmp(original, &(output), sizeof(output)) == 0); \
} while (0)

static void TestIdentityOutputs(void)
{
    uint32_t device = 71, battery = 72;
    const struct DeviceResourceNode *node = TestNode("gauge");
    assert(BatteryParseIdentity(NULL, BATTERY_GAUGE, &device, &battery) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseIdentity(node, BATTERY_GAUGE, NULL, &battery) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseIdentity(node, BATTERY_GAUGE, &device, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseIdentity(node, BATTERY_CHARGER, &device, &battery) == HDF_ERR_INVALID_PARAM);
    assert(device == 71 && battery == 72);
    assert(BatteryParseIdentity(node, BATTERY_GAUGE, &device, &battery) == HDF_SUCCESS);
    assert(device == 11 && battery == 10);
    assert(BatteryParseIdentity(TestNode("charger"), BATTERY_CHARGER, &device, &battery) == HDF_SUCCESS);
    assert(device == 12 && !battery); /* No reverse reference on the charger. */
}

static void TestIdentityNodes(void)
{
    const char *names[] = {"empty", "zero_id", "no_id", "no_role", "wrong_role", "own_id", "role_ref"};
    for (size_t i = 0; i < COUNT(names); ++i) {
        uint32_t device = 19, battery = 20;
        assert(BatteryParseIdentity(TestNode(names[i]), BATTERY_GAUGE, &device, &battery) == HDF_ERR_INVALID_PARAM);
        assert(device == 19 && battery == 20);
    }
}

static void TestRelationship(void)
{
    struct BatteryRelationship relationship;
    assert(BatteryParseRelationship(TestNode("cell"), &relationship) == HDF_SUCCESS);
    assert(relationship.batteryId == 10);
    assert(relationship.expectedId[BATTERY_GAUGE] == 11);
    assert(relationship.expectedId[BATTERY_CHARGER] == 12);
    assert(BatteryParseRelationship(TestNode("other_cell"), &relationship) == HDF_SUCCESS);
    assert(relationship.batteryId == 50);
    assert(!relationship.expectedId[BATTERY_GAUGE] && !relationship.expectedId[BATTERY_CHARGER]);
}

static void TestRelationshipErrors(void)
{
    const char *bad[] = {"gauge", "empty", "foreign_cell", "swapped", "duplicate", "collision"};
    struct BatteryRelationship saved = {.batteryId = 8, .expectedId = {70, 71}};
    assert(BatteryParseRelationship(TestNode("cell"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(saved, BatteryParseRelationship(NULL, &saved));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(saved, BatteryParseRelationship(TestNode(bad[i]), &saved));
    }
}

static void TestDeviceFields(void)
{
    const char *bad[] = {"empty", "old_version", "zero_id", "empty_name", "no_sampling", "bad_sampling",
        "mode_bad", "conflict", "policy_attr", "bad_policy_ref"};
    struct BatteryDeviceConfig config = {0};
    assert(BatteryParseDeviceConfig(TestNode("charger"), &config) == HDF_SUCCESS);
    assert(config.enableSampling && !config.observeOnly && config.deviceId == 12);
    assert(strcmp(config.chipName, "TestCharger") == 0);
    assert(BatteryParseDeviceConfig(TestNode("gauge"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(config, BatteryParseDeviceConfig(NULL, &config));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(config, BatteryParseDeviceConfig(TestNode(bad[i]), &config));
    }
    assert(BatteryParseDeviceConfig(TestNode("observe"), &config) == HDF_SUCCESS && config.observeOnly);
    assert(BatteryParseDeviceConfig(TestNode("disabled"), &config) == HDF_SUCCESS && !config.enableSampling);
}

static void TestInputType(void)
{
    enum BatteryPlug type = HDF_BATTERY_PLUG_NONE;
    assert(BatteryParseInputType(TestNode("ac"), &type) == HDF_SUCCESS && type == HDF_BATTERY_PLUG_AC);
    assert(BatteryParseInputType(TestNode("ac"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(type, BatteryParseInputType(TestNode("wireless"), &type));
    REJECT_UNCHANGED(type, BatteryParseInputType(TestNode("bad_type"), &type));
    REJECT_UNCHANGED(type, BatteryParseInputType(TestNode("old_version"), &type));
    assert(BatteryParseInputType(TestNode("gauge"), &type) == HDF_SUCCESS && type == HDF_BATTERY_PLUG_USB);
    assert(BatteryParseInputType(TestNode("charger"), &type) == HDF_SUCCESS && type == HDF_BATTERY_PLUG_USB);
}

static void TestI2cBounds(void)
{
    struct BatteryI2cConfig bus;
    assert(BatteryParseI2cConfig(TestNode("min_bus"), true, &bus) == HDF_SUCCESS);
    assert(bus.i2cBus == 0 && bus.i2cAddress == 0x08 && bus.chipId == 0x18);
    assert(BatteryParseI2cConfig(TestNode("max_bus"), true, &bus) == HDF_SUCCESS);
    assert(bus.i2cBus == 0x7fff && bus.i2cAddress == 0x77 && bus.chipId == 0x18);
    const char *bad[] = {"out_bus", "low_addr", "high_addr", "string_bus", "old_version"};
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(bus, BatteryParseI2cConfig(TestNode(bad[i]), true, &bus));
        REJECT_UNCHANGED(bus, BatteryParseI2cConfig(TestNode(bad[i]), false, &bus));
    }
}

static void TestI2cOptional(void)
{
    struct BatteryI2cConfig bus = {.i2cBus = 12, .i2cAddress = 8, .chipId = 0x42};
    assert(BatteryParseI2cConfig(TestNode("gauge"), false, NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(bus, BatteryParseI2cConfig(NULL, false, &bus));
    REJECT_UNCHANGED(bus, BatteryParseI2cConfig(TestNode("partial_bus"), true, &bus));
    assert(BatteryParseI2cConfig(TestNode("partial_bus"), false, &bus) == HDF_SUCCESS);
    assert(bus.i2cAddress == 0x62 && !bus.i2cBus && !bus.chipId);
    assert(BatteryParseI2cConfig(TestNode("gauge"), false, &bus) == HDF_SUCCESS);
    assert(!bus.i2cAddress && !bus.i2cBus && !bus.chipId);
}

static void TestChargeLimits(void)
{
    struct BatteryChargeLimits limits;
    const char *bad[] = {"empty", "gauge", "no_cv", "no_cc", "no_iin"};
    assert(BatteryParseChargeLimits(TestNode("charger"), &limits) == HDF_SUCCESS);
    assert(limits.chargeVoltageUv == 4200000 && limits.chargeCurrentUa == 1200000 &&
        limits.inputCurrentUa == 1000000);
    assert(BatteryParseChargeLimits(TestNode("charger"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(limits, BatteryParseChargeLimits(NULL, &limits));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(limits, BatteryParseChargeLimits(TestNode(bad[i]), &limits));
    }
}

static void TestCellBounds(void)
{
    struct BatteryCellConfig cell;
    assert(BatteryParseCellConfig(TestNode("minimum"), &cell) == HDF_SUCCESS);
    assert(cell.fullCapacityMah == 100 && cell.internalResistanceUohm == 0);
    assert(BatteryParseCellConfig(TestNode("maximum"), &cell) == HDF_SUCCESS);
    assert(cell.fullCapacityMah == 20000 && cell.internalResistanceUohm == 1000000);
    assert(strlen(cell.technology) == BATTERY_TECHNOLOGY_SIZE - 1);
    assert(cell.ocvCount == 3 && cell.ocv[1].voltageUv == 3800000 && cell.ocv[1].socPermille == 500);
}

static void TestCellInvalid(void)
{
    const char *bad[] = {"empty", "small_cell", "large_cell", "high_r", "empty_tech", "long_tech",
        "empty_cell_name", "no_id"};
    struct BatteryCellConfig cell = {.fullCapacityMah = 1900};
    assert(BatteryParseCellConfig(TestNode("cell"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(cell, BatteryParseCellConfig(NULL, &cell));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(cell, BatteryParseCellConfig(TestNode(bad[i]), &cell));
    }
}

static void TestCurveArguments(void)
{
    const struct DeviceResourceNode *node = TestNode("min_curve");
    struct BatteryOcvPoint points[BATTERY_OCV_MAX_POINTS] = {{0}};
    uint32_t count = 99;
    assert(BatteryParseOcvTable(NULL, 4500000, points, &count) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseOcvTable(node, 4500000, NULL, &count) == HDF_ERR_INVALID_PARAM);
    assert(BatteryParseOcvTable(node, 4500000, points, NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(points, BatteryParseOcvTable(node, 4499999, points, &count));
    assert(count == 99);
    assert(BatteryParseOcvTable(node, 4500000, points, &count) == HDF_SUCCESS);
    assert(count == 2 && points[0].voltageUv == 2000000 && points[1].voltageUv == 4500000);
    assert(!points[0].socPermille && points[1].socPermille == 1000);
}

static void TestCurveErrors(void)
{
    const char *bad[] = {"empty", "short_curve", "odd_curve", "below_curve", "volt_dup", "volt_reverse",
        "soc_dup", "soc_reverse", "bad_begin", "bad_end", "high_soc"};
    struct BatteryOcvPoint points[BATTERY_OCV_MAX_POINTS];
    uint32_t count = 17;
    memset(points, 0x5a, sizeof(points));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(points, BatteryParseOcvTable(TestNode(bad[i]), 4500000, points, &count));
        assert(count == 17);
    }
}

static void TestGaugeProfile(void)
{
    struct Ump9620FguConfig config = {0};
    assert(BatteryParseUmp9620Config(TestNode("gauge"), &config) == HDF_SUCCESS);
    assert(config.fullCapacityMah == 3000 && config.ocvCount == 3);
    assert(config.device.deviceId == 11 && !config.i2c.i2cAddress);
    REJECT_UNCHANGED(config, BatteryParseUmp9620Config(NULL, &config));
    REJECT_UNCHANGED(config, BatteryParseUmp9620Config(TestNode("charger"), &config));
    REJECT_UNCHANGED(config, BatteryParseUmp9620Config(TestNode("foreign_gauge"), &config));
    REJECT_UNCHANGED(config, BatteryParseUmp9620Config(TestNode("old_version"), &config));
    assert(BatteryParseUmp9620Config(TestNode("gauge"), NULL) == HDF_ERR_INVALID_PARAM);
}

static void TestManagementMode(void)
{
    struct BatteryManagementConfig cfg;
    assert(BatteryManagementParseConfig(TestNode("cell"), &cfg) == HDF_SUCCESS);
    assert(cfg.mode == BATTERY_MANAGEMENT_CONTROL && cfg.profileVerified && cfg.policy == &g_batteryHardwarePolicy);
    assert(cfg.profile.maxInputVoltageUv == 5000000);
    assert(BatteryManagementParseConfig(TestNode("cell_observe"), &cfg) == HDF_SUCCESS);
    assert(cfg.mode == BATTERY_MANAGEMENT_OBSERVE && !cfg.profileVerified);
    assert(BatteryManagementParseConfig(TestNode("other_cell"), &cfg) == HDF_SUCCESS);
    assert(cfg.mode == BATTERY_MANAGEMENT_OBSERVE && cfg.policy == &g_batteryMonitorPolicy);
}

static void TestManagementErrors(void)
{
    const char *bad[] = {"cell_no_version", "legacy", "old_version", "cell_mode_bad", "cell_unverified",
        "cell_conflict", "cell_two", "cell_unknown", "cell_age", "cell_confirm", "cell_estimator",
        "cell_publish", "cell_simple", "foreign_cell", "duplicate"};
    struct BatteryManagementConfig config = {0};
    assert(BatteryManagementParseConfig(TestNode("cell_observe"), &config) == HDF_SUCCESS);
    assert(BatteryManagementParseConfig(TestNode("cell"), NULL) == HDF_ERR_INVALID_PARAM);
    REJECT_UNCHANGED(config, BatteryManagementParseConfig(NULL, &config));
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(config, BatteryManagementParseConfig(TestNode(bad[i]), &config));
    }
}

static void TestSamplingModes(void)
{
    struct BatterySamplingConfig cfg = {0};
    assert(BatteryParseSamplingConfig(TestNode("fixed"), &cfg) == HDF_SUCCESS);
    assert(cfg.policy == &g_batteryFixedSamplingPolicy && cfg.defaultIntervalMs == 100);
    assert(BatteryParseSamplingConfig(TestNode("adaptive"), &cfg) == HDF_SUCCESS);
    assert(cfg.policy == &g_batteryAdaptiveSamplingPolicy && cfg.defaultIntervalMs == 8000);
    assert(BatteryParseSamplingConfig(TestNode("custom"), &cfg) == HDF_SUCCESS);
    assert(cfg.policy == &g_batteryCustomSamplingPolicy);
    assert(BatteryParseSamplingConfig(NULL, &cfg) == HDF_SUCCESS && !cfg.policy);
}

static void TestSamplingErrors(void)
{
    const char *bad[] = {"not_node", "fast", "slow", "zero_retry", "bad_merge", "bad_notify",
        "bad_policy", "numeric_policy"};
    struct BatterySamplingConfig cfg = {0};
    assert(BatteryParseSamplingConfig(TestNode("fixed"), &cfg) == HDF_SUCCESS);
    assert(BatteryParseSamplingConfig(NULL, NULL) == HDF_ERR_INVALID_PARAM);
    for (size_t i = 0; i < COUNT(bad); ++i) {
        REJECT_UNCHANGED(cfg, BatteryParseSamplingConfig(TestNode(bad[i]), &cfg));
    }
}

static void TestLegacyEstimator(void)
{
    struct BatteryManagementConfig cfg = {0};
    assert(BatteryManagementParseConfig(TestNode("cell"), &cfg) == HDF_SUCCESS);
    REJECT_UNCHANGED(cfg, BatteryManagementParseConfig(TestNode("legacy_bad_estimator"), &cfg));
}

static void TestIncompletePolicies(void)
{
    const char *names[] = {"incomplete_standard", "incomplete_hardware", "bad_cell_policy",
        "bad_cell_curve", "simple_no_temp", "simple_charger"};
    struct BatteryManagementConfig cfg = {0};
    assert(BatteryManagementParseConfig(TestNode("cell_observe"), &cfg) == HDF_SUCCESS);
    for (size_t i = 0; i < COUNT(names); ++i) {
        REJECT_UNCHANGED(cfg, BatteryManagementParseConfig(TestNode(names[i]), &cfg));
    }
}

static void TestCombinedProfile(void)
{
    struct BatteryProfile p = {
        .designCapacityMah = 3000, .minVoltageUv = 2600000, .prechargeVoltageUv = 3000000,
        .voltageUv = 4200000, .chargeCurrentUa = 1200000, .inputCurrentUa = 1000000,
        .prechargeCurrentUa = 100000, .terminationCurrentUa = 100000, .rechargeDropUv = 150000,
        .topOffMarginUv = 50000, .topOffCurrentUa = 500000, .voltageHysteresisUv = 30000,
        .coldDeciC = 0, .hotDeciC = 450, .temperatureHysteresisDeciC = 20,
        .topOffHoldMs = 30000, .prechargeTimeoutMs = 60000, .chargeTimeoutMs = 3600000,
        .sampleMaxAgeMs = 10000, .integrationMaxGapMs = 10000, .restCurrentUa = 50000,
        .restTimeMs = 300000, .restCorrectionIntervalMs = 60000, .restCorrectionPermille = 5,
        .displayStepMs = 60000, .ocvCount = 2, .ocv = {{3200000, 0}, {4200000, 1000}},
    };
    assert(BatteryProfileValidate(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryProfileValidate(&p) == HDF_SUCCESS);
    p.fullVoltageUv = 4150000;
    assert(BatteryProfileValidate(&p) == HDF_ERR_INVALID_PARAM);
    p.fullCurrentUa = 100000;
    assert(BatteryProfileValidate(&p) == HDF_SUCCESS);
    p.fullVoltageUv = p.voltageUv - p.rechargeDropUv;
    assert(BatteryProfileValidate(&p) == HDF_ERR_INVALID_PARAM);
    ++p.fullVoltageUv;
    assert(BatteryProfileValidate(&p) == HDF_SUCCESS);
    p.ocv[1].socPermille = 999;
    assert(BatteryStandardProfileValidate(&p) == HDF_SUCCESS);
    assert(BatteryProfileValidate(&p) == HDF_ERR_INVALID_PARAM);
}

const struct NativeTest configTests[] = {
    {"config.LegacyEstimator", TestLegacyEstimator},
    {"config.IncompletePolicies", TestIncompletePolicies},
    {"config.CombinedProfile", TestCombinedProfile},
    {"config.IdentityOutputs", TestIdentityOutputs},
    {"config.IdentityNodes", TestIdentityNodes},
    {"config.Relationship", TestRelationship},
    {"config.RelationshipErrors", TestRelationshipErrors},
    {"config.DeviceFields", TestDeviceFields},
    {"config.InputType", TestInputType},
    {"config.I2cBounds", TestI2cBounds},
    {"config.I2cOptional", TestI2cOptional},
    {"config.ChargeLimits", TestChargeLimits},
    {"config.CellBounds", TestCellBounds},
    {"config.CellInvalid", TestCellInvalid},
    {"config.CurveArguments", TestCurveArguments},
    {"config.CurveErrors", TestCurveErrors},
    {"config.GaugeProfile", TestGaugeProfile},
    {"config.ManagementMode", TestManagementMode},
    {"config.ManagementErrors", TestManagementErrors},
    {"config.SamplingModes", TestSamplingModes},
    {"config.SamplingErrors", TestSamplingErrors},
    {NULL, NULL},
};
