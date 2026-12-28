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

#ifndef UMP9620_FGU_PLATFORM_H
#define UMP9620_FGU_PLATFORM_H

#include "hdf_base.h"

struct Ump9620FguPlatform;

enum Ump9620FguWarning {
    UMP9620_FGU_WARN_SAVE_SOC,
    UMP9620_FGU_WARN_INVALIDATE_SOC,
    UMP9620_FGU_WARN_SOC_UNAVAILABLE,
    UMP9620_FGU_WARN_CALIBRATION,
    UMP9620_FGU_WARN_SAMPLE,
};

int32_t Ump9620FguPlatformOpen(struct Ump9620FguPlatform **platform);
void Ump9620FguPlatformClose(struct Ump9620FguPlatform *platform);
int Ump9620FguPlatformReadCalibration(struct Ump9620FguPlatform *platform, uint32_t *fuse);
/* Read before taking the PMIC device lock. Returns elapsed seconds or a negative errno. */
int64_t Ump9620FguPlatformShutdownSeconds(int64_t *shutdownRtcSeconds);

/* A successful BeginSample holds the PMIC device lock until EndSample. */
int32_t Ump9620FguPlatformBeginSample(struct Ump9620FguPlatform *platform, bool *firstSample);
void Ump9620FguPlatformEndSample(struct Ump9620FguPlatform *platform);
int Ump9620FguPlatformBatteryPresent(const struct Ump9620FguPlatform *platform);
int Ump9620FguPlatformRead(const struct Ump9620FguPlatform *platform, uint32_t reg, uint32_t *value);
int Ump9620FguPlatformWriteUserArea(const struct Ump9620FguPlatform *platform, uint32_t setReg, uint32_t mask,
    uint32_t value);

int64_t Ump9620FguPlatformDivS64(int64_t dividend, int32_t divisor);
int64_t Ump9620FguPlatformDivRoundS64(int64_t dividend, int32_t divisor);
uint64_t Ump9620FguPlatformDivRoundU64(uint64_t dividend, uint64_t divisor);
void Ump9620FguPlatformWarn(enum Ump9620FguWarning warning, int error);

#endif
