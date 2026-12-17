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

/* Linux power_supply bridge for the HDF SC8960x charger.
 *
 * Why this file exists
 * --------------------
 * The vendor charger manager looks the charger up by name. The device tree
 * says
 *     fast_charge-sc8960x.dtsi:  cm-chargers = "sc8960x_charger";
 * and charger-manager.c: cm_check_charger_psy_ready_status() does
 *     power_supply_get_by_name("sc8960x_charger")
 * and returns -EPROBE_DEFER when that power supply does not exist. That is
 * why charger-manager stays in the deferred probe list forever once the
 * Linux charger driver is gone.
 *
 * The power supply used to be registered by that driver:
 *     drivers/power/supply/sc8960x-charger.c
 *       devm_power_supply_register(dev, &sc8960x_charger_desc, &charger_cfg)
 *       sc8960x_charger_desc.name = "sc8960x_charger"
 *
 * This module re-exposes the HDF chip state under exactly that name so the
 * charger manager finds it again. The property semantics mirror the removed
 * driver:
 *
 *   STATUS                  get : charging ? CHARGING : NOT_CHARGING
 *                           get : val->intval == CM_POWER_PATH_{EN,DIS}ABLE_CMD
 *                                 -> power path enabled (1) / disabled (0)
 *                           set : CM_POWER_PATH_ENABLE_CMD  -> power path on
 *                                 CM_POWER_PATH_DISABLE_CMD -> power path off
 *                                 CM_FAST_CHARGE_OVP_ENABLE_CMD  -> OVP 9 V
 *                                 CM_FAST_CHARGE_OVP_DISABLE_CMD -> OVP 6 V
 *                                 0                             -> stop charging
 *                                 CM_FAST_CHARGE_NORMAL_CMD (1) -> start charging
 *                                 anything else                 -> -EINVAL
 *   CONSTANT_CHARGE_CURRENT get : programmed charge current, uA
 *                           set : programmed charge current, uA
 *   INPUT_CURRENT_LIMIT     get : programmed input current limit, uA
 *                           set : programmed input current limit, uA
 *   CONSTANT_CHARGE_VOLTAGE_MAX
 *                           set : termination voltage, uV
 *   HEALTH                  get : GOOD (the removed driver did the same)
 *   CALIBRATE               get : 1 while the PMIC allows charging
 *                           set : 1 start charging, 0 stop charging
 *   TYPE                    get : POWER_SUPPLY_TYPE_UNKNOWN
 *
 * The removed driver also accepted PRESENT and TYPE writes. PRESENT had no
 * implementation there either (it only returned -EINVAL) and TYPE merely
 * selected the wireless charger variant, so both stay unwritable here.
 *
 * Read-only mode
 * --------------
 * The HCS configuration defaults to initializeHardware = 0, which is a
 * discovery-only mode: the chip is never written. In that mode the chip
 * refuses every write (Sc8960xSetCharging / Sc8960xSetPowerPath return
 * HDF_ERR_NOT_SUPPORT), so the set path below reports -EIO and logs it
 * once. Enable initializeHardware = 1 with the correct idMask/idValue to
 * make the write path work.
 */
#include <linux/device.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/power_supply.h>
#include <linux/power/charger-manager.h>
#include <linux/sysfs.h>

#include "sc8960x_charger.h"
#include "hdf_log.h"
#include "osal_mem.h"

#define HDF_LOG_TAG sc8960x_psy

/* Input OVP levels the charger manager asks for, in uV. */
#define SC8960X_OVP_9V_UV 9000000U
#define SC8960X_OVP_6V_UV 6000000U

struct Sc8960xPsy {
    struct Sc8960x *chip;
    struct device *parent;
    struct power_supply *psy;
};

static struct Sc8960xPsy *g_sc8960xPsy = NULL;

static enum power_supply_property g_sc8960xPsyProps[] = {
    POWER_SUPPLY_PROP_STATUS,
    POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
    POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
    POWER_SUPPLY_PROP_HEALTH,
    POWER_SUPPLY_PROP_CALIBRATE,
    POWER_SUPPLY_PROP_TYPE,
};

static int Sc8960xPsyGet(struct power_supply *psy, enum power_supply_property psp,
    union power_supply_propval *val)
{
    struct Sc8960xPsy *bridge = power_supply_get_drvdata(psy);
    struct Sc8960xState state;
    struct Sc8960xLimits limits;
    int32_t ret;

