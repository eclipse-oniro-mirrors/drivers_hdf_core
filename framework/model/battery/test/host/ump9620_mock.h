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

#ifndef BATTERY_TEST_UMP9620_MOCK_H
#define BATTERY_TEST_UMP9620_MOCK_H

#include "ump9620_fgu_platform.h"

/* PMIC offsets are independent of the driver's internal defines. */
enum MockFguReg {
    MOCK_STATUS = 0x0c,
    MOCK_VOLTAGE = 0x20,
    MOCK_POCV = 0x28,
    MOCK_CURRENT = 0x2c,
    MOCK_COUNT_HIGH = 0x68,
    MOCK_COUNT_LOW = 0x6c,
    MOCK_POCI = 0x74,
    MOCK_DISPLAY = 0xa8,
    MOCK_NORMAL = 0xc8,
    MOCK_BUFFER = 0xf0,
};

struct Ump9620FguPlatform {
    uint32_t regs[0x110 / sizeof(uint32_t)];
    int present;
    int openError;
    int calibrationError;
    int beginError;
    int64_t shutdownSeconds;
    unsigned int handles;
    bool locked;
    unsigned int samples;
    unsigned int calibrationReads;
    unsigned int highReads;
    unsigned int tornReads;
    unsigned int failedReg;
    unsigned int writes;
    unsigned int failWrite;
    unsigned int warnings[UMP9620_FGU_WARN_SAMPLE + 1];
};

extern struct Ump9620FguPlatform pmic;
extern uint64_t nowMs;

#define MOCK_REG(offset) pmic.regs[(offset) / sizeof(uint32_t)]
#define MOCK_ZERO_ADC 8192U
#define MOCK_ONE_AMP_ADC 683U
#define MOCK_ONE_AH (MOCK_ONE_AMP_ADC * 7200U)

void MockPmicInit(void);
void MockCounter(uint32_t count);
void MockPmicCheckReleased(void);

#endif
