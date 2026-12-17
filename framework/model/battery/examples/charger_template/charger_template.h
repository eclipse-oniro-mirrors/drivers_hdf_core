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

#ifndef HDF_BATTERY_EXAMPLE_CHARGER_H
#define HDF_BATTERY_EXAMPLE_CHARGER_H

#include "hdf_battery_device.h"

/* Synthetic registers, not a real chip layout. The single-threaded host
 * scenario changes them only between samples. */
struct ExampleChargerRegisters {
    bool attached;
    bool sink;
    bool powerGood;
    bool fault;
    bool done;
    uint32_t sourceCurrentUa;
    uint32_t sourceVoltageUv;
    bool enabled;
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
    uint32_t voltageUv;
    uint32_t terminationCurrentUa;
};

struct ExampleCharger {
    struct BatteryChargeLimits limits;
    enum BatteryPlug inputType;
    struct ExampleChargerRegisters registers;
    bool suspended;
    bool sampledFault;
    bool ignoreNextWrite;
    uint32_t reads;
    uint32_t writes;
};

#endif
