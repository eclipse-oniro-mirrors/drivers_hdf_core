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

/* HDF battery charger service with optional Linux power_supply compatibility. */
#include "hdf_device_desc.h"
#include "hdf_log.h"
#include "osal_mem.h"
#include "sc8960x_config.h"
#include "sc8960x_typec.h"
#include "hdf_battery_manager.h"
#include "hdf_battery_management.h"

#define HDF_LOG_TAG hdf_sc8960x

#define SC_INPUT_MIN_UA 100000U
#define SC_USB_SDP_MAX_UA 500000U
#define SC_USB_CDP_MAX_UA 1500000U
#define SC_ACOV_STAT_MASK 0x04U /* REG0A[2]: input overvoltage. */

enum ScCdpState {
    SC_CDP_NORMAL = 0,
    SC_CDP_LIMITED,
    SC_CDP_BLOCKED,
};

struct Sc8960xHdf {
    struct IDeviceIoService service;
    struct Sc8960x *chip;
    bool managedCharging;
    bool psyRegistered;
    bool registered;
    bool enableSampling;
    bool inputOnlineKnown;
    bool inputOnline;
    bool chargerInputValid;
    bool typecSinkKnown;
    bool powerGood;
    uint32_t chargeStage;
    enum Sc8960xUsbSource usbSource;
    uint32_t usbInputLimitUa;
    enum ScCdpState cdpState;
    struct Sc8960xSampling sampling;
#ifdef SC8960X_TYPEC_EXTCON
    struct Sc8960xTypec *typec;
#endif
    struct Sc8960xConfig config;
    bool controlStarted;
    bool inputOvervoltage;
    struct BatteryChargePlan lastPlan;
    bool lastPlanValid;
};

#ifdef SC8960X_TYPEC_EXTCON
static void ScTypecStart(struct Sc8960xHdf *driver)
{
    int32_t ret;

    ret = Sc8960xTypecStart(driver, &driver->typec);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("SC8960x Type-C setup failed ret=%{public}d, polling", ret);
    }
}
#endif  // SC8960X_TYPEC_EXTCON

static int32_t ScTypecSinkState(void)
{
#ifdef SC8960X_TYPEC_EXTCON
    return Sc8960xTypecGetSink();
#else
    return HDF_ERR_NOT_SUPPORT;
#endif
}

static uint32_t ScInputLimit(const struct Sc8960xSampling *sampling, int32_t typecSink,
    enum Sc8960xUsbSource *source)
{
    unsigned int phyMaxMa = 0;
    uint32_t limit = sampling->sinkMaxCurrentUa;
    uint32_t sourceLimit;

    *source = SC8960X_USB_UNKNOWN;
    if (sampling->pluggedType == HDF_BATTERY_PLUG_AC) {
        return limit;
    }
#ifdef SC8960X_TYPEC_EXTCON
    if (typecSink > 0) {
        *source = Sc8960xUsbGetSource(&phyMaxMa);
    }
#else
    (void)typecSink;
#endif
    sourceLimit = SC_USB_SDP_MAX_UA;
    if (*source == SC8960X_USB_DCP) {
        sourceLimit = limit;
    } else if (*source == SC8960X_USB_CDP) {
        sourceLimit = SC_USB_CDP_MAX_UA;
    }
    /* Match charger-manager: only SDP uses the USB enumeration current. */
    if (*source == SC8960X_USB_SDP && (uint64_t)phyMaxMa * 1000U < sourceLimit) {
        sourceLimit = phyMaxMa * 1000U;
    }
    if (sourceLimit < limit) {
        limit = sourceLimit;
    }
    /* REG00 cannot represent a nonzero input limit below 100 mA. */
    return limit < SC_INPUT_MIN_UA ? 0 : limit;
}

static enum BatteryChargeStage ScChargeStage(uint32_t chargeStatus)
{
    switch (chargeStatus) {
        case 1: return BATTERY_STAGE_PRECHARGE;
        case 2: return BATTERY_STAGE_ACTIVE;
        case 3: return BATTERY_STAGE_DONE;
        default: return BATTERY_STAGE_IDLE;
    }
}

