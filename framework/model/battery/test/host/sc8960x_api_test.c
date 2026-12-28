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

/* Unit tests of the public chip API. Only I2C, PMIC, mutex and watchdog
 * services are simulated. The chip object and register codec are real. */
#include <stdio.h>
#include <string.h>
#include "i2c_if.h"
#include "osal_mutex.h"
#include "sc8960x_charger.h"
#include "sc8960x_watchdog.h"
#include "native_test.h"

enum Register {
    INPUT = 0, POWER = 1, CURRENT = 2, PRETERM = 3, VOLTAGE = 4, TIMER = 5, INPUT_VOLTAGE = 6,
    MISC = 7, STATUS = 8, FAULT = 9, DPM = 10, ID = 11,
};

enum Failure {
    NONE, MUTEX_INIT, MUTEX_LOCK, WATCHDOG_CREATE, BUS_OPEN, PMIC_OPEN, PMIC_READ, PMIC_WRITE,
};

struct Sc8960xPmic {
    bool open;
    bool disabled;
};

struct Sc8960xWatchdog {
    bool created;
    bool running;
};

static struct {
    struct Sc8960xWatchdog watchdog;
    struct Sc8960xPmic power;
    struct OsalMutex *mutex;
    bool locked;
    bool bus;
    enum Failure failure;
    unsigned int failAt;
    unsigned int transfers;
    unsigned int writes;
    unsigned int faultReads;
    uint8_t reg[SC8960X_REGISTER_COUNT];
} hw = {.reg = {[ID] = 0x18}};

static const struct Sc8960xConfig board = {
    .i2cBus = 6, .i2cAddress = 0x6b, .initializeHardware = 1, .idMask = 0x7f, .idValue = 0x18,
    .limits = {
        .chargeCurrentUa = 1980000, .inputCurrentUa = 2000000, .chargeVoltageUv = 4432000,
        .inputVoltageUv = 4432000, .terminationCurrentUa = 150000, .ovpCode = 1,
    },
};

int32_t OsalMutexInit(struct OsalMutex *mutex)
{
    assert(mutex && !hw.mutex);
    if (hw.failure == MUTEX_INIT) {
        return HDF_FAILURE;
    }
    hw.mutex = mutex;
    return HDF_SUCCESS;
}

int32_t OsalMutexLock(struct OsalMutex *mutex)
{
    assert(mutex && mutex == hw.mutex && !hw.locked);
    if (hw.failure == MUTEX_LOCK) {
        return HDF_FAILURE;
    }
    hw.locked = true;
    return HDF_SUCCESS;
}

int32_t OsalMutexUnlock(struct OsalMutex *mutex)
{
    assert(mutex == hw.mutex && hw.locked);
    hw.locked = false;
    return HDF_SUCCESS;
}

int32_t OsalMutexDestroy(struct OsalMutex *mutex)
{
    assert(!hw.locked && mutex == hw.mutex && !hw.watchdog.created);
    hw.mutex = NULL;
    return HDF_SUCCESS;
}

int32_t Sc8960xWatchdogCreate(struct Sc8960x *chip, struct Sc8960xWatchdog **out)
{
    assert(chip && out && !hw.watchdog.created);
    if (hw.failure == WATCHDOG_CREATE) {
        return HDF_ERR_MALLOC_FAIL;
    }
    hw.watchdog.created = true;
    *out = &hw.watchdog;
    return HDF_SUCCESS;
}

void Sc8960xWatchdogStart(struct Sc8960xWatchdog *watchdog)
{
    assert(watchdog == &hw.watchdog && watchdog->created);
    watchdog->running = true;
}

void Sc8960xWatchdogStop(struct Sc8960xWatchdog *watchdog)
{
    assert(watchdog == &hw.watchdog && watchdog->created);
    assert(!hw.locked);
    watchdog->running = false;
}

void Sc8960xWatchdogDestroy(struct Sc8960xWatchdog *watchdog)
{
    if (watchdog) {
        Sc8960xWatchdogStop(watchdog);
        watchdog->created = false;
    }
}