    if (bridge == NULL || bridge->chip == NULL) {
        return -ENODEV;
    }
    switch (psp) {
    case POWER_SUPPLY_PROP_STATUS:
        ret = Sc8960xReadState(bridge->chip, &state);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        /* The removed driver let the caller pass the power path command in
         * val->intval; charger-manager relies on that to read back the
         * power path state. Keep the same convention. */
        if (val->intval == CM_POWER_PATH_ENABLE_CMD ||
            val->intval == CM_POWER_PATH_DISABLE_CMD) {
            val->intval = state.powerPathEnabled ? 1 : 0;
            break;
        }
        val->intval = state.chargeEnabled ? POWER_SUPPLY_STATUS_CHARGING :
            POWER_SUPPLY_STATUS_NOT_CHARGING;
        break;
    case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
        ret = Sc8960xReadState(bridge->chip, &state);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        if (!state.chargeEnabled) {
            /* The removed driver reported 0 while the charger was idle. */
            val->intval = 0;
            break;
        }
        ret = Sc8960xGetLimits(bridge->chip, &limits);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        val->intval = (int)limits.chargeCurrentUa;
        break;
    case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
        ret = Sc8960xReadState(bridge->chip, &state);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        if (!state.chargeEnabled) {
            val->intval = 0;
            break;
        }
        ret = Sc8960xGetLimits(bridge->chip, &limits);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        val->intval = (int)limits.inputCurrentUa;
        break;
    case POWER_SUPPLY_PROP_HEALTH:
        val->intval = POWER_SUPPLY_HEALTH_GOOD;
        break;
    case POWER_SUPPLY_PROP_CALIBRATE:
        ret = Sc8960xReadState(bridge->chip, &state);
        if (ret != HDF_SUCCESS) {
            return -EIO;
        }
        val->intval = state.pmicChargeDisabled ? 0 : 1;
        break;
    case POWER_SUPPLY_PROP_TYPE:
        val->intval = POWER_SUPPLY_TYPE_UNKNOWN;
        break;
    default:
        return -EINVAL;
    }
    return 0;
}

static int Sc8960xPsySet(struct power_supply *psy, enum power_supply_property psp,
    const union power_supply_propval *val)
{
    struct Sc8960xPsy *bridge = power_supply_get_drvdata(psy);
    int32_t ret;

    if (bridge == NULL || bridge->chip == NULL) {
        return -ENODEV;
    }
    switch (psp) {
    case POWER_SUPPLY_PROP_STATUS:
        /* The charger manager multiplexes several commands over STATUS.
         * The removed driver handled them like this
         * (sc8960x_charger_set_status()):
         *   CM_POWER_PATH_ENABLE_CMD / CM_POWER_PATH_DISABLE_CMD -> power path
         *   CM_FAST_CHARGE_OVP_ENABLE_CMD                        -> OVP 9 V
         *   CM_FAST_CHARGE_OVP_DISABLE_CMD                       -> OVP 6 V
         *   0                                                    -> stop charging
         *   CM_FAST_CHARGE_NORMAL_CMD (1)                        -> start charging
         * and it returned without touching the charge switch for every value
         * above 1. Anything else has to fail explicitly: treating an unknown
         * command as "start charging" would switch the charger on behind the
         * charger manager's back. */
        if (val->intval == CM_POWER_PATH_ENABLE_CMD) {
            ret = Sc8960xSetPowerPath(bridge->chip, true);
        } else if (val->intval == CM_POWER_PATH_DISABLE_CMD) {
            ret = Sc8960xSetPowerPath(bridge->chip, false);
        } else if (val->intval == CM_FAST_CHARGE_OVP_ENABLE_CMD) {
            ret = Sc8960xSetOvp(bridge->chip, SC8960X_OVP_9V_UV);
        } else if (val->intval == CM_FAST_CHARGE_OVP_DISABLE_CMD) {
            ret = Sc8960xSetOvp(bridge->chip, SC8960X_OVP_6V_UV);
        } else if (val->intval == CM_FAST_CHARGE_NORMAL_CMD) {
            ret = Sc8960xSetCharging(bridge->chip, true);
        } else if (val->intval == 0) {
            ret = Sc8960xSetCharging(bridge->chip, false);
        } else {
            HDF_LOGE("sc8960x charger: unsupported STATUS command %{public}d", (int)val->intval);
            return -EINVAL;
        }
        break;
    case POWER_SUPPLY_PROP_CALIBRATE:
        ret = Sc8960xSetCharging(bridge->chip, val->intval != 0);
        break;
    case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
        ret = Sc8960xSetChargeCurrent(bridge->chip, (uint32_t)(val->intval > 0 ? val->intval : 0));
        break;
    case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
        ret = Sc8960xSetInputCurrentLimit(bridge->chip, (uint32_t)(val->intval > 0 ? val->intval : 0));
        break;
    case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
        ret = Sc8960xSetTerminationVoltage(bridge->chip, (uint32_t)(val->intval > 0 ? val->intval : 0));
        break;
    default:
        return -EINVAL;
    }
    if (ret != HDF_SUCCESS) {
        /* HDF_ERR_NOT_SUPPORT here means the chip is in read-only mode
         * (initializeHardware = 0 in the HCS configuration). */
        HDF_LOGE("sc8960x charger write property %{public}d failed: %{public}d", (int)psp, (int)ret);
        return -EIO;
    }
    return 0;
}