/* VBUS can recover as soon as charging stops. Keep the reduced budget
 * until Type-C confirms detach, even if the PHY repeats BC1.2 detection. */
static void ScUpdateCdpState(struct Sc8960xHdf *driver, const struct Sc8960xChargeState *state,
    int32_t typecSink)
{
    if (typecSink == 0) {
        driver->cdpState = SC_CDP_NORMAL;
        return;
    }
    /* The previous source and plan describe the load at the time of this read.
     * VINDPM alone is normal during active charging and at termination. */
    if (typecSink < 0 || !driver->lastPlanValid || !driver->lastPlan.enable ||
        (driver->usbSource != SC8960X_USB_CDP && driver->cdpState == SC_CDP_NORMAL) ||
        !state->chargeEnabled || !state->powerPathEnabled || state->otgEnabled ||
        !state->inputVoltageRegulating || (state->dpmReg & SC_ACOV_STAT_MASK)) {
        return;
    }
    if (driver->cdpState == SC_CDP_NORMAL && driver->lastPlan.inputCurrentUa > SC_USB_SDP_MAX_UA &&
        (!state->inputPresent || state->chargeStatus == 0)) {
        driver->cdpState = SC_CDP_LIMITED;
        HDF_LOGE("SC8960x CDP VINDPM stall, cap input at %{public}u uA until detach", SC_USB_SDP_MAX_UA);
    } else if (!state->inputPresent && !state->powerGood) {
        driver->cdpState = SC_CDP_BLOCKED;
        HDF_LOGE("SC8960x CDP VBUS lost at reduced current, inhibit charging until detach");
    }
}