DevHandle I2cOpen(int16_t bus)
{
    assert(!hw.bus && bus == 6);
    hw.bus = hw.failure != BUS_OPEN;
    return hw.bus ? &hw : NULL;
}

void I2cClose(DevHandle handle)
{
    assert(handle == &hw && hw.bus && !hw.power.open);
    hw.bus = false;
}

int32_t I2cTransfer(DevHandle handle, struct I2cMsg *messages, int16_t count)
{
    assert(handle == &hw && hw.bus && messages && (count == 1 || count == 2));
    assert(messages[0].addr == board.i2cAddress && !messages[0].flags);
    uint8_t reg = messages[0].buf[0];
    assert(reg < sizeof(hw.reg));
    if (++hw.transfers == hw.failAt) {
        return count - 1; /* Short transfer, not a negative errno. */
    }
    if (count == 2) {
        assert(messages[0].len == 1 && messages[1].len == 1);
        assert(messages[1].addr == board.i2cAddress && messages[1].flags == I2C_FLAG_READ);
        messages[1].buf[0] = hw.reg[reg];
        if (reg == FAULT) {
            ++hw.faultReads;
            hw.reg[reg] = 0;
        }
    } else {
        assert(messages[0].len == 2);
        hw.reg[reg] = messages[0].buf[1];
        ++hw.writes;
    }
    return count;
}

int32_t Sc8960xPmicOpen(struct Sc8960xPmic **out)
{
    assert(!hw.power.open && out && hw.bus);
    if (hw.failure == PMIC_OPEN) {
        return HDF_ERR_IO;
    }
    hw.power.open = true;
    *out = &hw.power;
    return HDF_SUCCESS;
}

void Sc8960xPmicClose(struct Sc8960xPmic *power)
{
    if (power) {
        assert(power == &hw.power && power->open);
        power->open = false;
    }
}

int32_t Sc8960xPmicRead(struct Sc8960xPmic *power, uint32_t *disabled, uint32_t *detection)
{
    assert(power == &hw.power && power->open);
    if (hw.failure == PMIC_READ) {
        return HDF_ERR_IO;
    }
    *disabled = power->disabled;
    *detection = 7;
    return HDF_SUCCESS;
}

int32_t Sc8960xPmicSetCharging(struct Sc8960xPmic *power, bool enable)
{
    assert(power == &hw.power && power->open);
    if (hw.failure == PMIC_WRITE) {
        return HDF_ERR_IO;
    }
    power->disabled = !enable;
    ++hw.writes;
    return HDF_SUCCESS;
}

static void CheckReleased(void)
{
    assert(!hw.mutex && !hw.locked && !hw.watchdog.created && !hw.watchdog.running && !hw.bus && !hw.power.open);
}

static struct Sc8960x *OpenChip(void)
{
    struct Sc8960x *chip = NULL;
    assert(Sc8960xOpen(&board, &chip) == HDF_SUCCESS && chip);
    assert(!hw.watchdog.running);
    return chip;
}

static struct Sc8960x *StartChip(void)
{
    struct Sc8960x *chip = OpenChip();
    assert(Sc8960xInitialize(chip, 500000) == HDF_SUCCESS && hw.watchdog.running);
    assert(hw.power.disabled && !(hw.reg[POWER] & 0x10));
    return chip;
}

static void CloseChip(struct Sc8960x *chip)
{
    Sc8960xClose(chip);
    CheckReleased();
}

static void TestConfigRanges(void)
{
    const struct Sc8960xLimits min = {0, 100000, 3856000, 3900000, 60000, 0};
    const struct Sc8960xLimits max = {3000000, 3200000, 4440000, 5400000, 480000, 3};
    struct Sc8960xConfig cfg = board;
    cfg.limits = min;
    assert(Sc8960xValidateConfig(&cfg) == HDF_SUCCESS);
    cfg.limits = max;
    assert(Sc8960xValidateConfig(&cfg) == HDF_SUCCESS);
    assert(Sc8960xValidateConfig(NULL) == HDF_ERR_INVALID_PARAM);
    cfg.i2cBus = 0x7fff;
    cfg.i2cAddress = 0x77;
    assert(Sc8960xValidateConfig(&cfg) == HDF_SUCCESS);
    cfg.i2cAddress = 8;
    assert(Sc8960xValidateConfig(&cfg) == HDF_SUCCESS);
    cfg.i2cBus = 0x8000;
    assert(Sc8960xValidateConfig(&cfg) == HDF_ERR_INVALID_PARAM);
}

