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

/* In-memory PMIC, RTC and NVMEM. Driver code runs unchanged on the host. */
#include <assert.h>
#include "ump9620_mock.h"

struct Ump9620FguPlatform pmic;

void MockCounter(uint32_t count)
{
    MOCK_REG(MOCK_COUNT_HIGH) = count >> 16;
    MOCK_REG(MOCK_COUNT_LOW) = count & 0xffff;
}

void MockPmicInit(void)
{
    pmic = (struct Ump9620FguPlatform){.present = 1};
    MOCK_REG(MOCK_DISPLAY) = 0xffff;
    MOCK_REG(MOCK_NORMAL) = 0xffff;
    MOCK_REG(MOCK_VOLTAGE) = 2660; /* 3.800 V */
    MOCK_REG(MOCK_POCV) = 2814; /* 4.020 V, 65% on the Wukong100 curve */
    MOCK_REG(MOCK_POCI) = MOCK_ZERO_ADC / 2;
    MOCK_REG(MOCK_CURRENT) = MOCK_ZERO_ADC;
    for (int i = 0; i < 8; ++i) {
        MOCK_REG(MOCK_BUFFER + 4 * i) = MOCK_ZERO_ADC;
    }
}

void MockPmicCheckReleased(void)
{
    assert(pmic.handles == 0 && !pmic.locked);
}

int32_t Ump9620FguPlatformOpen(struct Ump9620FguPlatform **platform)
{
    if (pmic.openError) {
        return pmic.openError;
    }
    ++pmic.handles;
    *platform = &pmic;
    return HDF_SUCCESS;
}

void Ump9620FguPlatformClose(struct Ump9620FguPlatform *platform)
{
    if (platform != NULL) {
        assert(platform == &pmic && pmic.handles && !pmic.locked);
        --pmic.handles;
    }
}

int Ump9620FguPlatformReadCalibration(struct Ump9620FguPlatform *platform, uint32_t *fuse)
{
    assert(platform == &pmic && pmic.handles && !pmic.locked);
    ++pmic.calibrationReads;
    /* Calibration code 329 gives 700 ADC/V and 683 ADC/A with 4879 uOhm. */
    *fuse = 329U << 7;
    return pmic.calibrationError;
}

int64_t Ump9620FguPlatformShutdownSeconds(int64_t *rtc)
{
    assert(!pmic.locked);
    *rtc = 1700000000;
    return pmic.shutdownSeconds;
}

int32_t Ump9620FguPlatformBeginSample(struct Ump9620FguPlatform *platform, bool *firstSample)
{
    assert(platform == &pmic && pmic.handles && !pmic.locked);
    if (pmic.beginError) {
        return pmic.beginError;
    }
    pmic.locked = true;
    *firstSample = pmic.samples++ == 0;
    return HDF_SUCCESS;
}

void Ump9620FguPlatformEndSample(struct Ump9620FguPlatform *platform)
{
    assert(platform == &pmic && pmic.locked);
    pmic.locked = false;
}

int Ump9620FguPlatformBatteryPresent(const struct Ump9620FguPlatform *platform)
{
    assert(platform == &pmic && pmic.locked);
    return pmic.present;
}

int Ump9620FguPlatformRead(const struct Ump9620FguPlatform *platform, uint32_t reg, uint32_t *value)
{
    assert(platform == &pmic && pmic.locked);
    assert(reg % 4 == 0 && reg < sizeof(pmic.regs));
    if (reg == pmic.failedReg) {
        return HDF_ERR_IO;
    }
    *value = MOCK_REG(reg);
    if (reg == MOCK_COUNT_HIGH) {
        ++pmic.highReads;
        /* A carry between the two high-word reads invalidates the pair. */
        if (pmic.tornReads && (pmic.highReads % 2 == 0)) {
            --pmic.tornReads;
            *value ^= 1U;
        }
    }
    return HDF_SUCCESS;
}

int Ump9620FguPlatformWriteUserArea(const struct Ump9620FguPlatform *platform, uint32_t reg,
    uint32_t mask, uint32_t value)
{
    assert(platform == &pmic && pmic.locked);
    assert(reg == 0xa0 || reg == 0xc0);
    assert((value & ~mask) == 0);
    if (++pmic.writes == pmic.failWrite) {
        return HDF_ERR_IO;
    }
    uint32_t *status = &MOCK_REG(reg + 8);
    *status = (*status & ~mask) | value;
    return HDF_SUCCESS;
}

void Ump9620FguPlatformWarn(enum Ump9620FguWarning warning, int error)
{
    assert((unsigned)warning <= UMP9620_FGU_WARN_SAMPLE && error != 0);
    ++pmic.warnings[warning];
}

int64_t Ump9620FguPlatformDivS64(int64_t dividend, int32_t divisor)
{
    assert(divisor > 0);
    return dividend / divisor;
}

int64_t Ump9620FguPlatformDivRoundS64(int64_t dividend, int32_t divisor)
{
    assert(divisor > 0);
    return (dividend + (dividend < 0 ? -divisor / 2 : divisor / 2)) / divisor;
}

uint64_t Ump9620FguPlatformDivRoundU64(uint64_t dividend, uint64_t divisor)
{
    assert(divisor > 0);
    return (dividend + divisor / 2) / divisor;
}