static int32_t ScHdfRead(void *context, struct BatteryDeviceSample *sample)
{
    struct Sc8960xHdf *driver = context;
    struct Sc8960xChargeState state;
    struct BatterySnapshot result = {0};
    enum Sc8960xUsbSource source = SC8960X_USB_UNKNOWN;
    bool chargerInputValid;
    bool online;
    int32_t typecSink;
    int32_t ret;

    if (driver == NULL || sample == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (!driver->enableSampling) {
        return HDF_ERR_NOT_SUPPORT;
    }
    ret = Sc8960xReadChargeState(driver->chip, &state);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    chargerInputValid = state.inputPresent && !state.otgEnabled;
    typecSink = driver->sampling.pluggedType == HDF_BATTERY_PLUG_USB ? ScTypecSinkState() : HDF_ERR_NOT_SUPPORT;
    ScUpdateCdpState(driver, &state, typecSink);
    /* The Type-C sink state describes the board connector, including when VBUS droops. */
    online = typecSink < 0 ? chargerInputValid : typecSink != 0;
    result.validMask = BATTERY_STATUS | BATTERY_INPUT_LIMITS;
    if (!online) {
        result.status = HDF_BATTERY_STATUS_DISCHARGING;
        result.plugged = HDF_BATTERY_PLUG_NONE;
        result.validMask |= BATTERY_PLUG;
    } else {
        uint32_t limit = ScInputLimit(&driver->sampling, typecSink, &source);
        if (driver->cdpState == SC_CDP_BLOCKED) {
            limit = 0;
        } else if (driver->cdpState == SC_CDP_LIMITED && limit > SC_USB_SDP_MAX_UA) {
            limit = SC_USB_SDP_MAX_UA;
        }
        result.pluggedMaxCurrentUa = (int32_t)limit;
        result.pluggedMaxVoltageUv = (int32_t)driver->sampling.sinkVoltageUv;
        if (!chargerInputValid || !state.powerPathEnabled || !state.chargeEnabled) {
            result.status = HDF_BATTERY_STATUS_NOT_CHARGING;
        } else {
            /* The chip can report active charging with PG_STAT low during input voltage regulation. */
            switch (state.chargeStatus) {
                case 1:
                case 2: result.status = HDF_BATTERY_STATUS_CHARGING; break;
                case 3: {
                    /* PG_STAT can clear at DONE with VBUS still present. */
                    bool inputStable = !state.inputVoltageRegulating && !state.inputCurrentRegulating &&
                        (state.dpmReg & SC_ACOV_STAT_MASK) == 0;
                    result.status = state.powerGood || inputStable ?
                        HDF_BATTERY_STATUS_FULL : HDF_BATTERY_STATUS_NOT_CHARGING;
                    break;
                }
                default: result.status = HDF_BATTERY_STATUS_NOT_CHARGING; break;
            }
        }
        /* The chip's VBUS classification is not a board connector type.
         * Without an explicit mapping, leave PLUG unavailable while online. */
        if (driver->sampling.pluggedType != HDF_BATTERY_PLUG_NONE) {
            result.plugged = (int32_t)driver->sampling.pluggedType;
            result.validMask |= BATTERY_PLUG;
        }
    }
    if (!driver->inputOnlineKnown || driver->inputOnline != online ||
        driver->chargerInputValid != chargerInputValid || driver->typecSinkKnown != (typecSink >= 0) ||
        (online && (driver->chargeStage != state.chargeStatus || driver->powerGood != state.powerGood))) {
        /* Keep the sample and its interpretation within the KHDF log format limit. */
        HDF_LOGE("SC8960x input event=%{public}s initial=%{public}d VBUS_GD=%{public}d OTG=%{public}d "
            "plug=%{public}d plug_valid=%{public}d chg_status=%{public}d charge_enabled=%{public}d "
            "EXTCON_SINK=%{public}d",
            online ? "online" : "offline", !driver->inputOnlineKnown, state.inputPresent, state.otgEnabled,
            result.plugged, (result.validMask & BATTERY_PLUG) != 0, result.status, state.chargeEnabled,
            typecSink < 0 ? -1 : typecSink);
        HDF_LOGE("SC8960x input regs REG00=0x%{public}02x REG01=0x%{public}02x REG08=0x%{public}02x "
            "REG0A=0x%{public}02x PG_STAT=%{public}d VINDPM_STAT=%{public}d IINDPM_STAT=%{public}d "
            "CHRG_STAT=%{public}u", state.inputReg, state.powerReg, state.statusReg, state.dpmReg,
            state.powerGood, state.inputVoltageRegulating, state.inputCurrentRegulating, state.chargeStatus);
    }
    driver->inputOnline = online;
    driver->inputOnlineKnown = true;
    driver->chargerInputValid = chargerInputValid;
    driver->typecSinkKnown = typecSink >= 0;
    driver->chargeStage = state.chargeStatus;
    driver->powerGood = state.powerGood;
    if (driver->sampling.pluggedType == HDF_BATTERY_PLUG_USB &&
        (source != driver->usbSource || (uint32_t)result.pluggedMaxCurrentUa != driver->usbInputLimitUa)) {
        static const char *const sourceNames[] = {"UNKNOWN", "SDP", "CDP", "DCP"};
        HDF_LOGE("SC8960x USB source=%{public}s input_limit_ua=%{public}d",
            sourceNames[source], result.pluggedMaxCurrentUa);
        (void)sourceNames;
        driver->usbSource = source;
        driver->usbInputLimitUa = (uint32_t)result.pluggedMaxCurrentUa;
    }
    sample->snapshot = result;
    /* A connected Type-C sink can still have unusable VBUS. Only the
     * control input requires both attachment and valid chip input. */
    /* A brownout must stop charging without resetting the session's safety timers. */
    sample->input.onlineKnown = driver->cdpState == SC_CDP_NORMAL || chargerInputValid;
    sample->input.online = online && chargerInputValid;
    sample->input.capabilityKnown = true;
    sample->input.sink = true;
    sample->input.maxCurrentUa = sample->input.online ? (uint32_t)result.pluggedMaxCurrentUa : 0;
    sample->input.voltageUv = driver->sampling.sinkVoltageUv;
    sample->input.sampledAtMs = sample->sampledAtMs;
    sample->feedback.validFields = BATTERY_FEEDBACK_STAGE | BATTERY_FEEDBACK_POWER_GOOD;
    sample->feedback.inputPowerNotGood = !state.powerGood;
    sample->feedback.stage = ScChargeStage(state.chargeStatus);
    sample->feedback.sampledAtMs = sample->sampledAtMs;
    /* REG0A is non-destructive. Keep the read-to-clear REG09 for diagnostics. */
    driver->inputOvervoltage = (state.dpmReg & SC_ACOV_STAT_MASK) != 0;
    return HDF_SUCCESS;
}

static int32_t ScHdfSuspend(void *context)
{
    struct Sc8960xHdf *driver = context;
    return Sc8960xSuspend(driver->chip);
}

static int32_t ScHdfResume(void *context)
{
    struct Sc8960xHdf *driver = context;
    int32_t ret = Sc8960xResume(driver->chip);
    if (ret == HDF_SUCCESS) {
        /* The next sample computes a new plan using the current USB budget. */
        driver->lastPlanValid = false;
    }
    return ret;
}

static const struct BatteryOps g_scHdfOps = {
    .read = ScHdfRead,
    .suspend = ScHdfSuspend,
    .resume = ScHdfResume,
};

/* Register addresses of the SC8960x, for the startup dump below. */
#define SC_REG_INPUT 0x00        /* IINLIM[4:0] | EN_HIZ[7] */
#define SC_REG_POWER 0x01        /* CHG[4] | OTG[5] | WD_RST[6] */
#define SC_REG_STATUS 0x08       /* charge status[4:3], PG_STAT[2] */
#define SC_REG_DPM 0x0a          /* VBUS_GD[7] | VINDPM_STAT | IINDPM_STAT */

static void ScDumpRegisters(struct Sc8960x *chip)
{
    static const uint8_t regs[] = {SC_REG_INPUT, SC_REG_POWER, SC_REG_STATUS, SC_REG_DPM};
    uint32_t value;
    size_t i;

    for (i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        if (Sc8960xReadRegister(chip, regs[i], &value) == HDF_SUCCESS) {
            HDF_LOGE("SC8960x REG%02X=0x%02x", regs[i], value);
        }
    }
}

static bool ScIsChargeHealthy(void *context)
{
    const struct Sc8960xHdf *driver = context;
    return !driver->inputOvervoltage;
}

static bool ScPlanSame(const struct BatteryChargePlan *a, const struct BatteryChargePlan *b)
{
    return a->enable == b->enable && a->chargeCurrentUa == b->chargeCurrentUa &&
        a->inputCurrentUa == b->inputCurrentUa && a->voltageUv == b->voltageUv &&
        a->terminationCurrentUa == b->terminationCurrentUa;
}

static int32_t ScBackendApply(void *context, const struct BatteryChargePlan *requested,
    struct BatteryChargePlan *applied)
{
    struct Sc8960xHdf *driver = context;
    struct Sc8960xLimits wanted;
    struct Sc8960xLimits actual;
    int32_t ret;

    if (driver == NULL || requested == NULL || applied == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    memset(applied, 0, sizeof(*applied));
    applied->state = requested->state;
    applied->reason = requested->reason;

    /* Probe and sampling must stay read-only until the control owner submits
     * its first plan. Later write failures use the existing recovery path. */
    if (!driver->controlStarted) {
        driver->controlStarted = true;
        ret = Sc8960xInitialize(driver->chip, SC_INPUT_MIN_UA);
        if (ret != HDF_SUCCESS) {
            return ret;
        }
    }

    if (!requested->enable) {
        driver->lastPlanValid = false;
        ret = Sc8960xSetCharging(driver->chip, false);
        if (ret != HDF_SUCCESS) {
            return ret;
        }
        /* Leave a conservative limit for the next source until it is identified. */
        if (driver->lastPlan.enable && driver->sampling.pluggedType == HDF_BATTERY_PLUG_USB) {
            driver->lastPlan.enable = false;
            ret = Sc8960xSetInputCurrentLimit(driver->chip, SC_INPUT_MIN_UA);
            if (ret != HDF_SUCCESS) {
                return ret;
            }
        }
        applied->enable = false;
        return HDF_SUCCESS;
    }

    /* Never exceed the ceilings this board configured for the chip. */
    wanted = driver->config.limits;
    if (requested->chargeCurrentUa != 0 && requested->chargeCurrentUa < wanted.chargeCurrentUa) {
        wanted.chargeCurrentUa = requested->chargeCurrentUa;
    }
    if (requested->inputCurrentUa != 0 && requested->inputCurrentUa < wanted.inputCurrentUa) {
        wanted.inputCurrentUa = requested->inputCurrentUa;
    }
    if (requested->voltageUv != 0 && requested->voltageUv < wanted.chargeVoltageUv) {
        wanted.chargeVoltageUv = requested->voltageUv;
    }
    if (requested->terminationCurrentUa != 0 && requested->terminationCurrentUa < wanted.terminationCurrentUa) {
        wanted.terminationCurrentUa = requested->terminationCurrentUa;
    }

    if (!driver->lastPlanValid || !ScPlanSame(&driver->lastPlan, requested)) {
        /* SetLimits stops the charger while it rewrites the limit registers.
         * Only do it when the plan actually changed: the management loop
         * applies the same plan on every sample cycle. */
        ret = Sc8960xSetLimits(driver->chip, &wanted);
        /* A write failure invalidates the chip. Only a new permitted plan
         * after the actuator latch clears may attempt one cold restart. */
        if (ret == HDF_ERR_NOT_SUPPORT && driver->config.initializeHardware) {
            ret = Sc8960xInitialize(driver->chip, SC_INPUT_MIN_UA);
            if (ret == HDF_SUCCESS) {
                ret = Sc8960xSetLimits(driver->chip, &wanted);
            }
        }
        if (ret != HDF_SUCCESS) {
            (void)Sc8960xSetCharging(driver->chip, false);
            driver->lastPlanValid = false;
            return ret;
        }
        driver->lastPlan = *requested;
        driver->lastPlanValid = true;
    }

    /* Enabling is idempotent and also restores charging if something cleared
     * CHG between two samples. */
    ret = Sc8960xSetCharging(driver->chip, true);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    ret = Sc8960xGetLimits(driver->chip, &actual);
    if (ret != HDF_SUCCESS) {
        return ret;
    }

    applied->enable = true;
    applied->chargeCurrentUa = actual.chargeCurrentUa;
    applied->inputCurrentUa = actual.inputCurrentUa;
    applied->voltageUv = actual.chargeVoltageUv;
    applied->terminationCurrentUa = actual.terminationCurrentUa;
    return HDF_SUCCESS;
}

static const struct BatteryChargerOps g_scBackendOps = {
    .isChargeHealthy = ScIsChargeHealthy,
    .apply = ScBackendApply,
    .programmableLimits = BATTERY_LIMIT_TERMINATION_CURRENT,
    .capabilities = {.minChargeCurrentUa = 60000, .minChargeVoltageUv = 3856000},
};

static const struct BatteryChargerOps g_scObserveOps = {
    .isChargeHealthy = ScIsChargeHealthy,
};

static int32_t ScDispatch(struct HdfDeviceIoClient *client, int cmd,
    struct HdfSBuf *data, struct HdfSBuf *reply)
{
    struct Sc8960xHdf *driver;
    struct Sc8960xState state;
    struct Sc8960xLimits limits;
    uint32_t version;
    uint32_t value;
    int32_t ret;

    if (client == NULL || client->device == NULL || client->device->priv == NULL || data == NULL || reply == NULL ||
        !HdfSbufReadUint32(data, &version) || version != SC8960X_HDF_VERSION) {
        return HDF_ERR_INVALID_PARAM;
    }
    driver = client->device->priv;
    if (driver->managedCharging && (cmd == SC8960X_SET_LIMITS || cmd == SC8960X_SET_CHARGING ||
        cmd == SC8960X_SET_POWER_PATH || cmd == SC8960X_FEED_WATCHDOG)) {
        return HDF_ERR_NOT_SUPPORT;
    }
    switch (cmd) {
        case SC8960X_READ_REGISTER:
            if (!HdfSbufReadUint32(data, &value) || value >= SC8960X_REGISTER_COUNT) {
                return HDF_ERR_INVALID_PARAM;
            }
            ret = Sc8960xReadRegister(driver->chip, value, &value);
            if (ret != HDF_SUCCESS) {
                return ret;
            }
            return HdfSbufWriteUint32(reply, SC8960X_HDF_VERSION) &&
                HdfSbufWriteUint32(reply, value) ? HDF_SUCCESS : HDF_ERR_IO;
        case SC8960X_GET_STATE:
            ret = Sc8960xReadState(driver->chip, &state);
            if (ret != HDF_SUCCESS) {
                return ret;
            }
            return HdfSbufWriteUint32(reply, SC8960X_HDF_VERSION) &&
                HdfSbufWriteUint32(reply, state.status) && HdfSbufWriteUint32(reply, state.faultLatched) &&
                HdfSbufWriteUint32(reply, state.faultCurrent) && HdfSbufWriteUint32(reply, state.dpm) &&
                HdfSbufWriteUint32(reply, state.id) && HdfSbufWriteUint32(reply, state.chargeEnabled) &&
                HdfSbufWriteUint32(reply, state.powerPathEnabled) &&
                HdfSbufWriteUint32(reply, state.pmicChargeDisabled) &&
                HdfSbufWriteUint32(reply, state.pmicDetection) ? HDF_SUCCESS : HDF_ERR_IO;
        case SC8960X_GET_LIMITS:
            ret = Sc8960xGetLimits(driver->chip, &limits);
            if (ret != HDF_SUCCESS) {
                return ret;
            }
            return HdfSbufWriteUint32(reply, SC8960X_HDF_VERSION) &&
                HdfSbufWriteUint32(reply, limits.chargeCurrentUa) && HdfSbufWriteUint32(reply, limits.inputCurrentUa) &&
                HdfSbufWriteUint32(reply, limits.chargeVoltageUv) && HdfSbufWriteUint32(reply, limits.inputVoltageUv) &&
                HdfSbufWriteUint32(reply, limits.terminationCurrentUa) && HdfSbufWriteUint32(reply, limits.ovpCode) ?
                HDF_SUCCESS : HDF_ERR_IO;
        case SC8960X_SET_LIMITS:
            if (!HdfSbufReadUint32(data, &limits.chargeCurrentUa) ||
                !HdfSbufReadUint32(data, &limits.inputCurrentUa) ||
                !HdfSbufReadUint32(data, &limits.chargeVoltageUv) ||
                !HdfSbufReadUint32(data, &limits.inputVoltageUv) ||
                !HdfSbufReadUint32(data, &limits.terminationCurrentUa) ||
                !HdfSbufReadUint32(data, &limits.ovpCode)) {
                return HDF_ERR_INVALID_PARAM;
            }
            return Sc8960xSetLimits(driver->chip, &limits);
        case SC8960X_SET_CHARGING:
            if (!HdfSbufReadUint32(data, &value) || value > 1) {
                return HDF_ERR_INVALID_PARAM;
            }
            return Sc8960xSetCharging(driver->chip, value != 0);
        case SC8960X_SET_POWER_PATH:
            if (!HdfSbufReadUint32(data, &value) || value > 1) {
                return HDF_ERR_INVALID_PARAM;
            }
            return Sc8960xSetPowerPath(driver->chip, value != 0);
        case SC8960X_FEED_WATCHDOG:
            return Sc8960xFeedWatchdog(driver->chip);
        default:
            return HDF_ERR_NOT_SUPPORT;
    }
}

static int32_t Sc8960xDeviceBind(struct HdfDeviceObject *device)
{
    struct Sc8960xHdf *driver;
    if (device == NULL || device->priv != NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    driver = OsalMemCalloc(sizeof(*driver));
    if (driver == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    driver->service.Dispatch = ScDispatch;
    device->priv = driver;
    device->service = &driver->service;
    return HDF_SUCCESS;
}

static void Sc8960xDeviceRelease(struct HdfDeviceObject *device)
{
    struct Sc8960xHdf *driver;
    if (device == NULL || device->priv == NULL) {
        return;
    }
    driver = device->priv;
#ifdef SC8960X_TYPEC_EXTCON
    Sc8960xTypecStop(driver->typec);
#endif
    if (driver->registered) {
        BatteryUnregister(BATTERY_CHARGER, driver);
    }
    if (driver->psyRegistered) {
        Sc8960xPsyUnregister();
    }
    Sc8960xClose(driver->chip);
    device->priv = NULL;
    device->service = NULL;
    OsalMemFree(driver);
}

static int32_t Sc8960xInitWithConfig(struct HdfDeviceObject *device, const struct Sc8960xBoardConfig *boardConfig)
{
    const struct Sc8960xConfig *config = &boardConfig->hardware;
    struct Sc8960xHdf *driver;
    int32_t ret;
    if (device == NULL || device->priv == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    driver = device->priv;
    driver->managedCharging = config->managedCharging;
    driver->config = *config;
    driver->sampling = boardConfig->sampling;
    driver->enableSampling = boardConfig->enableSampling;

    ret = Sc8960xOpen(config, &driver->chip);
    if (ret == HDF_SUCCESS) {
        /* Claim the slot before hardware writes, even when sampling is disabled.
         * A duplicate must not stop or unregister the current charger. */
        ret = BatteryRegister(BATTERY_CHARGER, device->property, &g_scHdfOps, driver);
        driver->registered = ret == HDF_SUCCESS;
    }
    if (ret == HDF_SUCCESS) {
        /* One-shot register dump: shows the input current limit, the OTG bit,
         * the charge status and the VBUS/DPM status of the source. */
        ScDumpRegisters(driver->chip);
    }
    if (ret == HDF_SUCCESS && boardConfig->enableSampling) {
        const struct BatteryChargerOps *ops = driver->managedCharging && config->initializeHardware ?
            &g_scBackendOps : &g_scObserveOps;
        ret = BatteryRegisterChargerOps(ops, driver);
    }
    if (ret == HDF_SUCCESS && !driver->managedCharging) {
        ret = Sc8960xInitialize(driver->chip, config->limits.inputCurrentUa);
    }
    if (ret == HDF_SUCCESS && !driver->managedCharging) {
        /* The charger manager finds the charger by the power supply name
         * "sc8960x_charger"; without it charger-manager never probes. */
        ret = Sc8960xPsyRegister(driver->chip);
        driver->psyRegistered = ret == HDF_SUCCESS;
    }
    if (ret != HDF_SUCCESS) {
        Sc8960xDeviceRelease(device);
        return ret;
    }

#ifdef SC8960X_TYPEC_EXTCON
    if (boardConfig->enableSampling && driver->sampling.pluggedType == HDF_BATTERY_PLUG_USB) {
        ScTypecStart(driver);
    }
#endif

    if (boardConfig->enableSampling) {
        ret = BatteryDeviceReady(BATTERY_CHARGER, driver);
        if (ret != HDF_SUCCESS) {
            Sc8960xDeviceRelease(device);
            return ret;
        }
    }

    HDF_LOGI("SC8960x backend=%{public}s", driver->managedCharging ? "HDF" : "Linux compatibility");
    HDF_LOGI("%{public}s HDF ready, I2C %{public}u@0x%{public}x writes_allowed=%{public}u",
        boardConfig->chipName, config->i2cBus, config->i2cAddress, config->initializeHardware);
    return HDF_SUCCESS;
}

static int32_t Sc8960xDeviceInit(struct HdfDeviceObject *device)
{
    struct Sc8960xBoardConfig config;

    if (device == NULL || device->priv == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    if (Sc8960xParseConfig(device->property, &config) != HDF_SUCCESS) {
        Sc8960xDeviceRelease(device);
        return HDF_ERR_INVALID_PARAM;
    }
    return Sc8960xInitWithConfig(device, &config);
}

static struct HdfDriverEntry g_sc8960xEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_CHARGER_SC8960X",
    .Bind = Sc8960xDeviceBind,
    .Init = Sc8960xDeviceInit,
    .Release = Sc8960xDeviceRelease,
};
HDF_INIT(g_sc8960xEntry);
