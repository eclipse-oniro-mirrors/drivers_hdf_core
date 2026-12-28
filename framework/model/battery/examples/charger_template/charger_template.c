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

/* In-memory teaching driver. No I2C transfers, no physical charging. */
#include "charger_template.h"
#include "battery_config_parser.h"
#include "hdf_battery_manager.h"
#include "osal_mem.h"

#define EXAMPLE_CHARGER_ID 0x52U
#define EXAMPLE_CURRENT_STEP_UA 50000U
#define EXAMPLE_VOLTAGE_STEP_UV 10000U

static int32_t ChargerProbe(const struct DeviceResourceNode *node, struct ExampleCharger *chip)
{
    struct BatteryDeviceConfig device;
    struct BatteryI2cConfig bus;
    if (BatteryParseDeviceConfig(node, &device) != HDF_SUCCESS ||
        BatteryParseI2cConfig(node, true, &bus) != HDF_SUCCESS ||
        BatteryParseChargeLimits(node, &chip->limits) != HDF_SUCCESS ||
        BatteryParseInputType(node, &chip->inputType) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (!device.enableSampling || chip->inputType != HDF_BATTERY_PLUG_USB) {
        return HDF_ERR_NOT_SUPPORT;
    }
    /* A hardware port opens bus.i2cBus and reads the ID at bus.i2cAddress
     * here. Never take ownership or change limits before verifying identity. */
    if (bus.chipId != EXAMPLE_CHARGER_ID || strcmp(device.chipName, "VirtualCharger") != 0) {
        return HDF_ERR_INVALID_OBJECT;
    }
    chip->registers.sink = true;
    chip->registers.sourceVoltageUv = 5000000;
    chip->registers.sourceCurrentUa = 500000;
    return HDF_SUCCESS;
}

static uint32_t LowerLimit(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static int32_t ChargerRead(void *context, struct BatteryDeviceSample *sample)
{
    struct ExampleCharger *chip = context;
    struct ExampleChargerRegisters raw;
    struct BatterySnapshot *s = &sample->snapshot;
    struct BatteryInput *input = &sample->input;
    struct BatteryChargerFeedback *feedback = &sample->feedback;
    bool connected;
    bool online;

    if (chip->suspended) {
        return HDF_ERR_DEVICE_BUSY;
    }
    /* Replace this copy with one coherent chip + connector acquisition.
     * Return HDF_ERR_IO on bus failure, not a successful unplug event. */
    raw = chip->registers;
    ++chip->reads;
    chip->sampledFault = raw.fault;
    connected = raw.attached && raw.sink;
    online = connected && raw.powerGood;
    s->validMask = BATTERY_PLUG | BATTERY_STATUS | BATTERY_INPUT_LIMITS;
    s->plugged = connected ? chip->inputType : HDF_BATTERY_PLUG_NONE;
    s->pluggedMaxCurrentUa = online ? (int32_t)LowerLimit(raw.sourceCurrentUa, chip->limits.inputCurrentUa) : 0;
    s->pluggedMaxVoltageUv = online ? (int32_t)raw.sourceVoltageUv : 0;
    s->status = HDF_BATTERY_STATUS_DISCHARGING;
    if (connected) {
        if (!raw.powerGood || !raw.enabled || raw.fault) {
            s->status = HDF_BATTERY_STATUS_NOT_CHARGING;
        } else {
            s->status = raw.done ? HDF_BATTERY_STATUS_FULL : HDF_BATTERY_STATUS_CHARGING;
        }
    }

    /* Physical attachment does not by itself authorize drawing power. */
    input->onlineKnown = true;
    input->online = online;
    input->sink = raw.sink;
    input->capabilityKnown = input->online && raw.sourceCurrentUa != 0 && raw.sourceVoltageUv != 0;
    input->maxCurrentUa = input->online ? (uint32_t)s->pluggedMaxCurrentUa : 0;
    input->voltageUv = (uint32_t)s->pluggedMaxVoltageUv;
    input->sampledAtMs = sample->sampledAtMs;
    feedback->validFields = BATTERY_FEEDBACK_STAGE | BATTERY_FEEDBACK_POWER_GOOD;
    feedback->stage = BATTERY_STAGE_IDLE;
    if (input->online && raw.enabled) {
        feedback->stage = raw.done ? BATTERY_STAGE_DONE : BATTERY_STAGE_ACTIVE;
    }
    feedback->inputPowerNotGood = !raw.powerGood;
    feedback->sampledAtMs = sample->sampledAtMs;
    return HDF_SUCCESS;
}

static bool ChargerHealthy(void *context)
{
    const struct ExampleCharger *chip = context;
    return !chip->sampledFault;
}

static uint32_t RoundDown(uint32_t value, uint32_t step)
{
    return value - value % step;
}

static int32_t ChargerProgram(struct ExampleCharger *chip, const struct BatteryChargePlan *plan)
{
    struct ExampleChargerRegisters *reg = &chip->registers;
    ++chip->writes;
    if (chip->ignoreNextWrite) {
        chip->ignoreNextWrite = false;
        return HDF_SUCCESS; /* Simulate a bus ACK without a register change. */
    }
    reg->enabled = false; /* Stop charging only. Leave the system power path intact. */
    if (!plan->enable) {
        return HDF_SUCCESS;
    }
    if (!reg->attached || !reg->sink || !reg->powerGood || reg->fault) {
        return HDF_ERR_IO;
    }
    reg->chargeCurrentUa = RoundDown(LowerLimit(plan->chargeCurrentUa, chip->limits.chargeCurrentUa),
        EXAMPLE_CURRENT_STEP_UA);
    reg->inputCurrentUa = RoundDown(LowerLimit(plan->inputCurrentUa,
        LowerLimit(chip->limits.inputCurrentUa, reg->sourceCurrentUa)), EXAMPLE_CURRENT_STEP_UA);
    reg->voltageUv = RoundDown(LowerLimit(plan->voltageUv, chip->limits.chargeVoltageUv), EXAMPLE_VOLTAGE_STEP_UV);
    reg->terminationCurrentUa = RoundDown(plan->terminationCurrentUa, EXAMPLE_CURRENT_STEP_UA);
    if (!reg->chargeCurrentUa || !reg->inputCurrentUa || !reg->voltageUv ||
        (plan->terminationCurrentUa && !reg->terminationCurrentUa)) {
        return HDF_ERR_OUT_OF_RANGE;
    }
    reg->enabled = true;
    return HDF_SUCCESS;
}

static int32_t ChargerApply(void *context, const struct BatteryChargePlan *requested,
    struct BatteryChargePlan *applied)
{
    struct ExampleCharger *chip = context;
    const struct ExampleChargerRegisters *reg = &chip->registers;
    int32_t ret;
    if (chip->suspended) {
        return HDF_ERR_DEVICE_BUSY;
    }
    ret = ChargerProgram(chip, requested);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    /* Decode actual registers here, including the enable bit on a stop.
     * Unsupported optional fields must stay zero. */
    *applied = (struct BatteryChargePlan){
        .state = requested->state, .reason = requested->reason, .enable = reg->enabled,
    };
    if (reg->enabled) {
        applied->chargeCurrentUa = reg->chargeCurrentUa;
        applied->inputCurrentUa = reg->inputCurrentUa;
        applied->voltageUv = reg->voltageUv;
        applied->terminationCurrentUa = reg->terminationCurrentUa;
    }
    return HDF_SUCCESS;
}

static int32_t ChargerSuspend(void *context)
{
    struct ExampleCharger *chip = context;
    chip->suspended = true;
    return HDF_SUCCESS;
}

static int32_t ChargerResume(void *context)
{
    struct ExampleCharger *chip = context;
    chip->suspended = false;
    return HDF_SUCCESS;
}

static const struct BatteryOps g_chargerSampling = {
    .read = ChargerRead,
    .suspend = ChargerSuspend,
    .resume = ChargerResume,
};

static const struct BatteryChargerOps g_chargerControl = {
    .apply = ChargerApply,
    .programmableLimits = BATTERY_LIMIT_TERMINATION_CURRENT,
    .isChargeHealthy = ChargerHealthy,
};

static void ChargerRelease(struct HdfDeviceObject *device)
{
    struct ExampleCharger *chip;
    if (device == NULL || device->priv == NULL) {
        return;
    }
    chip = device->priv;
    /* Drain any IRQ/notifier work before unregistering. Keep hardware usable
     * until the framework has finished its last stop and released the slot. */
    BatteryUnregister(BATTERY_CHARGER, chip);
    device->priv = NULL;
    OsalMemFree(chip);
}

static int32_t ChargerInit(struct HdfDeviceObject *device)
{
    struct ExampleCharger *chip;
    int32_t ret;
    if (device == NULL || device->priv != NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    chip = OsalMemCalloc(sizeof(*chip));
    if (chip == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    ret = ChargerProbe(device->property, chip);
    if (ret == HDF_SUCCESS) {
        ret = BatteryRegister(BATTERY_CHARGER, device->property, &g_chargerSampling, chip);
    }
    if (ret != HDF_SUCCESS) {
        OsalMemFree(chip);
        return ret;
    }
    device->priv = chip;
    ret = BatteryRegisterChargerOps(&g_chargerControl, chip);
    if (ret == HDF_SUCCESS) {
        ret = BatteryDeviceReady(BATTERY_CHARGER, chip);
    }
    if (ret != HDF_SUCCESS) {
        ChargerRelease(device);
    }
    return ret;
}

static struct HdfDriverEntry g_exampleChargerEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_EXAMPLE_CHARGER",
    .Init = ChargerInit,
    .Release = ChargerRelease,
};
HDF_INIT(g_exampleChargerEntry);
