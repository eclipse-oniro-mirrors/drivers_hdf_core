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

#ifndef HDF_SC8960X_CONFIG_H
#define HDF_SC8960X_CONFIG_H

#include "hdf_battery_protocol.h"
#include "sc8960x_charger.h"

struct Sc8960xBoardConfig {
    struct Sc8960xConfig hardware;
    struct Sc8960xSampling sampling;
    const char *chipName;
    bool enableSampling;
};

/* Private chip settings. HCS supplies the instance, bus and charging ceilings. */
static const struct Sc8960xBoardConfig g_sc8960xDefaults = {
    .hardware = {
        .managedCharging = true,
        .initializeHardware = 1,
        /* Exclude the REG0B reset bit from the identity check. */
        .idMask = 0x7f,
        .disableNtc = 1,
        .limits = {
            .inputVoltageUv = 4432000, // Input regulation threshold (VINDPM).
            .terminationCurrentUa = 150000,
            .ovpCode = 1, // 6 V input overvoltage protection.
        },
    },
};

struct DeviceResourceNode;
int32_t Sc8960xParseConfig(const struct DeviceResourceNode *node, struct Sc8960xBoardConfig *config);

#endif