static int Sc8960xPsyIsWriteable(struct power_supply *psy, enum power_supply_property psp)
{
    switch (psp) {
    case POWER_SUPPLY_PROP_STATUS:
    case POWER_SUPPLY_PROP_CALIBRATE:
    case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
    case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
    case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
        return 1;
    default:
        return 0;
    }
}

/* Raw register dump.
 *
 * The property path above is the vendor charger manager's view of the chip.
 * It is deliberately narrow: it only exposes the properties the manager
 * drives, and it reports 0 for the limit properties while the charger is
 * idle. To see what actually sits in the chip, this attribute reads every
 * register back over I2C:
 *
 *     cat /sys/class/power_supply/sc8960x_charger/registers
 *
 * The register names are the ones the removed Linux driver used
 * (drivers/power/supply/sc8960x-charger.c: reg_tab).
 */
static const char *const g_sc8960xRegNames[SC8960X_REGISTER_COUNT] = {
    "EN_HIZ/EN_ICHG_MON/IINDPM",
    "PFM_DIS/WD_RST/OTG_CONFIG/CHG_CONFIG/SYS_Min/Min_VBAT_SEL",
    "BOOST_LIM/ICHG",
    "IPRECHG/ITERM",
    "VREG/TOPOFF_TIMER/VRECHG",
    "EN_TERM/WATCHDOG/EN_TIMER/CHG_TIMER/TREG/JEITA_ISET",
    "OVP/BOOSTV1/VINDPM",
    "IINDET_EN/TMR2X_EN/BATFET_DIS/JEITA_VSET/BATFET_DLY/BATFET_RST_EN",
    "VBUS_STAT/CHRG_STAT/PG_STAT/THERM_STAT/VSYS_STAT",
    "WATCHDOG_FAULT/BOOST_FAULT/CHRG_FAULT/BAT_FAULT/NTC_FAULT",
    "VBUS_GD/VINDPM_STAT/IINDPM_STAT/CV_STAT/TOPOFF_ACTIVE/ACOV_STAT",
    "REG_RST/PN/DEV_REV",
    "JEITA_COOL_ISET2/JEITA_WARM_VSET2/JEITA_WARM_ISET/JEITA_TEMP",
    "VBAT_REG_LSB/BOOST_NTC_TEMP/BOOSTV2/ISCP",
    "VTC_VBATLOW/INPUT_DET_DONE/AUTO_DPDM_EN/BUCK_FRE/VSYSOVP/NTC_DIS",
};