static void TestConfigRejections(void)
{
    struct Sc8960xConfig cfg;
    struct Sc8960x *chip = NULL;
#define INVALID_FIELD(field, value) do { \
    cfg = board; \
    cfg.field = (value); \
    assert(Sc8960xOpen(&cfg, &chip) == HDF_ERR_INVALID_PARAM && !chip); \
} while (0)
    INVALID_FIELD(i2cAddress, 7);
    INVALID_FIELD(i2cAddress, 0x78);
    INVALID_FIELD(initializeHardware, 2);
    INVALID_FIELD(disableNtc, 2);
    INVALID_FIELD(idMask, 0x80);
    INVALID_FIELD(idValue, 0x80);
    INVALID_FIELD(limits.inputCurrentUa, 99999);
    INVALID_FIELD(limits.inputCurrentUa, 3200001);
    INVALID_FIELD(limits.chargeCurrentUa, 3000001);
    INVALID_FIELD(limits.chargeVoltageUv, 3855999);
    INVALID_FIELD(limits.chargeVoltageUv, 4440001);
    INVALID_FIELD(limits.inputVoltageUv, 3899999);
    INVALID_FIELD(limits.inputVoltageUv, 5400001);
    INVALID_FIELD(limits.terminationCurrentUa, 59999);
    INVALID_FIELD(limits.terminationCurrentUa, 480001);
    INVALID_FIELD(limits.ovpCode, 4);
#undef INVALID_FIELD
    cfg = board;
    cfg.idMask = cfg.idValue = 0;
    assert(Sc8960xValidateConfig(&cfg) == HDF_ERR_INVALID_PARAM);
    cfg.initializeHardware = 0;
    assert(Sc8960xValidateConfig(&cfg) == HDF_SUCCESS);
    assert(!hw.transfers && !hw.writes);
    CheckReleased();
}

static void TestOpenArguments(void)
{
    struct Sc8960x *chip = NULL;
    assert(Sc8960xOpen(NULL, &chip) == HDF_ERR_INVALID_PARAM && !chip);
    assert(Sc8960xOpen(&board, NULL) == HDF_ERR_INVALID_PARAM);
    FailNextCalloc();
    assert(Sc8960xOpen(&board, &chip) == HDF_ERR_MALLOC_FAIL && !chip);
    assert(!hw.transfers && !hw.writes);
    Sc8960xClose(NULL);
    CheckReleased();
}

static void TestProbeRollback(void)
{
    const struct { enum Failure failure; int32_t ret; } stages[] = {
        {MUTEX_INIT, HDF_FAILURE}, {WATCHDOG_CREATE, HDF_ERR_MALLOC_FAIL},
        {BUS_OPEN, HDF_ERR_IO}, {PMIC_OPEN, HDF_ERR_IO},
    };
    for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i) {
        struct Sc8960x *chip = NULL;
        hw.failure = stages[i].failure;
        assert(Sc8960xOpen(&board, &chip) == stages[i].ret && !chip);
        assert(!hw.writes);
        CheckReleased();
    }
    hw.failure = NONE;
    CloseChip(OpenChip());
}

static void TestSiliconMismatch(void)
{
    struct Sc8960x *chip = NULL;
    hw.failAt = 1;
    assert(Sc8960xOpen(&board, &chip) == HDF_ERR_IO && !chip);
    CheckReleased();
    hw.reg[ID] = 0x19;
    assert(Sc8960xOpen(&board, &chip) == HDF_ERR_NOT_SUPPORT && !chip);
    CheckReleased();
    hw.reg[ID] = 0x98; /* Masked reset bit. */
    CloseChip(OpenChip());
    assert(!hw.writes);
}

