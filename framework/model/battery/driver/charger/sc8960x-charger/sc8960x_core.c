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

/* Register operations ported from sc8960x-charger.c (Southchip, 2022).
 * Bus access uses HDF I2C. PMIC and watchdog scheduling use platform adapters. */
#include "sc8960x_charger.h"
#include "hdf_log.h"
#include "i2c_if.h"
#include "osal_mem.h"
#include "osal_mutex.h"
#include "sc8960x_watchdog.h"

#define HDF_LOG_TAG sc8960x_core
#define SC_INPUT 0x00
#define SC_POWER 0x01
#define SC_CURRENT 0x02
#define SC_PRETERM 0x03
#define SC_VOLTAGE 0x04
#define SC_TIMER 0x05
#define SC_INPUT_VOLTAGE 0x06
#define SC_MISC 0x07
#define SC_STATUS 0x08
#define SC_FAULT 0x09
#define SC_DPM 0x0a
#define SC_ID 0x0b
#define SC_EXT 0x0e
#define SC_HIZ 0x80
#define SC_WD_RST 0x40
#define SC_OTG 0x20
#define SC_CHG 0x10
/* SC8960x watchdog timer field. */
#define SC_WATCHDOG_MASK 0x30
#define SC_WATCHDOG_ON 0x10
#define SC_WATCHDOG_OFF 0x00

struct Sc8960x {
    struct Sc8960xConfig config;
    DevHandle i2c;
    struct Sc8960xPmic *pmic;
    struct OsalMutex lock;
    bool touched;
    bool initialized;
    bool watchdogSuspended;
    bool savedWatchdogValid;
    uint8_t savedWatchdogBits;
    struct Sc8960xWatchdog *watchdog;
};

static bool ScRange(uint32_t value, uint32_t min, uint32_t max)
{
    return value >= min && value <= max;
}

static bool ScLimitsValid(const struct Sc8960xLimits *limits)
{
    return limits != NULL && limits->chargeCurrentUa <= 3000000 &&
        ScRange(limits->inputCurrentUa, 100000, 3200000) &&
        ScRange(limits->chargeVoltageUv, 3856000, 4440000) &&
        ScRange(limits->inputVoltageUv, 3900000, 5400000) &&
        ScRange(limits->terminationCurrentUa, 60000, 480000) && limits->ovpCode <= 3;
}

int32_t Sc8960xValidateConfig(const struct Sc8960xConfig *config)
{
    if (config == NULL || config->i2cBus > 0x7fff || config->i2cAddress < 0x08 ||
        config->i2cAddress > 0x77 || config->initializeHardware > 1 || config->disableNtc > 1 ||
        config->idMask > 0x7f || (config->idValue & ~config->idMask) != 0 ||
        (config->initializeHardware != 0 && config->idMask == 0) ||
        !ScLimitsValid(&config->limits)) {
        return HDF_ERR_INVALID_PARAM;
    }
    return HDF_SUCCESS;
}

/* Called under chip->lock, or before publication/after callers have stopped. */
static int32_t ScRead(struct Sc8960x *chip, uint8_t reg, uint32_t *value)
{
    uint8_t byte;
    struct I2cMsg messages[] = {
        {.addr = chip->config.i2cAddress, .flags = 0, .len = 1, .buf = &reg},
        {.addr = chip->config.i2cAddress, .flags = I2C_FLAG_READ, .len = 1, .buf = &byte},
    };
    if (I2cTransfer(chip->i2c, messages, 2) != 2) {
        return HDF_ERR_IO;
    }
    *value = byte;
    return HDF_SUCCESS;
}

