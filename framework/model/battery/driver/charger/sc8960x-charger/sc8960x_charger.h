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

#ifndef HDF_SC8960X_CHARGER_H
#define HDF_SC8960X_CHARGER_H

#include "hdf_base.h"

#define SC8960X_HDF_VERSION 1U
#define SC8960X_HDF_SERVICE "hdf_sc8960x"
#define SC8960X_REGISTER_COUNT 15U

/* Every request starts with uint32 VERSION; read replies start with VERSION.
 * Write commands have no reply payload. See SC8960X_PORTING.md for fields. */
enum Sc8960xCommand {
    SC8960X_READ_REGISTER = 1,
    SC8960X_GET_STATE,
    SC8960X_GET_LIMITS,
    SC8960X_SET_LIMITS,
    SC8960X_SET_CHARGING,
    SC8960X_SET_POWER_PATH,
    SC8960X_FEED_WATCHDOG,
};

struct Sc8960xLimits {
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
    uint32_t chargeVoltageUv;
    uint32_t inputVoltageUv;
    uint32_t terminationCurrentUa;
    uint32_t ovpCode; /* REG06[7:6], raw selector 0..3; not a voltage request. */
};

/* Single wired input. The board declares its ceiling, and USB detection
 * can further constrain the available budget. */
struct Sc8960xSampling {
    uint32_t pluggedType; /* HDF_BATTERY_PLUG_*, 0 when the connector is unknown. */
    uint32_t sinkVoltageUv; /* Nominal input voltage the board can deliver. */
    uint32_t sinkMaxCurrentUa; /* Board ceiling for input current. */
};

struct Sc8960xConfig {
    uint32_t i2cBus;
    uint32_t i2cAddress;
    bool managedCharging;
    uint32_t initializeHardware; /* 0: read-only probe; 1: configure, initially stopped. */
    uint32_t idMask; /* REG0B, excluding REG_RST. Nonzero is required for writes. */
    uint32_t idValue;
    uint32_t disableNtc; /* Explicit board decision; not inferred from Linux defaults. */
    struct Sc8960xLimits limits; /* Immutable ceilings for runtime ICHG/IINLIM/VREG. */
};

/* Raw register values, not Linux power_supply enums or battery measurements.
 * Reading REG09 consumes its fault latch. First and second reads are both kept. */
struct Sc8960xState {
    uint32_t status;
    uint32_t faultLatched;
    uint32_t faultCurrent;
    uint32_t dpm;
    uint32_t id;
    uint32_t chargeEnabled; /* CHG_CONFIG && !PMIC charge disable; not charging status. */
    uint32_t powerPathEnabled;
    uint32_t pmicChargeDisabled;
    uint32_t pmicDetection;
};

/* Non-destructive sampling: does not read REG09 or consume its fault latch.
 * chargeStatus is REG08[4:3]: idle, precharge, fast charge, charge done.
 * Input presence (REG0A VBUS_GD) is separate from REG08 PG_STAT. */
struct Sc8960xChargeState {
    uint32_t inputReg;
    uint32_t powerReg;
    uint32_t statusReg;
    uint32_t dpmReg;
    uint32_t chargeStatus;
    bool inputPresent;
    bool powerGood;
    bool inputVoltageRegulating;
    bool inputCurrentRegulating;
    bool chargeEnabled;
    bool powerPathEnabled;
    bool otgEnabled;
};

struct Sc8960xPmic;
/* The platform adapter selects and owns the board's PMIC resources. */
int32_t Sc8960xPmicOpen(struct Sc8960xPmic **pmic);
void Sc8960xPmicClose(struct Sc8960xPmic *pmic);
int32_t Sc8960xPmicSetCharging(struct Sc8960xPmic *pmic, bool enable);
int32_t Sc8960xPmicRead(struct Sc8960xPmic *pmic, uint32_t *disabled, uint32_t *detection);

struct Sc8960x;
/* Sleepable APIs, serialized by the chip mutex. Quiesce callers before Close.
 * Open only reads; Initialize is a no-op in read-only mode. In write mode it
 * disables charge/OTG/watchdog, applies limits, and leaves charging disabled.
 * Failed multi-register writes may have partially applied; charging is stopped
 * best-effort and further writes require a new successful Initialize. */
int32_t Sc8960xValidateConfig(const struct Sc8960xConfig *config);
int32_t Sc8960xOpen(const struct Sc8960xConfig *config, struct Sc8960x **chip);
int32_t Sc8960xInitialize(struct Sc8960x *chip, uint32_t inputCurrentUa);
/* Preserve the charging path while pausing and restoring watchdog servicing. */
int32_t Sc8960xSuspend(struct Sc8960x *chip);
int32_t Sc8960xResume(struct Sc8960x *chip);
void Sc8960xClose(struct Sc8960x *chip);
int32_t Sc8960xReadRegister(struct Sc8960x *chip, uint32_t reg, uint32_t *value);
int32_t Sc8960xReadState(struct Sc8960x *chip, struct Sc8960xState *state);
int32_t Sc8960xReadChargeState(struct Sc8960x *chip, struct Sc8960xChargeState *state);
int32_t Sc8960xGetLimits(struct Sc8960x *chip, struct Sc8960xLimits *limits);
int32_t Sc8960xSetLimits(struct Sc8960x *chip, const struct Sc8960xLimits *limits);
int32_t Sc8960xSetCharging(struct Sc8960x *chip, bool enable);
int32_t Sc8960xSetPowerPath(struct Sc8960x *chip, bool enable);
/* Single register writes, mirroring the removed Linux driver. The charger
 * manager writes these one at a time, so Sc8960xSetLimits (which rewrites
 * every limit register and enforces the configured ceilings) cannot be used
 * for them. All values are in the Linux power_supply units: uA / uV. */
int32_t Sc8960xSetChargeCurrent(struct Sc8960x *chip, uint32_t chargeCurrentUa);
int32_t Sc8960xSetInputCurrentLimit(struct Sc8960x *chip, uint32_t inputCurrentUa);
int32_t Sc8960xSetTerminationVoltage(struct Sc8960x *chip, uint32_t terminationVoltageUv);
/* Input OVP selector (REG_6 bits 7:6), in uV. The charger manager raises it
 * to 9 V for fast charge and drops it back to 6 V afterwards. */
int32_t Sc8960xSetOvp(struct Sc8960x *chip, uint32_t ovpUv);
/* Refreshes the host watchdog (REG_1 WD_RST). The port owns the periodic
 * refresher: a delayed work feeds it every 15 s in write mode while awake. */
int32_t Sc8960xFeedWatchdog(struct Sc8960x *chip);

/* Linux power_supply bridge. The name is fixed: the vendor charger manager
 * looks the charger up with power_supply_get_by_name("sc8960x_charger"), the
 * name the removed Linux driver used and that the device tree still lists in
 * cm-chargers. Register it only while the chip is open. */
int32_t Sc8960xPsyRegister(struct Sc8960x *chip);
void Sc8960xPsyUnregister(void);

#endif
