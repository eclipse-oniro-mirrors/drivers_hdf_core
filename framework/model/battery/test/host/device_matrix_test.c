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

/* HCS bindings and the real management loop with a native FGU and a simulated charger. */
#include "battery_config_parser.h"
#include "native_test.h"

static struct {
    bool enabled;
    bool ioError;
    unsigned int reads;
    unsigned int writes;
} charger;
static struct BatteryManagementConfig config;

static int32_t ChargerRead(void *context, struct BatteryDeviceSample *sample)
{
    assert(context == &charger);
    ++charger.reads;
    if (charger.ioError) {
        return HDF_ERR_IO;
    }
    sample->snapshot.validMask = BATTERY_PLUG | BATTERY_STATUS;
    sample->snapshot.plugged = HDF_BATTERY_PLUG_USB;
    sample->snapshot.status = charger.enabled ? HDF_BATTERY_STATUS_CHARGING : HDF_BATTERY_STATUS_NOT_CHARGING;
    sample->input = (struct BatteryInput){
        .onlineKnown = true, .online = true, .sink = true, .capabilityKnown = true,
        .maxCurrentUa = 500000, .voltageUv = 5000000, .sampledAtMs = sample->sampledAtMs,
    };
    sample->feedback.valid = true;
    sample->feedback.stage = charger.enabled ? BATTERY_STAGE_ACTIVE : BATTERY_STAGE_IDLE;
    sample->feedback.sampledAtMs = sample->sampledAtMs;
    return HDF_SUCCESS;
}

static int32_t Apply(void *context, const struct BatteryChargePlan *plan, struct BatteryChargePlan *actual)
{
    assert(context == &charger);
    ++charger.writes;
    charger.enabled = plan->enable;
    *actual = *plan;
    return HDF_SUCCESS;
}

static void StartManagement(void)
{
    assert(BatteryManagementParseConfig(TestNode("wukong100_battery"), &config) == HDF_SUCCESS);
    assert(config.mode == BATTERY_MANAGEMENT_CONTROL);
    assert(BatteryManagementStart(&config, &config) == HDF_SUCCESS);
}

static void StartCharger(void)
{
    static const struct BatteryOps sampling = {.read = ChargerRead};
    static const struct BatteryChargerOps control = {.apply = Apply};
    assert(BatteryRegister(BATTERY_CHARGER, TestNode("wukong100_sc8960x_charger"), &sampling, &charger)
        == HDF_SUCCESS);
    assert(BatteryRegisterChargerOps(&control, &charger) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_CHARGER, &charger) == HDF_SUCCESS);
}

static void Finish(void)
{
    BatteryUnregister(BATTERY_CHARGER, &charger);
    assert(!charger.enabled);
    assert(BatteryManagementStop(&config) == HDF_SUCCESS);
}

static void TestNoDevices(void)
{
    StartManagement();
    assert(!BatteryManagerSample());
    struct BatterySnapshot s = Advance(0);
    assert(!s.validMask && !BatteryGetDeviceCount(false));
    assert(s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_EMPTY);
    assert(s.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_EMPTY);
    Finish();
}

static void TestGaugeFirst(void)
{
    StartGauge();
    StartManagement();
    struct BatterySnapshot s = Advance(0);
    assert((s.validMask & BATTERY_CAPACITY) && !(s.validMask & BATTERY_CHARGER_V2_FIELDS));
    assert(s.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_EMPTY && !charger.writes);
    StartCharger();
    s = Advance(0);
    assert(BatteryGetDeviceCount(true) == 2 && s.plugged == HDF_BATTERY_PLUG_USB && charger.enabled);
    Finish();
}

static void TestChargerFirst(void)
{
    StartManagement();
    StartCharger();
    struct BatterySnapshot s = Advance(0);
    assert((s.validMask & BATTERY_PLUG) && !(s.validMask & BATTERY_GAUGE_FIELDS));
    assert(!charger.enabled && s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_EMPTY);
    StartGauge();
    Advance(0);
    assert(charger.enabled && BatteryGetDeviceCount(true) == 2);
    Finish();
}