static int32_t ScUpdate(struct Sc8960x *chip, uint8_t reg, uint8_t mask, uint8_t bits)
{
    uint32_t old;
    uint8_t bytes[2] = {reg, 0};
    struct I2cMsg message = {.addr = chip->config.i2cAddress, .flags = 0, .len = 2, .buf = bytes};
    if (ScRead(chip, reg, &old) != HDF_SUCCESS) {
        return HDF_ERR_IO;
    }
    /* Avoid replaying self-clearing commands when changing unrelated fields. */
    if (reg == SC_POWER) {
        old &= ~SC_WD_RST;
    } else if (reg == SC_MISC) {
        old &= ~0x80U; /* IINDET_EN */
    }
    bytes[1] = (old & ~mask) | (bits & mask);
    return I2cTransfer(chip->i2c, &message, 1) == 1 ? HDF_SUCCESS : HDF_ERR_IO;
}

static int32_t ScStop(struct Sc8960x *chip)
{
    int32_t pmicRet = Sc8960xPmicSetCharging(chip->pmic, false);
    int32_t chipRet = ScUpdate(chip, SC_POWER, SC_CHG, 0);
    int32_t timerRet = ScUpdate(chip, SC_TIMER, SC_WATCHDOG_MASK, SC_WATCHDOG_OFF);
    if (pmicRet != HDF_SUCCESS) {
        return pmicRet;
    }
    return chipRet != HDF_SUCCESS ? chipRet : timerRet;
}

static void ScWriteFailed(struct Sc8960x *chip)
{
    chip->initialized = false;
    if (ScStop(chip) != HDF_SUCCESS) {
        HDF_LOGE("SC8960x failed to stop charging after I/O error");
    }
}

