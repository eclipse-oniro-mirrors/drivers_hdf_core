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

#ifndef HDF_UMP9620_FGU_CONFIG_H
#define HDF_UMP9620_FGU_CONFIG_H

#include "battery_config_parser.h"

#define UMP9620_FGU_MAX_CALIB_RANGES 4U
#define UMP9620_FGU_MIN_VOLTAGE_UV 2000000
#define UMP9620_FGU_MAX_VOLTAGE_UV 5000000

struct Ump9620OcvRange {
    uint32_t lowUv;
    uint32_t highUv;
};

struct Ump9620FguConfig {
    struct BatteryDeviceConfig device;
    struct BatteryI2cConfig i2c;
    uint32_t fullCapacityMah;
    uint32_t senseResistanceUohm;
    uint32_t internalResistanceUohm;
    int32_t constantTemperatureDeciC;
    bool hasConstantTemperature;
    const char *technology; /* Borrowed from the HCS node. */
    uint32_t ocvCount;
    struct BatteryOcvPoint ocv[BATTERY_OCV_MAX_POINTS];
    uint32_t bootCalibMinOffSeconds; /* Zero disables boot calibration. */
    size_t bootCalibOcvRangeCount;
    struct Ump9620OcvRange bootCalibOcvRanges[UMP9620_FGU_MAX_CALIB_RANGES];
};

int32_t BatteryParseUmp9620Config(const struct DeviceResourceNode *property, struct Ump9620FguConfig *config);

#endif