static void TestProbeRollback(void)
{
    struct HdfDeviceObject failed = {0};
    pmic.openError = HDF_ERR_IO;
    assert(OpenGauge(&failed) == HDF_ERR_IO && !failed.priv);
    assert(!BatteryGetDeviceCount(false));
    MockPmicCheckReleased();
    pmic.openError = 0;
    StartGauge();
    assert(Advance(0).capacityPercent == 65);
}

static void TestDuplicateGauge(void)
{
    struct HdfDeviceObject duplicate = {0};
    StartGauge();
    assert(OpenGauge(&duplicate) == HDF_ERR_DEVICE_BUSY && !duplicate.priv);
    assert(pmic.handles == 1 && !pmic.calibrationReads);
    assert(Advance(0).capacityPercent == 65 && pmic.calibrationReads == 1);
}

static void TestGaugeWaiting(void)
{
    StartManagement();
    StartCharger();
    pmic.beginError = HDF_ERR_DEVICE_BUSY;
    StartGauge();
    struct BatterySnapshot s = Advance(0);
    assert(s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_REGISTERED);
    assert(!charger.enabled && (s.validMask & BATTERY_STATUS));
    pmic.beginError = 0;
    Advance(999);
    assert(!charger.enabled && !pmic.samples);
    Advance(1);
    assert(charger.enabled && BatteryGetDeviceCount(true) == 2);
    Finish();
}

static void TestPresenceFailure(void)
{
    StartManagement();
    StartCharger();
    StartGauge();
    Advance(0);
    assert(charger.enabled);
    pmic.present = HDF_ERR_IO;
    struct BatterySnapshot s = Advance(2000);
    assert(!(s.validMask & BATTERY_PRESENT) && (s.validMask & BATTERY_PLUG) && !charger.enabled);
    pmic.present = 0;
    s = Advance(500);
    assert((s.validMask & BATTERY_PRESENT) && !s.present && !charger.enabled);
    pmic.present = 1;
    s = Advance(5000);
    assert(s.present && charger.enabled);
    Finish();
}

static void TestChargerFailure(void)
{
    StartManagement();
    StartGauge();
    StartCharger();
    Advance(0);
    assert(charger.enabled);
    charger.ioError = true;
    struct BatterySnapshot s = Advance(2000);
    assert(!charger.enabled && (s.validMask & BATTERY_CAPACITY) && !(s.validMask & BATTERY_PLUG));
    assert(s.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_ERROR);
    charger.ioError = false;
    Advance(500);
    assert(charger.enabled && charger.reads == 3);
    Finish();
}

static void TestGaugeRebind(void)
{
    StartManagement();
    StartGauge();
    StartCharger();
    Advance(0);
    assert(charger.enabled);
    StopGauge();
    struct BatterySnapshot s = Advance(0);
    assert(!(s.validMask & BATTERY_CAPACITY) && !charger.enabled);
    MOCK_REG(MOCK_POCV) = 2380;
    StartGauge();
    s = Advance(0);
    assert((s.validMask & BATTERY_CAPACITY) && s.capacityPercent == 0 && s.present);
    assert(pmic.calibrationReads == 2);
    Finish();
}

static void TestChargerRemoval(void)
{
    StartManagement();
    StartGauge();
    StartCharger();
    Advance(0);
    assert(charger.enabled);
    BatteryUnregister(BATTERY_CHARGER, &charger);
    assert(!charger.enabled);
    struct BatterySnapshot s = Advance(0);
    assert((s.validMask & BATTERY_CAPACITY) && !(s.validMask & BATTERY_CHARGER_V2_FIELDS));
    assert(BatteryGetDeviceCount(true) == 1);
    StartCharger();
    Advance(0);
    assert(charger.enabled);
    Finish();
}

const struct NativeTest deviceTests[] = {
    {"devices.NoDevices", TestNoDevices},
    {"devices.GaugeFirst", TestGaugeFirst},
    {"devices.ChargerFirst", TestChargerFirst},
    {"devices.ProbeRollback", TestProbeRollback},
    {"devices.DuplicateGauge", TestDuplicateGauge},
    {"devices.GaugeWaiting", TestGaugeWaiting},
    {"devices.PresenceFailure", TestPresenceFailure},
    {"devices.ChargerFailure", TestChargerFailure},
    {"devices.GaugeRebind", TestGaugeRebind},
    {"devices.ChargerRemoval", TestChargerRemoval},
    {NULL, NULL},
};