static int32_t ScLock(struct Sc8960x *chip, bool writing)
{
    int32_t ret;
    if (chip == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    ret = OsalMutexLock(&chip->lock);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (writing && !chip->initialized) {
        (void)OsalMutexUnlock(&chip->lock);
        return HDF_ERR_NOT_SUPPORT;
    }
    if (writing && chip->watchdogSuspended) {
        (void)OsalMutexUnlock(&chip->lock);
        return HDF_ERR_DEVICE_BUSY;
    }
    return HDF_SUCCESS;
}

int32_t Sc8960xOpen(const struct Sc8960xConfig *config, struct Sc8960x **out)
{
    struct Sc8960x *chip;
    uint32_t id;
    int32_t ret;
    if (out == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    *out = NULL;
    ret = Sc8960xValidateConfig(config);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    chip = OsalMemCalloc(sizeof(*chip));
    if (chip == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    ret = OsalMutexInit(&chip->lock);
    if (ret != HDF_SUCCESS) {
        OsalMemFree(chip);
        return ret;
    }
    chip->config = *config;
    ret = Sc8960xWatchdogCreate(chip, &chip->watchdog);
    if (ret != HDF_SUCCESS) {
        Sc8960xClose(chip);
        return ret;
    }
    chip->i2c = I2cOpen((int16_t)config->i2cBus);
    HDF_LOGE("SC8960x open: bus=%{public}u addr=0x%{public}x handle=%{public}p", config->i2cBus,
        config->i2cAddress, chip->i2c);
    if (chip->i2c == NULL) {
        HDF_LOGE("SC8960x I2cOpen(bus=%{public}u) failed", config->i2cBus);
        Sc8960xClose(chip);
        return HDF_ERR_IO;
    }
    id = 0;
    ret = ScRead(chip, SC_ID, &id);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("SC8960x read SC_ID failed: ret=%{public}d", ret);
    } else {
        HDF_LOGE("SC8960x SC_ID=0x%{public}x", id);
    }
    if (ret == HDF_SUCCESS && (id & config->idMask) != config->idValue) {
        HDF_LOGE("SC8960x silicon id mismatch: id=0x%{public}x mask=0x%{public}x expect=0x%{public}x", id,
            config->idMask, config->idValue);
        ret = HDF_ERR_NOT_SUPPORT;
    }
    if (ret == HDF_SUCCESS) {
        HDF_LOGE("SC8960x REG0B=0x%{public}x (verify silicon PN before write mode)", id);
        ret = Sc8960xPmicOpen(&chip->pmic);
    }
    if (ret != HDF_SUCCESS) {
        Sc8960xClose(chip);
        return ret;
    }
    *out = chip;
    return HDF_SUCCESS;
}

static int32_t ScWriteLimits(struct Sc8960x *chip, const struct Sc8960xLimits *limits)
{
    if (ScUpdate(chip, SC_INPUT, 0x1f, (limits->inputCurrentUa - 100000) / 100000) != HDF_SUCCESS ||
        ScUpdate(chip, SC_CURRENT, 0x3f, limits->chargeCurrentUa / 60000) != HDF_SUCCESS ||
        ScUpdate(chip, SC_VOLTAGE, 0xf8, ((limits->chargeVoltageUv - 3856000) / 32000) << 3) != HDF_SUCCESS ||
        ScUpdate(chip, SC_PRETERM, 0x0f, (limits->terminationCurrentUa - 60000) / 60000) != HDF_SUCCESS ||
        ScUpdate(chip, SC_INPUT_VOLTAGE, 0xcf,
            (limits->ovpCode << 6) | ((limits->inputVoltageUv - 3900000) / 100000)) != HDF_SUCCESS) {
        return HDF_ERR_IO;
    }
    return HDF_SUCCESS;
}

int32_t Sc8960xInitialize(struct Sc8960x *chip, uint32_t inputCurrentUa)
{
    struct Sc8960xLimits limits;
    int32_t ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (chip->config.initializeHardware == 0) {
        (void)OsalMutexUnlock(&chip->lock);
        return HDF_SUCCESS;
    }
    limits = chip->config.limits;
    if (inputCurrentUa < limits.inputCurrentUa) {
        limits.inputCurrentUa = inputCurrentUa;
    }
    if (!ScLimitsValid(&limits)) {
        (void)OsalMutexUnlock(&chip->lock);
        return HDF_ERR_INVALID_PARAM;
    }
    chip->touched = true;
    chip->initialized = false;
    /* No chip reset or OTG/DPDM sequence. The watchdog timer is left off until
     * charging is actually started. Preserve HIZ, SYS_MIN,
     * safety timer, JEITA, precharge and boost limits. */
    if (ScStop(chip) != HDF_SUCCESS ||
        ScUpdate(chip, SC_POWER, SC_OTG | 0x80, 0x80) != HDF_SUCCESS || /* disable OTG/PFM */
        ScWriteLimits(chip, &limits) != HDF_SUCCESS ||
        ScUpdate(chip, SC_MISC, 0x04, 0) != HDF_SUCCESS || /* BATFET_RST_EN */
        ScUpdate(chip, SC_EXT, 0x21, chip->config.disableNtc ? 0x01 : 0) != HDF_SUCCESS) {
        ScWriteFailed(chip);
        ret = HDF_ERR_IO;
    } else {
        chip->initialized = true;
        /* Write mode: start refreshing the host watchdog. */
        Sc8960xWatchdogStart(chip->watchdog);
        ret = HDF_SUCCESS;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

static int32_t ScSetWatchdogBits(struct Sc8960x *chip, uint8_t bits)
{
    uint32_t result;
    if (ScUpdate(chip, SC_TIMER, SC_WATCHDOG_MASK, bits) != HDF_SUCCESS ||
        ScRead(chip, SC_TIMER, &result) != HDF_SUCCESS || (result & SC_WATCHDOG_MASK) != bits) {
        return HDF_ERR_IO;
    }
    return HDF_SUCCESS;
}

int32_t Sc8960xSuspend(struct Sc8960x *chip)
{
    uint32_t timer;
    int32_t ret;
    if (chip == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    if (!chip->config.initializeHardware) {
        return HDF_SUCCESS;
    }
    /* The in-flight feed can hold the chip lock. Drain it before locking. */
    Sc8960xWatchdogStop(chip->watchdog);
    ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (chip->initialized && !chip->watchdogSuspended) {
        chip->watchdogSuspended = true;
        ret = ScRead(chip, SC_TIMER, &timer);
        chip->savedWatchdogValid = ret == HDF_SUCCESS;
        if (chip->savedWatchdogValid) {
            chip->savedWatchdogBits = timer & SC_WATCHDOG_MASK;
        }
    }
    if (chip->watchdogSuspended && chip->savedWatchdogValid && chip->savedWatchdogBits != SC_WATCHDOG_OFF) {
        ret = ScSetWatchdogBits(chip, SC_WATCHDOG_OFF);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xResume(struct Sc8960x *chip)
{
    int32_t ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (chip->watchdogSuspended && chip->savedWatchdogValid) {
        ret = ScSetWatchdogBits(chip, chip->savedWatchdogBits);
    }
    if (ret == HDF_SUCCESS && chip->initialized) {
        chip->watchdogSuspended = false;
        Sc8960xWatchdogStart(chip->watchdog);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

void Sc8960xClose(struct Sc8960x *chip)
{
    if (chip == NULL) {
        return;
    }
    /* Stop the watchdog refresher before the chip mutex goes away. */
    Sc8960xWatchdogDestroy(chip->watchdog);
    if (chip->touched) {
        if (ScStop(chip) != HDF_SUCCESS) {
            HDF_LOGE("SC8960x shutdown write failed");
        }
    }
    Sc8960xPmicClose(chip->pmic);
    if (chip->i2c != NULL) {
        I2cClose(chip->i2c);
    }
    (void)OsalMutexDestroy(&chip->lock);
    OsalMemFree(chip);
}

int32_t Sc8960xReadRegister(struct Sc8960x *chip, uint32_t reg, uint32_t *value)
{
    int32_t ret;
    if (value == NULL || reg >= SC8960X_REGISTER_COUNT) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = ScLock(chip, false);
    if (ret == HDF_SUCCESS) {
        ret = ScRead(chip, reg, value);
        (void)OsalMutexUnlock(&chip->lock);
    }
    return ret;
}

int32_t Sc8960xReadState(struct Sc8960x *chip, struct Sc8960xState *state)
{
    struct Sc8960xState result = {0};
    uint32_t input;
    uint32_t power;
    int32_t ret;
    if (state == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (ScRead(chip, SC_INPUT, &input) != HDF_SUCCESS || ScRead(chip, SC_POWER, &power) != HDF_SUCCESS ||
        ScRead(chip, SC_STATUS, &result.status) != HDF_SUCCESS ||
        ScRead(chip, SC_FAULT, &result.faultLatched) != HDF_SUCCESS ||
        ScRead(chip, SC_FAULT, &result.faultCurrent) != HDF_SUCCESS ||
        ScRead(chip, SC_DPM, &result.dpm) != HDF_SUCCESS || ScRead(chip, SC_ID, &result.id) != HDF_SUCCESS ||
        Sc8960xPmicRead(chip->pmic, &result.pmicChargeDisabled, &result.pmicDetection) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    } else {
        result.chargeEnabled = (power & SC_CHG) != 0 && !result.pmicChargeDisabled;
        result.powerPathEnabled = (input & SC_HIZ) == 0;
        *state = result;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xReadChargeState(struct Sc8960x *chip, struct Sc8960xChargeState *state)
{
    struct Sc8960xChargeState result = {0};
    uint32_t input;
    uint32_t power;
    uint32_t status;
    uint32_t dpm;
    uint32_t pmicDisabled;
    uint32_t pmicDetection;
    int32_t ret;

    if (state == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    /* Periodic sampling must not consume the diagnostic fault latch. */
    if (ScRead(chip, SC_INPUT, &input) != HDF_SUCCESS || ScRead(chip, SC_POWER, &power) != HDF_SUCCESS ||
        ScRead(chip, SC_STATUS, &status) != HDF_SUCCESS || ScRead(chip, SC_DPM, &dpm) != HDF_SUCCESS ||
        Sc8960xPmicRead(chip->pmic, &pmicDisabled, &pmicDetection) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    } else {
        result.inputReg = input;
        result.powerReg = power;
        result.statusReg = status;
        result.dpmReg = dpm;
        result.chargeStatus = (status >> 3) & 0x03;
        result.inputPresent = (dpm & 0x80) != 0;
        result.powerGood = (status & 0x04) != 0;
        result.inputVoltageRegulating = (dpm & 0x40) != 0;
        result.inputCurrentRegulating = (dpm & 0x20) != 0;
        result.chargeEnabled = (power & SC_CHG) != 0 && !pmicDisabled;
        result.powerPathEnabled = (input & SC_HIZ) == 0;
        result.otgEnabled = (power & SC_OTG) != 0;
        *state = result;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xGetLimits(struct Sc8960x *chip, struct Sc8960xLimits *limits)
{
    uint32_t regs[7];
    uint32_t i;
    struct Sc8960xLimits result;
    int32_t ret;
    if (limits == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = ScLock(chip, false);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    for (i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        ret = ScRead(chip, i, &regs[i]);
        if (ret != HDF_SUCCESS) {
            goto out;
        }
    }
    result.chargeCurrentUa = (regs[SC_CURRENT] & 0x3f) * 60000;
    result.inputCurrentUa = (regs[SC_INPUT] & 0x1f) * 100000 + 100000;
    result.chargeVoltageUv = ((regs[SC_VOLTAGE] >> 3) & 0x1f) * 32000 + 3856000;
    result.inputVoltageUv = (regs[SC_INPUT_VOLTAGE] & 0x0f) * 100000 + 3900000;
    result.terminationCurrentUa = (regs[SC_PRETERM] & 0x0f) >= 7 ? 480000 : ((regs[SC_PRETERM] & 0x0f) + 1) * 60000;
    result.ovpCode = regs[SC_INPUT_VOLTAGE] >> 6;
    *limits = result;
out:
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xSetLimits(struct Sc8960x *chip, const struct Sc8960xLimits *limits)
{
    int32_t ret;
    if (chip == NULL || !ScLimitsValid(limits) || limits->chargeCurrentUa > chip->config.limits.chargeCurrentUa ||
        limits->inputCurrentUa > chip->config.limits.inputCurrentUa ||
        limits->chargeVoltageUv > chip->config.limits.chargeVoltageUv ||
        limits->inputVoltageUv > chip->config.limits.inputVoltageUv ||
        limits->terminationCurrentUa > chip->config.limits.terminationCurrentUa ||
        limits->ovpCode > chip->config.limits.ovpCode) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    /* Leave charging stopped; caller explicitly restarts after verifying readback. */
    ret = ScStop(chip);
    if (ret == HDF_SUCCESS) {
        ret = ScWriteLimits(chip, limits);
    }
    if (ret != HDF_SUCCESS) {
        ScWriteFailed(chip);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xSetCharging(struct Sc8960x *chip, bool enable)
{
    uint32_t power, disabled, detection;
    /* After a partial write, keep the emergency stop available, never enable
     * until the chip has been initialized again. Read-only chips stay read-only. */
    int32_t ret = ScLock(chip, enable);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (!enable && (!chip->touched || chip->watchdogSuspended)) {
        ret = chip->watchdogSuspended ? HDF_ERR_DEVICE_BUSY : HDF_ERR_NOT_SUPPORT;
        (void)OsalMutexUnlock(&chip->lock);
        return ret;
    }
    if (!enable) {
        ret = ScStop(chip);
    } else if (ScUpdate(chip, SC_INPUT, SC_HIZ, 0) != HDF_SUCCESS ||
        Sc8960xPmicSetCharging(chip->pmic, true) != HDF_SUCCESS ||
        ScUpdate(chip, SC_POWER, SC_CHG, SC_CHG) != HDF_SUCCESS ||
        ScUpdate(chip, SC_TIMER, SC_WATCHDOG_MASK, SC_WATCHDOG_ON) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    }
    if (ret == HDF_SUCCESS && (ScRead(chip, SC_POWER, &power) != HDF_SUCCESS ||
        Sc8960xPmicRead(chip->pmic, &disabled, &detection) != HDF_SUCCESS ||
        ((power & SC_CHG) != 0) != enable || (disabled == 0) != enable)) {
        ret = HDF_ERR_IO;
    }
    if (ret != HDF_SUCCESS) {
        ScWriteFailed(chip);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

/* The register encodings below are taken verbatim from the removed Linux
 * driver (drivers/power/supply/sc8960x-charger.c) so the values the vendor
 * charger manager writes keep their original meaning.
 *   SC_CURRENT  ICHG   60 mA per LSB, vendor driver clamps above 3000 mA
 *   SC_INPUT    IINLIM 100 mA per LSB plus a 100 mA offset, max 3200 mA
 *   SC_VOLTAGE  VREG   32 mV per LSB plus a 3856 mV offset
 */
int32_t Sc8960xSetChargeCurrent(struct Sc8960x *chip, uint32_t chargeCurrentUa)
{
    uint32_t reg;
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    reg = (chargeCurrentUa > 3000000U) ? 0x32U : (chargeCurrentUa / 60000U);
    if (ScUpdate(chip, SC_CURRENT, 0x3f, (uint8_t)reg) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xSetInputCurrentLimit(struct Sc8960x *chip, uint32_t inputCurrentUa)
{
    uint32_t limit;
    uint32_t reg;
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    limit = inputCurrentUa;
    if (limit > 3200000U) {
        limit = 3200000U;
    }
    reg = (limit < 100000U) ? 0U : ((limit - 100000U) / 100000U);
    if (ScUpdate(chip, SC_INPUT, 0x1f, (uint8_t)reg) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xSetTerminationVoltage(struct Sc8960x *chip, uint32_t terminationVoltageUv)
{
    uint32_t vol;
    uint32_t reg;
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    vol = terminationVoltageUv / 1000U;
    if (vol < 3856U) {
        reg = 0U;
    } else if (vol >= 4440U) {
        reg = 0x2eU;
    } else {
        reg = (vol - 3856U) / 32U;
    }
    if (ScUpdate(chip, SC_VOLTAGE, 0xf8, (uint8_t)((reg << 3) & 0xf8U)) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

/* Input over voltage protection selector, REG_6 bits 7:6.
 * The removed driver mapped the requested voltage like this:
 *   < 5500 mV -> 0x0, 5500..6500 mV -> 0x1, 6500..10500 mV -> 0x2, else 0x3
 * and wrote reg << 6. The charger manager uses it to raise the limit to 9 V
 * for fast charge and to drop it back to 6 V afterwards. */
int32_t Sc8960xSetOvp(struct Sc8960x *chip, uint32_t ovpUv)
{
    uint32_t reg;
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (ovpUv < 5500000U) {
        reg = 0x0U;
    } else if (ovpUv > 5500000U && ovpUv < 6500000U) {
        reg = 0x1U;
    } else if (ovpUv > 6500000U && ovpUv < 10500000U) {
        reg = 0x2U;
    } else {
        reg = 0x3U;
    }
    /* Only the OVP bits, so that VINDPM keeps its value. */
    if (ScUpdate(chip, SC_INPUT_VOLTAGE, 0xc0, (uint8_t)((reg << 6) & 0xc0U)) != HDF_SUCCESS) {
        ret = HDF_ERR_IO;
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xSetPowerPath(struct Sc8960x *chip, bool enable)
{
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (!enable) {
        ret = ScStop(chip);
    }
    if (ret == HDF_SUCCESS) {
        ret = ScUpdate(chip, SC_INPUT, SC_HIZ, enable ? 0 : SC_HIZ);
    }
    if (ret != HDF_SUCCESS) {
        ScWriteFailed(chip);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}

int32_t Sc8960xFeedWatchdog(struct Sc8960x *chip)
{
    int32_t ret = ScLock(chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    ret = ScUpdate(chip, SC_POWER, SC_WD_RST, SC_WD_RST);
    if (ret != HDF_SUCCESS) {
        ScWriteFailed(chip);
    }
    (void)OsalMutexUnlock(&chip->lock);
    return ret;
}
