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

#ifndef HDF_BATTERY_DEVICE_H
#define HDF_BATTERY_DEVICE_H

#include "hdf_base.h"
#include "battery_management.h"
#include "hdf_device_desc.h"

/* One read per registered role and cycle. The framework supplies sampledAtMs
 * and zeroes all outputs. A gauge only fills snapshot. A charger also reports
 * input and feedback, preserving unknown fields and using the cycle timestamp
 * for fresh measurements. Cached measurements must retain their original age. */
struct BatteryDeviceSample {
    uint64_t sampledAtMs;
    struct BatterySnapshot snapshot;
    struct BatteryInput input;
    struct BatteryChargerFeedback feedback;
};

struct BatteryOps {
    /* Called by the shared sampling worker. Set validMask only for fields actually read.
     * Return HDF_SUCCESS for a partial sample or HDF_ERR_NOT_SUPPORT for no data.
     * Charger sensor fields describe the battery, including temperature from its NTC.
     * Use the units in BatterySnapshot. May sleep; do not call registry APIs here. */
    int32_t (*read)(void *context, struct BatteryDeviceSample *sample);
    /* Optional gauge operation. Align the SOC with a confirmed full-charge sample. */
    int32_t (*calibrateFull)(void *context);
    /* Optional, sleepable callbacks under the same locks as read. Suspend
     * errors are logged and resume still runs on wake. Resume may be retried. */
    int32_t (*suspend)(void *context);
    int32_t (*resume)(void *context);
    /* Optional battery temperature in 0.1 C, sampled after read under the
     * same locks. Overrides this role's inline temperature. A failed sensor
     * blocks charging for this cycle but preserves the other measurements. */
    int32_t (*readTemperature)(void *context, int32_t *temperatureDeciC);
    /* Optional deferred initialization under SAMPLE and the role lock.
     * Return HDF_ERR_DEVICE_BUSY for a missing dependency or HDF_ERR_IO for
     * retryable I/O. Other failures stop preparation until re-registration.
     * Without this callback, call BatteryDeviceReady after setup completes. */
    int32_t (*prepare)(void *context);
};

enum BatteryProgrammableLimit {
    BATTERY_LIMIT_PRECHARGE_CURRENT = 1U << 0,
    BATTERY_LIMIT_TERMINATION_CURRENT = 1U << 1,
    BATTERY_LIMIT_RECHARGE_DROP = 1U << 2,
};

#define BATTERY_OPTIONAL_LIMITS \
    (BATTERY_LIMIT_PRECHARGE_CURRENT | BATTERY_LIMIT_TERMINATION_CURRENT | BATTERY_LIMIT_RECHARGE_DROP)

/* Charger callbacks run under SAMPLE and must not call registration APIs.
 * apply stops charging without interrupting the system power path for a
 * disabled plan. For an enabled plan it reports effective charge/input current
 * and voltage within the requested ceilings, plus each requested and supported optional limit.
 * A programmable recharge threshold must be at or below the requested trigger
 * voltage. Leave undeclared limits zero and account for fixed hardware limits
 * when enabling control for the board. A read-only charger may omit apply.
 * The selected product policy specifies its required samples/feedback. */
struct BatteryChargerOps {
    int32_t (*apply)(void *context, const struct BatteryChargePlan *requested, struct BatteryChargePlan *applied);
    uint32_t programmableLimits;
    /* Alternative to apply for a switch-only charger. Declare the hardware
     * ceilings (including worst-case input draw) and report the observed enable. */
    int32_t (*setEnabled)(void *context, bool enable, bool *actualEnable);
    struct BatteryChargerCapabilities capabilities;
    /* Optional veto using the state just acquired by BatteryOps.read under
     * the charger lock. Do not re-read the hardware here. */
    bool (*isChargeHealthy)(void *context);
};

#endif