static void TestNullChip(void)
{
    struct Sc8960xState state;
    struct Sc8960xLimits limits;
    uint32_t value = 21;
    assert(Sc8960xInitialize(NULL, 100000) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xSuspend(NULL) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xResume(NULL) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xReadRegister(NULL, 0, &value) == HDF_ERR_INVALID_OBJECT && value == 21);
    assert(Sc8960xGetLimits(NULL, &limits) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xReadState(NULL, &state) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xSetLimits(NULL, &board.limits) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xSetCharging(NULL, true) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xSetPowerPath(NULL, false) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xFeedWatchdog(NULL) == HDF_ERR_INVALID_OBJECT);
    assert(!hw.transfers && !hw.writes);
}

static void TestInvalidOutputs(void)
{
    struct Sc8960x *chip = OpenChip();
    unsigned int transfers = hw.transfers;
    uint32_t value = 73;
    assert(Sc8960xReadRegister(chip, SC8960X_REGISTER_COUNT, &value) == HDF_ERR_INVALID_PARAM && value == 73);
    assert(Sc8960xReadRegister(chip, UINT32_MAX, &value) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xReadRegister(chip, 0, NULL) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xReadState(chip, NULL) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xReadChargeState(chip, NULL) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xGetLimits(chip, NULL) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xSetLimits(chip, NULL) == HDF_ERR_INVALID_PARAM);
    assert(Sc8960xInitialize(chip, 99999) == HDF_ERR_INVALID_PARAM);
    assert(hw.transfers == transfers && !hw.writes);
    CloseChip(chip);
}

static void TestReadOnly(void)
{
    struct Sc8960xConfig cfg = board;
    struct Sc8960x *chip;
    cfg.initializeHardware = 0;
    assert(Sc8960xOpen(&cfg, &chip) == HDF_SUCCESS);
    assert(Sc8960xInitialize(chip, 500000) == HDF_SUCCESS);
    assert(Sc8960xSuspend(chip) == HDF_SUCCESS && Sc8960xResume(chip) == HDF_SUCCESS);
    assert(Sc8960xSetLimits(chip, &board.limits) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetCharging(chip, false) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetCharging(chip, true) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetPowerPath(chip, true) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetChargeCurrent(chip, 60000) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetInputCurrentLimit(chip, 100000) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetTerminationVoltage(chip, 3856000) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xSetOvp(chip, 6000000) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xFeedWatchdog(chip) == HDF_ERR_NOT_SUPPORT);
    CloseChip(chip);
    assert(!hw.writes);
}

static void TestFaultReadOwnership(void)
{
    struct Sc8960x *chip = OpenChip();
    struct Sc8960xChargeState sample;
    struct Sc8960xState state;
    hw.reg[STATUS] = 0x14;
    hw.reg[DPM] = 0x80;
    hw.reg[POWER] = 0x10;
    hw.reg[FAULT] = 0x81;
    assert(Sc8960xReadChargeState(chip, &sample) == HDF_SUCCESS && sample.chargeEnabled);
    assert(hw.reg[FAULT] == 0x81 && !hw.faultReads);
    assert(Sc8960xReadState(chip, &state) == HDF_SUCCESS);
    assert(state.status == 0x14 && state.dpm == 0x80 && state.id == 0x18 && state.pmicDetection == 7);
    assert(state.faultLatched == 0x81 && !state.faultCurrent && hw.faultReads == 2);
    assert(state.chargeEnabled && state.powerPathEnabled);
    hw.power.disabled = true;
    hw.reg[INPUT] = 0x80;
    assert(Sc8960xReadState(chip, &state) == HDF_SUCCESS);
    assert(!state.faultLatched && !state.chargeEnabled && !state.powerPathEnabled && !hw.writes);
    CloseChip(chip);
}