static ssize_t Sc8960xPsyRegistersShow(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct power_supply *psy = dev_get_drvdata(dev);
    struct Sc8960xPsy *bridge;
    struct Sc8960xState state;
    struct Sc8960xLimits limits;
    int count = 0;
    uint32_t i;

    if (psy == NULL) {
        return -ENODEV;
    }
    bridge = (struct Sc8960xPsy *)psy->drv_data;
    if (bridge == NULL || bridge->chip == NULL) {
        return -ENODEV;
    }
    for (i = 0; i < SC8960X_REGISTER_COUNT; ++i) {
        uint32_t value = 0;
        int32_t ret = Sc8960xReadRegister(bridge->chip, i, &value);
        if (ret != HDF_SUCCESS) {
            count += sysfs_emit_at(buf, count, "REG_0x%02x=<read failed: %d>  %s\n", i, (int)ret,
                g_sc8960xRegNames[i]);
            continue;
        }
        count += sysfs_emit_at(buf, count, "REG_0x%02x=0x%02x  %s\n", i, value & 0xffU, g_sc8960xRegNames[i]);
    }
    if (Sc8960xReadState(bridge->chip, &state) == HDF_SUCCESS &&
        Sc8960xGetLimits(bridge->chip, &limits) == HDF_SUCCESS) {
        count += sysfs_emit_at(buf, count,
            "=== decoded ===\n"
            "IINLIM=%uuA ICHG=%uuA VREG=%uuV ITERM=%uuA VINDPM=%uuV OVP_CODE=%u\n"
            "CHG_ENABLED=%u POWER_PATH=%u PMIC_CHARGE_DISABLE=%u ID=0x%02x FAULT=0x%02x\n",
            limits.inputCurrentUa, limits.chargeCurrentUa, limits.chargeVoltageUv,
            limits.terminationCurrentUa, limits.inputVoltageUv, limits.ovpCode, state.chargeEnabled,
            state.powerPathEnabled, state.pmicChargeDisabled, state.id & 0xffU, state.faultLatched & 0xffU);
    } else {
        count += sysfs_emit_at(buf, count, "=== decoded ===\n<state read failed>\n");
    }
    return count;
}

static DEVICE_ATTR(registers, 0444, Sc8960xPsyRegistersShow, NULL);

static struct attribute *g_sc8960xPsyAttrs[] = {
    &dev_attr_registers.attr,
    NULL,
};

static const struct attribute_group g_sc8960xPsyAttrGroup = {
    .attrs = g_sc8960xPsyAttrs,
};

static const struct attribute_group *g_sc8960xPsyAttrGroups[] = {
    &g_sc8960xPsyAttrGroup,
    NULL,
};

static const struct power_supply_desc g_sc8960xPsyDesc = {
    .name = "sc8960x_charger",
    .type = POWER_SUPPLY_TYPE_UNKNOWN,
    .properties = g_sc8960xPsyProps,
    .num_properties = ARRAY_SIZE(g_sc8960xPsyProps),
    .get_property = Sc8960xPsyGet,
    .set_property = Sc8960xPsySet,
    .property_is_writeable = Sc8960xPsyIsWriteable,
    /* The thermal framework would otherwise try to register this as a
     * cooling device; the charger does not drive any thermal zone. */
    .no_thermal = true,
};

int32_t Sc8960xPsyRegister(struct Sc8960x *chip)
{
    struct power_supply_config config = {0};
    struct Sc8960xPsy *bridge;

    if (chip == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (g_sc8960xPsy != NULL) {
        /* Already registered; just follow the new chip. */
        g_sc8960xPsy->chip = chip;
        return HDF_SUCCESS;
    }
    bridge = OsalMemCalloc(sizeof(*bridge));
    if (bridge == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    bridge->chip = chip;
    /* A power supply needs a real device for its sysfs directory. The HDF
     * device object has none, so create a root device like the battery
     * bridge (adapter/linux/battery_power_supply.c) does. */
    bridge->parent = root_device_register("sc8960x_charger_parent");
    if (IS_ERR(bridge->parent)) {
        bridge->parent = NULL;
        OsalMemFree(bridge);
        return HDF_ERR_IO;
    }
    config.drv_data = bridge;
    /* Adds /sys/class/power_supply/sc8960x_charger/registers */
    config.attr_grp = g_sc8960xPsyAttrGroups;
    bridge->psy = power_supply_register(bridge->parent, &g_sc8960xPsyDesc, &config);
    if (IS_ERR(bridge->psy)) {
        bridge->psy = NULL;
        root_device_unregister(bridge->parent);
        OsalMemFree(bridge);
        return HDF_ERR_IO;
    }
    g_sc8960xPsy = bridge;
    HDF_LOGE("sc8960x charger power supply registered as %{public}s", g_sc8960xPsyDesc.name);
    return HDF_SUCCESS;
}

void Sc8960xPsyUnregister(void)
{
    struct Sc8960xPsy *bridge = g_sc8960xPsy;

    if (bridge == NULL) {
        return;
    }
    g_sc8960xPsy = NULL;
    if (bridge->psy != NULL) {
        power_supply_unregister(bridge->psy);
    }
    if (bridge->parent != NULL) {
        root_device_unregister(bridge->parent);
    }
    OsalMemFree(bridge);
}
