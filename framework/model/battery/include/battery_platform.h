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

#ifndef BATTERY_PLATFORM_H
#define BATTERY_PLATFORM_H

#include "hdf_base.h"

/* Internal OS boundary. Per-device locks serialize callbacks with unregister.
 * SAMPLE may nest device/SNAPSHOT locks; never acquire SAMPLE from a callback.
 * SERVICE protects service/observer teardown and is taken outside SAMPLE. */
enum BatteryPlatformLock {
    BATTERY_LOCK_SAMPLE = 0,
    BATTERY_LOCK_SNAPSHOT,
    BATTERY_LOCK_SERVICE,
    BATTERY_LOCK_GAUGE,
    BATTERY_LOCK_CHARGER,
};

void BatteryPlatformLock(enum BatteryPlatformLock lock);
void BatteryPlatformUnlock(enum BatteryPlatformLock lock);
/* Pin under SERVICE. Drain only after detaching the callback and releasing SERVICE. */
void BatteryPlatformObserverEnter(void);
void BatteryPlatformObserverLeave(void);
void BatteryPlatformObserverDrain(void);
uint64_t BatteryPlatformNowMs(void);
void BatteryPlatformQueueSample(uint32_t delayMs);
int32_t BatteryPlatformRegisterPm(void);
void BatteryPlatformUnregisterPm(void);

#endif