static void TestDiagnosticReadErrors(void)
{
    struct Sc8960x *chip = OpenChip();
    struct Sc8960xState state = {.id = 33, .faultCurrent = 7};
    const struct Sc8960xState saved = state;
    for (int i = 1; i <= 7; ++i) {
        hw.failAt = hw.transfers + i;
        assert(Sc8960xReadState(chip, &state) == HDF_ERR_IO);
        assert(!memcmp(&state, &saved, sizeof(saved)) && !hw.locked);
    }
    hw.failure = PMIC_READ;
    assert(Sc8960xReadState(chip, &state) == HDF_ERR_IO && !memcmp(&state, &saved, sizeof(saved)));
    hw.failure = MUTEX_LOCK;
    assert(Sc8960xReadState(chip, &state) == HDF_FAILURE && !hw.locked);
    hw.failure = NONE;
    assert(Sc8960xReadState(chip, &state) == HDF_SUCCESS && state.id == 0x18);
    CloseChip(chip);
}

static void TestLimitReadErrors(void)
{
    struct Sc8960x *chip = StartChip();
    struct Sc8960xLimits limits = board.limits;
    for (int i = 1; i <= 7; ++i) {
        hw.failAt = hw.transfers + i;
        assert(Sc8960xGetLimits(chip, &limits) == HDF_ERR_IO && !hw.locked);
        assert(!memcmp(&limits, &board.limits, sizeof(limits)));
    }
    assert(Sc8960xGetLimits(chip, &limits) == HDF_SUCCESS && limits.inputCurrentUa == 500000);
    CloseChip(chip);
}

static void TestBoardCeilings(void)
{
    struct Sc8960x *chip = StartChip();
    unsigned int before = hw.writes;
    struct Sc8960xLimits limits = board.limits;
    uint32_t *values[] = {&limits.chargeCurrentUa, &limits.inputCurrentUa, &limits.chargeVoltageUv,
        &limits.inputVoltageUv, &limits.terminationCurrentUa, &limits.ovpCode};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        ++*values[i];
        assert(Sc8960xSetLimits(chip, &limits) == HDF_ERR_INVALID_PARAM);
        assert(hw.writes == before);
        --*values[i];
    }
    assert(Sc8960xSetLimits(chip, &limits) == HDF_SUCCESS);
    assert(Sc8960xGetLimits(chip, &limits) == HDF_SUCCESS);
    assert(limits.chargeCurrentUa == 1980000 && limits.inputCurrentUa == 2000000);
    assert(limits.chargeVoltageUv == 4432000 && limits.inputVoltageUv == 4400000);
    assert(limits.terminationCurrentUa == 120000 && limits.ovpCode == 1);
    CloseChip(chip);
}

struct Encoding {
    uint32_t request;
    uint8_t bits;
};

typedef int32_t (*Setter)(struct Sc8960x *, uint32_t);

static void CheckEncoding(Setter write, uint8_t reg, uint8_t mask, const struct Encoding *cases, size_t count)
{
    struct Sc8960x *chip = StartChip();
    for (size_t i = 0; i < count; ++i) {
        /* Check all neighbouring bits with both a 0 and a 1 baseline. */
        for (int ones = 0; ones <= 1; ++ones) {
            uint8_t initial = ones ? 0xff : 0;
            hw.reg[reg] = initial;
            unsigned int before = hw.writes;
            assert(write(chip, cases[i].request) == HDF_SUCCESS);
            assert(hw.reg[reg] == ((initial & ~mask) | cases[i].bits));
            assert(hw.writes == before + 1);
        }
    }
    CloseChip(chip);
}

static void TestChargeCurrent(void)
{
    const struct Encoding cases[] = {
        {0, 0}, {59999, 0}, {60000, 1}, {119999, 1}, {120000, 2}, {1980000, 33},
        {2999999, 49}, {3000000, 50}, {3000001, 50}, {UINT32_MAX, 50},
    };
    CheckEncoding(Sc8960xSetChargeCurrent, CURRENT, 0x3f, cases, sizeof(cases) / sizeof(cases[0]));
}

