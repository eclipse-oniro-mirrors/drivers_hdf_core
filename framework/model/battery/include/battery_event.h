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

#ifndef HDF_BATTERY_EVENT_H
#define HDF_BATTERY_EVENT_H

#include "hdf_battery_protocol.h"

enum BatteryEvent {
    BATTERY_EVENT_INPUT_ATTACHED = 1U << 0,
    BATTERY_EVENT_INPUT_DETACHED = 1U << 1,
    BATTERY_EVENT_INPUT_CHANGED = 1U << 2,
    BATTERY_EVENT_CAPACITY_CHANGED = 1U << 3,
    BATTERY_EVENT_TEMPERATURE = 1U << 4,
    BATTERY_EVENT_PRESENT_CHANGED = 1U << 5,
    BATTERY_EVENT_CHARGE_CHANGED = 1U << 6,
    BATTERY_EVENT_CHARGE_FULL = 1U << 7,
    BATTERY_EVENT_FAULT = 1U << 8,
    BATTERY_EVENT_TEMPERATURE_ALARM = 1U << 9,
    /* Framework lifecycle events are not accepted from device drivers. */
    BATTERY_EVENT_DEVICE_READY = 1U << 10,
    BATTERY_EVENT_DEVICE_REMOVED = 1U << 11,
    BATTERY_EVENT_LIMIT_CHANGED = 1U << 12,
    BATTERY_EVENT_RESUME = 1U << 13,
    BATTERY_EVENT_REFRESH = 1U << 14,
    BATTERY_EVENT_SOURCE_CHANGED = 1U << 15, /* Unclassified provider invalidation. */
};

struct BatteryEventConfig {
    uint32_t eventMergeMs;
    uint32_t eventDebounceMs;
    uint32_t inputRecheckMs;
    uint32_t maxEventDelayMs;
    uint32_t voltageDeltaUv;
    uint32_t currentDeltaUa;
    uint32_t temperatureDeltaDeciC;
    uint32_t remainingDeltaUah;
    uint32_t maxNotifyIntervalMs;
};

/* Sleepable work only. Use the registered context after releasing chip locks. */
int32_t BatteryReportEvent(enum BatteryRole role, void *context, uint32_t events);

#endif
