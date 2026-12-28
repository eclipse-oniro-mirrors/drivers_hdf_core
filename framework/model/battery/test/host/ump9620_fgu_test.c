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

/* Exercise the native gauge through its HDF entry and published snapshots. */
#include <string.h>
#include "native_test.h"

#define CAPACITY_BITS (BATTERY_CAPACITY | BATTERY_REMAINING_CAPACITY)
#define CELL_FULL_UAH 5108000
#define SAVE_MS 60000U
#define HOUR_MS 3600000U

static void ExpectCapacity(struct BatterySnapshot s, int display, int remainingUah)
{
    assert((s.validMask & (CAPACITY_BITS | BATTERY_FULL_CAPACITY)) == (CAPACITY_BITS | BATTERY_FULL_CAPACITY));
    assert(s.capacityPercent == display && s.fullCapacityUah == CELL_FULL_UAH);
    assert(s.remainingCapacityUah == remainingUah);
}

static void ExpectNoSoc(struct BatterySnapshot s)
{
    assert(!(s.validMask & CAPACITY_BITS));
    assert((s.validMask & (BATTERY_VOLTAGE | BATTERY_CURRENT)) == (BATTERY_VOLTAGE | BATTERY_CURRENT));
    assert(s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_READY);
}

static void TestPowerOn(void)
{
    struct HdfDeviceObject device = {0};
    assert(OpenGauge(&device) == HDF_SUCCESS);
    struct HdfDeviceIoClient client = {.device = &device};
    assert(device.service->Dispatch(&client, HDF_BATTERY_GET_SNAPSHOT, NULL, NULL) == HDF_ERR_NOT_SUPPORT);
    assert(device.service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, NULL, NULL) == HDF_ERR_NOT_SUPPORT);
    assert(!pmic.samples && !pmic.calibrationReads && !pmic.writes);
    struct BatterySnapshot s = Advance(0);
    ExpectCapacity(s, 65, 3320200);
    assert(s.present && s.voltageUv == 3800000 && s.currentUa == 0);
    assert((s.validMask & BATTERY_TECHNOLOGY) && strcmp(s.technology, "Li-poly") == 0);
    assert(s.devices[BATTERY_GAUGE].deviceId == 2 && pmic.calibrationReads == 1);
    assert(!pmic.writes);
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_ump9620FguEntryHdfEntry;
    entry->Release(&device);
    assert(!device.service && !device.priv);
}

static void TestAdcPolarity(void)
{
    StartGauge();
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC + MOCK_ONE_AMP_ADC;
    assert(Advance(0).currentUa == 1000000);
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC - MOCK_ONE_AMP_ADC;
    assert(Advance(1000).currentUa == -1000000);
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC;
    assert(Advance(1000).currentUa == 0);
}

static void TestAverage(void)
{
    StartGauge();
    MOCK_REG(MOCK_BUFFER) = MOCK_ZERO_ADC - MOCK_ONE_AMP_ADC;
    MOCK_REG(MOCK_BUFFER + 28) = MOCK_ZERO_ADC + 1;
    struct BatterySnapshot s = Advance(0);
    /* (-1000 + 1) mA over eight samples, truncated toward zero. */
    assert((s.validMask & BATTERY_CURRENT_AVERAGE) && s.currentAverageUa == -124000);
    assert(s.currentUa == 0);
}

static void TestAverageFailure(void)
{
    StartGauge();
    pmic.failedReg = MOCK_BUFFER + 12;
    struct BatterySnapshot s = Advance(0);
    ExpectCapacity(s, 65, 3320200);
    assert(!(s.validMask & BATTERY_CURRENT_AVERAGE));
    pmic.failedReg = 0;
    MOCK_REG(MOCK_BUFFER) = 0x10000;
    assert(!(Advance(2000).validMask & BATTERY_CURRENT_AVERAGE));
    MOCK_REG(MOCK_BUFFER) = MOCK_ZERO_ADC;
    assert(Advance(2000).validMask & BATTERY_CURRENT_AVERAGE);
}

static void TestInvalidPocv(void)
{
    MOCK_REG(MOCK_STATUS) = 0x80;
    StartGauge();
    /* 3.800 V between the product's 30% and 35% points, 341 permille. */
    ExpectCapacity(Advance(0), 34, 341 * 5108);
}

static void TestInvalidPoci(void)
{
    MOCK_REG(MOCK_POCI) = 0x8000;
    StartGauge();
    ExpectCapacity(Advance(0), 34, 341 * 5108);
}