static void TestInputCurrent(void)
{
    const struct Encoding cases[] = {
        {0, 0}, {99999, 0}, {100000, 0}, {199999, 0}, {200000, 1}, {500000, 4},
        {1500000, 14}, {3199999, 30}, {3200000, 31}, {3200001, 31}, {UINT32_MAX, 31},
    };
    CheckEncoding(Sc8960xSetInputCurrentLimit, INPUT, 0x1f, cases, sizeof(cases) / sizeof(cases[0]));
}

static void TestTerminationVoltage(void)
{
    const struct Encoding cases[] = {
        {0, 0}, {3855999, 0}, {3856000, 0}, {3887999, 0}, {3888000, 8},
        {4200000, 0x50}, {4432000, 0x90}, {4439999, 0x90},
    };
    CheckEncoding(Sc8960xSetTerminationVoltage, VOLTAGE, 0xf8, cases, sizeof(cases) / sizeof(cases[0]));
}

static void TestOvpBands(void)
{
    const struct Encoding cases[] = {
        {0, 0}, {5499999, 0}, {5500001, 0x40}, {6000000, 0x40}, {6499999, 0x40},
        {6500001, 0x80}, {9000000, 0x80}, {10499999, 0x80}, {10500000, 0xc0}, {UINT32_MAX, 0xc0},
    };
    CheckEncoding(Sc8960xSetOvp, INPUT_VOLTAGE, 0xc0, cases, sizeof(cases) / sizeof(cases[0]));
}

static void TestLegacySelectorEdges(void)
{
    /* Characterize the existing Linux compatibility setters separately
     * from managed ceilings. These boundary codes need silicon review. */
    struct Sc8960x *chip = StartChip();
    struct Sc8960xLimits actual;
    assert(Sc8960xSetOvp(chip, 5500000) == HDF_SUCCESS);
    assert(Sc8960xGetLimits(chip, &actual) == HDF_SUCCESS && actual.ovpCode == 3);
    assert(Sc8960xSetOvp(chip, 6500000) == HDF_SUCCESS);
    assert(Sc8960xGetLimits(chip, &actual) == HDF_SUCCESS && actual.ovpCode == 3);
    assert(Sc8960xSetTerminationVoltage(chip, 4440000) == HDF_SUCCESS);
    assert(Sc8960xGetLimits(chip, &actual) == HDF_SUCCESS && actual.chargeVoltageUv == 4304000);
    puts("Legacy compatibility only: 5500/6500 mV select OVP 3, 4440 mV VREG reads back 4304 mV");
    CloseChip(chip);
}

static void TestSetterFailures(void)
{
    const Setter api[] = {Sc8960xSetChargeCurrent, Sc8960xSetInputCurrentLimit,
        Sc8960xSetTerminationVoltage, Sc8960xSetOvp};
    struct Sc8960x *chip = StartChip();
    unsigned int before = hw.writes;
    for (size_t i = 0; i < sizeof(api) / sizeof(api[0]); ++i) {
        assert(api[i](NULL, 0) == HDF_ERR_INVALID_OBJECT);
        for (int step = 1; step <= 2; ++step) {
            hw.failAt = hw.transfers + step;
            assert(api[i](chip, 0) == HDF_ERR_IO);
            assert(hw.writes == before && !hw.locked);
        }
    }
    CloseChip(chip);
}

static void TestPowerPath(void)
{
    struct Sc8960x *chip = StartChip();
    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    uint8_t input = hw.reg[INPUT];
    assert(Sc8960xSetPowerPath(chip, false) == HDF_SUCCESS);
    assert(hw.power.disabled && !(hw.reg[POWER] & 0x10) && (hw.reg[INPUT] == (input | 0x80)));
    assert(!(hw.reg[TIMER] & 0x30));
    assert(Sc8960xSetPowerPath(chip, true) == HDF_SUCCESS);
    assert(hw.reg[INPUT] == input && hw.power.disabled && !(hw.reg[POWER] & 0x10));
    CloseChip(chip);
}

