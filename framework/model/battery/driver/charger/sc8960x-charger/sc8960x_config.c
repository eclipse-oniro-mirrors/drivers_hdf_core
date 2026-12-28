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

#include "sc8960x_config.h"
#include "battery_config_parser.h"
#include "device_resource_if.h"

int32_t Sc8960xParseConfig(const struct DeviceResourceNode *node, struct Sc8960xBoardConfig *config)
{
    struct Sc8960xBoardConfig parsed = g_sc8960xDefaults;
    struct BatteryDeviceConfig instance;
    struct BatteryI2cConfig bus;
    struct BatteryChargeLimits limits;
    enum BatteryPlug type;
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);

    if (config == NULL || r == NULL || r->GetUint32 == NULL ||
        BatteryParseDeviceConfig(node, &instance) != HDF_SUCCESS ||
        BatteryParseI2cConfig(node, true, &bus) != HDF_SUCCESS ||
        BatteryParseChargeLimits(node, &limits) != HDF_SUCCESS ||
        BatteryParseInputType(node, &type) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    parsed.chipName = instance.chipName;
    parsed.enableSampling = instance.enableSampling;
    if (instance.observeOnly && parsed.hardware.managedCharging) {
        parsed.hardware.initializeHardware = 0;
    }
    parsed.hardware.i2cBus = bus.i2cBus;
    parsed.hardware.i2cAddress = bus.i2cAddress;
    parsed.hardware.idValue = bus.chipId;
    parsed.hardware.limits.chargeVoltageUv = limits.chargeVoltageUv;
    parsed.hardware.limits.chargeCurrentUa = limits.chargeCurrentUa;
    parsed.hardware.limits.inputCurrentUa = limits.inputCurrentUa;
    parsed.sampling.pluggedType = type;
    parsed.sampling.sinkMaxCurrentUa = limits.inputCurrentUa;
    /* The nominal rail voltage is distinct from the VINDPM register setting. */
    parsed.sampling.sinkVoltageUv = 5000000;
    if (type == HDF_BATTERY_PLUG_AC &&
        (r->GetUint32(node, "inputVoltageUv", &parsed.sampling.sinkVoltageUv, 0) != HDF_SUCCESS ||
        parsed.sampling.sinkVoltageUv != 5000000)) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (Sc8960xValidateConfig(&parsed.hardware) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    *config = parsed;
    return HDF_SUCCESS;
}