static void TestLoadCompensation(void)
{
    pmic.failedReg = MOCK_POCV;
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC - MOCK_ONE_AMP_ADC;
    /* 3.800 V discharging at 1 A with 164 mOhm gives OCV 3.964 V. */
    StartGauge();
    ExpectCapacity(Advance(0), 59, 591 * 5108);
}

static void TestCurveEndpoints(void)
{
    MOCK_REG(MOCK_POCV) = 2380; /* 3.4 V */
    StartGauge();
    ExpectCapacity(Advance(0), 0, 0);
    StopGauge();
    MOCK_REG(MOCK_POCV) = 3080; /* 4.4 V */
    StartGauge();
    ExpectCapacity(Advance(0), 100, CELL_FULL_UAH);
}

static void TestSavedPair(void)
{
    MOCK_REG(MOCK_DISPLAY) = 0x562a; /* 42.6% display */
    MOCK_REG(MOCK_NORMAL) = 0x0028; /* 40% raw */
    StartGauge();
    struct BatterySnapshot s = Advance(0);
    ExpectCapacity(s, 43, 2043200);
    assert(pmic.writes == 0);
}

static void TestBadDisplay(void)
{
    MOCK_REG(MOCK_DISPLAY) = 0x5a05; /* invalid decimal nibble */
    MOCK_REG(MOCK_NORMAL) = 40;
    StartGauge();
    ExpectCapacity(Advance(0), 65, 3320200);
}

static void TestBadNormal(void)
{
    MOCK_REG(MOCK_DISPLAY) = 0x502a;
    MOCK_REG(MOCK_NORMAL) = 0xfff;
    StartGauge();
    ExpectCapacity(Advance(0), 42, 2145360);
    Advance(SAVE_MS);
    assert(MOCK_REG(MOCK_NORMAL) == 42);
}

static void TestRtcBoundary(void)
{
    MOCK_REG(MOCK_DISPLAY) = 0x505a;
    MOCK_REG(MOCK_NORMAL) = 90;
    pmic.shutdownSeconds = 899;
    StartGauge();
    ExpectCapacity(Advance(0), 90, 4597200);
    StopGauge();
    pmic.shutdownSeconds = 900;
    StartGauge();
    /* 65% POCV outside low-density ranges permits a 15-point spread. */
    ExpectCapacity(Advance(0), 80, 4086400);
    assert(MOCK_REG(MOCK_DISPLAY) == 0x5050 && pmic.writes == 4);
}

static void TestLowDensityCorrection(void)
{
    MOCK_REG(MOCK_POCV) = 2520; /* 3.600 V in the low-density region */
    pmic.shutdownSeconds = 901;
    StartGauge();
    /* 38 permille at 3.600 V. An initial 90% must be clipped to 68 permille. */
    MOCK_REG(MOCK_DISPLAY) = 0x505a;
    MOCK_REG(MOCK_NORMAL) = 90;
    ExpectCapacity(Advance(0), 7, 68 * 5108);
}

static void TestRtcUnavailable(void)
{
    MOCK_REG(MOCK_DISPLAY) = 0x500a;
    MOCK_REG(MOCK_NORMAL) = 10;
    pmic.shutdownSeconds = HDF_ERR_IO;
    StartGauge();
    ExpectCapacity(Advance(0), 10, 510800);
    assert(!pmic.writes);
}

static void TestCounterWrapUp(void)
{
    StartGauge();
    uint32_t start = UINT32_MAX - 128;
    MockCounter(start);
    Advance(0);
    MockCounter(start + MOCK_ONE_AH);
    ExpectCapacity(Advance(HOUR_MS), 85, 4320200);
}

static void TestCounterWrapDown(void)
{
    StartGauge();
    MockCounter(100);
    Advance(0);
    MockCounter(100U - MOCK_ONE_AH);
    ExpectCapacity(Advance(HOUR_MS), 45, 2320200);
}

static void TestCounterClamp(void)
{
    StartGauge();
    Advance(0);
    MockCounter(3 * MOCK_ONE_AH);
    ExpectCapacity(Advance(HOUR_MS), 100, CELL_FULL_UAH);
    MockCounter(0U - 3 * MOCK_ONE_AH);
    ExpectCapacity(Advance(HOUR_MS), 0, 0);
}

static void TestCounterCarry(void)
{
    pmic.tornReads = 2;
    StartGauge();
    ExpectCapacity(Advance(0), 65, 3320200);
    assert(pmic.highReads == 6);
}