static void TestPowerPathFailure(void)
{
    struct Sc8960x *chip = StartChip();
    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    hw.failAt = hw.transfers + 2;
    assert(Sc8960xSetPowerPath(chip, true) == HDF_ERR_IO);
    assert(!(hw.reg[POWER] & 0x10) && hw.power.disabled);
    assert(Sc8960xSetCharging(chip, true) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xInitialize(chip, 100000) == HDF_SUCCESS);
    CloseChip(chip);
}

static void TestPmicFailure(void)
{
    struct Sc8960x *chip = StartChip();
    hw.failure = PMIC_WRITE;
    assert(Sc8960xSetCharging(chip, true) == HDF_ERR_IO);
    assert(!(hw.reg[POWER] & 0x10) && !hw.locked);
    hw.failure = NONE;
    assert(Sc8960xSetCharging(chip, true) == HDF_ERR_NOT_SUPPORT);
    assert(Sc8960xInitialize(chip, 500000) == HDF_SUCCESS);
    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    CloseChip(chip);
    assert(hw.power.disabled && !(hw.reg[POWER] & 0x10));
}

static void TestSuspendedWrites(void)
{
    struct Sc8960x *chip = StartChip();
    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    assert(Sc8960xSuspend(chip) == HDF_SUCCESS && !hw.watchdog.running);
    unsigned int before = hw.writes;
    assert(Sc8960xSetOvp(chip, 6000000) == HDF_ERR_DEVICE_BUSY);
    assert(Sc8960xSetPowerPath(chip, false) == HDF_ERR_DEVICE_BUSY);
    assert(Sc8960xSetChargeCurrent(chip, 120000) == HDF_ERR_DEVICE_BUSY);
    assert(Sc8960xSetCharging(chip, false) == HDF_ERR_DEVICE_BUSY);
    assert(Sc8960xFeedWatchdog(chip) == HDF_ERR_DEVICE_BUSY);
    assert(hw.writes == before && !hw.locked);
    assert(Sc8960xResume(chip) == HDF_SUCCESS && hw.watchdog.running);
    assert(Sc8960xFeedWatchdog(chip) == HDF_SUCCESS && (hw.reg[POWER] & 0x40));
    CloseChip(chip);
}

static void TestWatchdogFailure(void)
{
    struct Sc8960x *chip = StartChip();
    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    hw.failAt = hw.transfers + 2;
    assert(Sc8960xFeedWatchdog(chip) == HDF_ERR_IO);
    assert(hw.power.disabled && !(hw.reg[POWER] & 0x10));
    assert(Sc8960xSetCharging(chip, true) == HDF_ERR_NOT_SUPPORT);
    CloseChip(chip);
}

const struct NativeTest scApiTests[] = {
    {"scapi.ConfigRanges", TestConfigRanges},
    {"scapi.ConfigRejections", TestConfigRejections},
    {"scapi.OpenArguments", TestOpenArguments},
    {"scapi.ProbeRollback", TestProbeRollback},
    {"scapi.SiliconMismatch", TestSiliconMismatch},
    {"scapi.NullChip", TestNullChip},
    {"scapi.InvalidOutputs", TestInvalidOutputs},
    {"scapi.ReadOnly", TestReadOnly},
    {"scapi.FaultReadOwnership", TestFaultReadOwnership},
    {"scapi.DiagnosticReadErrors", TestDiagnosticReadErrors},
    {"scapi.LimitReadErrors", TestLimitReadErrors},
    {"scapi.BoardCeilings", TestBoardCeilings},
    {"scapi.ChargeCurrent", TestChargeCurrent},
    {"scapi.InputCurrent", TestInputCurrent},
    {"scapi.TerminationVoltage", TestTerminationVoltage},
    {"scapi.OvpBands", TestOvpBands},
    {"scapi.LegacySelectorEdges", TestLegacySelectorEdges},
    {"scapi.SetterFailures", TestSetterFailures},
    {"scapi.PowerPath", TestPowerPath},
    {"scapi.PowerPathFailure", TestPowerPathFailure},
    {"scapi.PmicFailure", TestPmicFailure},
    {"scapi.SuspendedWrites", TestSuspendedWrites},
    {"scapi.WatchdogFailure", TestWatchdogFailure},
    {NULL, NULL},
};
