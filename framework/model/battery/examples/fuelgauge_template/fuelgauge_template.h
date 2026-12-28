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

#ifndef HDF_BATTERY_EXAMPLE_GAUGE_H
#define HDF_BATTERY_EXAMPLE_GAUGE_H

#include "hdf_battery_device.h"

/* Simulated register units deliberately differ from the framework units. */
struct ExampleGaugeRegisters {
    bool present;
    uint16_t socPermille;
    uint16_t voltageMv;
    int16_t dischargeMa; /* The virtual gauge counts discharge as positive. */
    int16_t temperatureDeciC;
};

struct ExampleGauge {
    struct ExampleGaugeRegisters registers;
    int32_t fullCapacityUah;
    char technology[BATTERY_TECHNOLOGY_SIZE];
    bool conversionStarted;
    bool suspended;
    bool ioError;
    uint32_t preparations;
    uint32_t reads;
    uint32_t calibrations;
};

#endif