static void TestCounterUnstable(void)
{
    pmic.tornReads = 3;
    StartGauge();
    ExpectNoSoc(Advance(0));
    assert(pmic.highReads == 6 && pmic.warnings[UMP9620_FGU_WARN_SOC_UNAVAILABLE] == 1);
    ExpectCapacity(Advance(1000), 65, 3320200);
}

static void TestCounterIo(void)
{
    pmic.failedReg = MOCK_COUNT_LOW;
    StartGauge();
    ExpectNoSoc(Advance(0));
    pmic.failedReg = 0;
    ExpectCapacity(Advance(1000), 65, 3320200);
}

static void TestCounterJump(void)
{
    StartGauge();
    Advance(0);
    MockCounter(MOCK_ONE_AH);
    ExpectNoSoc(Advance(500)); /* Physically impossible change over 500 ms. */
    MockCounter(MOCK_ONE_AH * 2);
    ExpectCapacity(Advance(HOUR_MS), 85, 4320200);
}

static void TestClockRollback(void)
{
    StartGauge();
    Advance(10000);
    nowMs -= 2000;
    ExpectNoSoc(Advance(0));
    ExpectCapacity(Advance(2000), 65, 3320200);
}

static void TestCounterLongGap(void)
{
    StartGauge();
    Advance(0);
    MockCounter(100);
    ExpectNoSoc(Advance(24 * HOUR_MS));
    ExpectCapacity(Advance(1000), 65, 3320200);
}

static void TestDelayedWrite(void)
{
    StartGauge();
    Advance(0);
    Advance(SAVE_MS - 1);
    assert(!pmic.writes);
    Advance(1);
    /* STATUS1 stores SOC in bits 11:0. The upper nibble must survive the write. */
    assert(pmic.writes == 4 && MOCK_REG(MOCK_DISPLAY) == 0x5041 && MOCK_REG(MOCK_NORMAL) == 0xf041);
    Advance(SAVE_MS);
    assert(pmic.writes == 4);
}

static void TestInterruptedWrite(void)
{
    /* Break each of invalidate, raw, display and commit in turn. */
    for (unsigned int i = 1; i <= 4; ++i) {
        MockPmicInit();
        StartGauge();
        Advance(0);
        pmic.failWrite = i;
        ExpectCapacity(Advance(SAVE_MS), 65, 3320200);
        assert(pmic.writes == i && pmic.warnings[UMP9620_FGU_WARN_SAVE_SOC] == 1);
        assert((MOCK_REG(MOCK_DISPLAY) & 0xf000) == 0xf000);
        Advance(SAVE_MS - 1);
        assert(pmic.writes == i);
        Advance(1);
        assert(pmic.writes == i + 4 && MOCK_REG(MOCK_DISPLAY) == 0x5041);
        StopGauge();
    }
}

static void TestReboot(void)
{
    StartGauge();
    Advance(0);
    Advance(SAVE_MS);
    StopGauge();
    MOCK_REG(MOCK_POCV) = 2380;
    StartGauge();
    ExpectCapacity(Advance(0), 65, 3320200);
}

static void TestRemoval(void)
{
    StartGauge();
    Advance(0);
    pmic.present = 0;
    struct BatterySnapshot s = Advance(1000);
    assert((s.validMask & BATTERY_PRESENT) && !s.present && !(s.validMask & (CAPACITY_BITS | BATTERY_VOLTAGE)));
    assert(pmic.writes == 1);
    Advance(SAVE_MS);
    assert(pmic.writes == 1);
    pmic.present = 1;
    ExpectCapacity(Advance(1000), 34, 341 * 5108); /* Ignore stale boot data. */
}

static void TestInvalidationRetry(void)
{
    pmic.present = 0;
    pmic.failWrite = 1;
    StartGauge();
    Advance(0);
    assert(pmic.warnings[UMP9620_FGU_WARN_INVALIDATE_SOC] == 1 && pmic.writes == 1);
    Advance(SAVE_MS - 1);
    assert(pmic.writes == 1);
    Advance(1);
    assert(pmic.writes == 2);
}

static void TestFullCalibration(void)
{
    StartGauge();
    assert(BatteryDeviceManagerCalibrateFull() == HDF_ERR_NOT_SUPPORT);
    Advance(0);
    assert(BatteryDeviceManagerCalibrateFull() == HDF_SUCCESS);
    assert(MOCK_REG(MOCK_DISPLAY) == 0x5064 && MOCK_REG(MOCK_NORMAL) == 0xf064);
    ExpectCapacity(Advance(1000), 100, CELL_FULL_UAH);
    MockCounter(0U - MOCK_ONE_AH);
    ExpectCapacity(Advance(HOUR_MS), 80, 4108000);
}

static void TestCalibrationAfterRemoval(void)
{
    StartGauge();
    Advance(0);
    pmic.present = 0;
    assert(BatteryDeviceManagerCalibrateFull() == HDF_ERR_IO && !pmic.locked && !pmic.writes);
    Advance(1000);
    assert(BatteryDeviceManagerCalibrateFull() == HDF_ERR_DEVICE_BUSY);
}

static void TestEfuseRetry(void)
{
    pmic.calibrationError = HDF_ERR_IO;
    StartGauge();
    struct BatterySnapshot s = Advance(0);
    assert(!s.validMask && pmic.warnings[UMP9620_FGU_WARN_CALIBRATION] == 1);
    assert(!pmic.samples && pmic.calibrationReads == 1);
    pmic.calibrationError = 0;
    ExpectCapacity(Advance(1000), 65, 3320200);
    Advance(2000);
    assert(pmic.calibrationReads == 2);
}

static void TestBadAdc(void)
{
    StartGauge();
    MOCK_REG(MOCK_VOLTAGE) = 0x10000;
    assert(!Advance(0).validMask);
    MOCK_REG(MOCK_VOLTAGE) = 2660;
    MOCK_REG(MOCK_CURRENT) = 0xffff;
    assert(!Advance(2000).validMask);
    assert(pmic.warnings[UMP9620_FGU_WARN_SAMPLE] == 2);
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC;
    ExpectCapacity(Advance(4000), 65, 3320200);
}

static void TestReadRecovery(void)
{
    StartGauge();
    Advance(0);
    pmic.failedReg = MOCK_CURRENT;
    struct BatterySnapshot s = Advance(2000);
    assert(!s.validMask && s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_ERROR);
    pmic.failedReg = 0;
    ExpectCapacity(Advance(500), 65, 3320200);
    assert(pmic.calibrationReads == 1);
}

static void TestSuspendCount(void)
{
    StartGauge();
    Advance(0);
    unsigned int samples = pmic.samples;
    BatteryManagerSuspend();
    MockCounter(0U - MOCK_ONE_AH);
    assert(!Advance(HOUR_MS).validMask && pmic.samples == samples);
    BatteryManagerResume();
    ExpectCapacity(Advance(0), 45, 2320200);
}

const struct NativeTest gaugeTests[] = {
    {"fgu.PowerOn", TestPowerOn},
    {"fgu.AdcPolarity", TestAdcPolarity},
    {"fgu.Average", TestAverage},
    {"fgu.AverageFailure", TestAverageFailure},
    {"fgu.InvalidPocv", TestInvalidPocv},
    {"fgu.InvalidPoci", TestInvalidPoci},
    {"fgu.LoadCompensation", TestLoadCompensation},
    {"fgu.CurveEndpoints", TestCurveEndpoints},
    {"fgu.SavedPair", TestSavedPair},
    {"fgu.BadDisplay", TestBadDisplay},
    {"fgu.BadNormal", TestBadNormal},
    {"fgu.RtcBoundary", TestRtcBoundary},
    {"fgu.LowDensityCorrection", TestLowDensityCorrection},
    {"fgu.RtcUnavailable", TestRtcUnavailable},
    {"fgu.CounterWrapUp", TestCounterWrapUp},
    {"fgu.CounterWrapDown", TestCounterWrapDown},
    {"fgu.CounterClamp", TestCounterClamp},
    {"fgu.CounterCarry", TestCounterCarry},
    {"fgu.CounterUnstable", TestCounterUnstable},
    {"fgu.CounterIo", TestCounterIo},
    {"fgu.CounterJump", TestCounterJump},
    {"fgu.ClockRollback", TestClockRollback},
    {"fgu.CounterLongGap", TestCounterLongGap},
    {"fgu.DelayedWrite", TestDelayedWrite},
    {"fgu.InterruptedWrite", TestInterruptedWrite},
    {"fgu.Reboot", TestReboot},
    {"fgu.Removal", TestRemoval},
    {"fgu.InvalidationRetry", TestInvalidationRetry},
    {"fgu.FullCalibration", TestFullCalibration},
    {"fgu.CalibrationAfterRemoval", TestCalibrationAfterRemoval},
    {"fgu.EfuseRetry", TestEfuseRetry},
    {"fgu.BadAdc", TestBadAdc},
    {"fgu.ReadRecovery", TestReadRecovery},
    {"fgu.SuspendCount", TestSuspendCount},
    {NULL, NULL},
};
