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

/* UMP9620 register layout and conversion formulas from sprd_ump96xx_fuel_gauge.c. */
#include "battery_platform.h"
#include "hdf_battery_manager.h"
#include "hdf_log.h"
#include "osal_mem.h"
#include "ump9620_fgu_config.h"
#include "ump9620_fgu_platform.h"

#define HDF_LOG_TAG ump9620_fgu

#define FGU_WORD_MASK 0xffffU
#define FGU_STATUS 0x0c
#define FGU_VOLTAGE 0x20
#define FGU_POCV 0x28
#define FGU_CURRENT 0x2c
#define FGU_CURRENT_BUFFER 0xf0
#define FGU_CURRENT_BUFFER_COUNT 8U
#define FGU_COUNT_HIGH 0x68
#define FGU_COUNT_LOW 0x6c
#define FGU_POCI 0x74 /* Half-scale power-on current in CLBCNT_QMAXL. */
#define FGU_USER_AREA_SET0 0xa0
#define FGU_USER_AREA_STATUS0 0xa8
#define FGU_USER_AREA_SET1 0xc0
#define FGU_USER_AREA_STATUS1 0xc8
#define FGU_USER_CAP_MASK 0x0fffU /* Bits 11:0. */
#define FGU_USER_CAP_INTEGER_MASK 0x00ffU /* Bits 7:0. */
#define FGU_USER_CAP_DECIMAL_SHIFT 8
#define FGU_USER_CAP_DECIMAL_MASK 0x0f00U /* Bits 11:8. */
#define FGU_USER_MODE_MASK 0xf000U /* Bits 15:12. */
#define FGU_USER_MODE_NORMAL (0x5U << 12)
#define FGU_USER_MODE_FIRST_POWER_ON FGU_USER_MODE_MASK
#define FGU_SOC_SAVE_INTERVAL_MS 60000U
#define FGU_INVALID_POCV (1U << 7)
#define FGU_CALIB_MASK 0xff80U /* Bits 15:7. */
#define FGU_CALIB_SHIFT 7
#define FGU_IDEAL_RESISTANCE_UOHM 20000
#define FGU_CURRENT_ZERO_ADC 8192
#define FGU_SAMPLE_HZ 2
#define FGU_MAX_CURRENT_MA 20000 /* Plausibility bound for readings and counter deltas. */
#define FGU_MIN_POCV_UV 3400000
#define FGU_SOC_FULL 1000
#define FGU_BOOT_CALIB_MIN_TEMP_DC 100
#define FGU_BOOT_CALIB_MAX_TEMP_DC 450
#define FGU_BOOT_CALIB_LOW_DENSITY_MARGIN_PM 30
#define FGU_BOOT_CALIB_DEFAULT_MARGIN_PM 150

struct Ump9620Soc {
    int normalPermille;
    int displayPermille;
};

struct Ump9620Fgu {
    struct Ump9620FguPlatform *platform;
    struct Ump9620FguConfig config;
    uint32_t voltageAdcPerVolt;
    uint32_t currentAdcPerAmp;
    int64_t shutdownRtcSeconds;
    int64_t shutdownSeconds;
    bool bootSeedPending;
    bool seeded;
    bool savedSocInvalidated;
    struct Ump9620Soc lastSavedSoc;
    uint64_t nextSaveMs;
    uint32_t lastCount;
    uint64_t lastCountMs;
    int64_t fullCount;
    int64_t remainingCount;
    int64_t normalSeedCount;
    int64_t displaySeedCount;
};

static int64_t Ump9620Clamp(int64_t value, int64_t low, int64_t high)
{
    if (value < low) {
        return low;
    }
    return value > high ? high : value;
}

/* Callers pass an ADC-derived current or a signed 32-bit counter delta. */
static uint64_t Ump9620Magnitude(int64_t value)
{
    return value < 0 ? -value : value;
}

static uint32_t Ump9620DivRoundU32(uint32_t dividend, uint32_t divisor)
{
    return (dividend + divisor / 2) / divisor;
}

static int Ump9620OcvToSoc(const struct Ump9620Fgu *fgu, int64_t voltageUv)
{
    const struct Ump9620FguConfig *config = &fgu->config;
    size_t i;

    if (voltageUv <= config->ocv[0].voltageUv) {
        return 0;
    }
    for (i = 1; i < config->ocvCount; ++i) {
        const struct BatteryOcvPoint *lo = &config->ocv[i - 1];
        const struct BatteryOcvPoint *hi = &config->ocv[i];

        if (voltageUv <= hi->voltageUv) {
            return lo->socPermille + Ump9620FguPlatformDivRoundS64(
                (voltageUv - lo->voltageUv) * (hi->socPermille - lo->socPermille),
                hi->voltageUv - lo->voltageUv);
        }
    }
    return FGU_SOC_FULL;
}

static int Ump9620ReadCalibration(struct Ump9620Fgu *fgu)
{
    uint32_t fuse, cal4200;
    int ret = Ump9620FguPlatformReadCalibration(fgu->platform, &fuse);

    if (ret != 0) {
        return ret;
    }

    cal4200 = ((fuse & FGU_CALIB_MASK) >> FGU_CALIB_SHIFT) + 6963 - 4096 - 256;
    fgu->voltageAdcPerVolt = Ump9620DivRoundU32(cal4200 * 10, 42);
    fgu->currentAdcPerAmp = Ump9620DivRoundU32(fgu->voltageAdcPerVolt * 4 * fgu->config.senseResistanceUohm,
        FGU_IDEAL_RESISTANCE_UOHM);
    if (fgu->currentAdcPerAmp == 0) {
        return HDF_ERR_INVALID_PARAM;
    }

    /* Same count scale as the original ump96xx_fgu_cap2clbcnt, at full capacity. */
    fgu->fullCount =
        Ump9620FguPlatformDivRoundS64((int64_t)fgu->config.fullCapacityMah * 18 * fgu->currentAdcPerAmp * FGU_SAMPLE_HZ, 5);
    return 0;
}

static int Ump9620ReadCount(const struct Ump9620Fgu *fgu, uint32_t *count)
{
    unsigned int before, low, after;
    int attempt, ret;

    for (attempt = 0; attempt < 3; ++attempt) {
        ret = Ump9620FguPlatformRead(fgu->platform, FGU_COUNT_HIGH, &before);
        if (ret != 0) {
            return ret;
        }
        ret = Ump9620FguPlatformRead(fgu->platform, FGU_COUNT_LOW, &low);
        if (ret != 0) {
            return ret;
        }
        ret = Ump9620FguPlatformRead(fgu->platform, FGU_COUNT_HIGH, &after);
        if (ret != 0) {
            return ret;
        }
        if ((before & FGU_WORD_MASK) == (after & FGU_WORD_MASK)) {
            *count = ((after & FGU_WORD_MASK) << 16) | (low & FGU_WORD_MASK);
            return 0;
        }
    }
    return HDF_ERR_DEVICE_BUSY;
}

static int Ump9620VoltageUv(const struct Ump9620Fgu *fgu, uint32_t adc)
{
    return Ump9620DivRoundU32(adc * 1000, fgu->voltageAdcPerVolt) * 1000;
}

static int64_t Ump9620CurrentUa(const struct Ump9620Fgu *fgu, uint32_t adc)
{
    return Ump9620FguPlatformDivRoundS64(((int64_t)adc - FGU_CURRENT_ZERO_ADC) * 1000,
        fgu->currentAdcPerAmp) * 1000;
}

static int Ump9620ReadCurrentAverage(const struct Ump9620Fgu *fgu, int32_t *averageUa)
{
    int64_t sumUa = 0;
    unsigned int adc;
    uint32_t index;

    for (index = 0; index < FGU_CURRENT_BUFFER_COUNT; ++index) {
        int ret = Ump9620FguPlatformRead(fgu->platform, FGU_CURRENT_BUFFER + index * sizeof(uint32_t), &adc);
        int64_t currentUa;
        if (ret != 0) {
            return ret;
        }
        if (adc > FGU_WORD_MASK) {
            return HDF_ERR_OUT_OF_RANGE;
        }
        currentUa = Ump9620CurrentUa(fgu, adc);
        if (Ump9620Magnitude(currentUa) > FGU_MAX_CURRENT_MA * 1000) {
            return HDF_ERR_OUT_OF_RANGE;
        }
        sumUa += currentUa;
    }
    /* The vendor driver truncates the average to whole mA before exporting uA. */
    *averageUa = Ump9620FguPlatformDivS64(sumUa, FGU_CURRENT_BUFFER_COUNT * 1000) * 1000;
    return 0;
}

static int64_t Ump9620CompensatedOcv(const struct Ump9620Fgu *fgu, int voltageUv, int64_t currentUa)
{
    return voltageUv - Ump9620FguPlatformDivS64(currentUa * fgu->config.internalResistanceUohm, 1000000);
}

static int Ump9620DecodeSavedSoc(unsigned int value)
{
    unsigned int decimal = (value & FGU_USER_CAP_DECIMAL_MASK) >> FGU_USER_CAP_DECIMAL_SHIFT;
    unsigned int soc = (value & FGU_USER_CAP_INTEGER_MASK) * 10 + decimal;

    /* This also rejects the raw reset fields 0xfff and 0xa05. */
    if (decimal > 9 || soc > FGU_SOC_FULL) {
        return HDF_DEV_ERR_NODATA;
    }
    return soc;
}

static int Ump9620ReadSavedSoc(const struct Ump9620Fgu *fgu, struct Ump9620Soc *soc)
{
    unsigned int display = 0;
    unsigned int normal = 0;
    int displayRet = Ump9620FguPlatformRead(fgu->platform, FGU_USER_AREA_STATUS0, &display);
    int normalRet = Ump9620FguPlatformRead(fgu->platform, FGU_USER_AREA_STATUS1, &normal);
    int displaySoc = displayRet == 0 ? Ump9620DecodeSavedSoc(display) : displayRet;
    int normalSoc = normalRet == 0 ? Ump9620DecodeSavedSoc(normal) : normalRet;

    HDF_LOGE("SOC USER_AREA status0=0x%{public}04x status1=0x%{public}04x display_pm=%{public}d normal_pm=%{public}d",
        display, normal, displaySoc, normalSoc);
    if ((display & FGU_USER_MODE_MASK) != FGU_USER_MODE_NORMAL || displaySoc < 0) {
        return HDF_DEV_ERR_NODATA;
    }
    soc->displayPermille = displaySoc;
    soc->normalPermille = normalSoc;
    return 0;
}

static unsigned int Ump9620EncodeSoc(int permille)
{
    return ((permille % 10) << FGU_USER_CAP_DECIMAL_SHIFT) | (permille / 10);
}

static int Ump9620SaveSoc(const struct Ump9620Fgu *fgu, const struct Ump9620Soc *soc)
{
    /* Mark the record invalid until both capacity fields have been verified. */
    int ret = Ump9620FguPlatformWriteUserArea(fgu->platform, FGU_USER_AREA_SET0, FGU_USER_MODE_MASK, FGU_USER_MODE_FIRST_POWER_ON);

    if (ret != 0) {
        return ret;
    }
    ret = Ump9620FguPlatformWriteUserArea(fgu->platform, FGU_USER_AREA_SET1, FGU_USER_CAP_MASK, Ump9620EncodeSoc(soc->normalPermille));
    if (ret != 0) {
        return ret;
    }
    ret = Ump9620FguPlatformWriteUserArea(fgu->platform, FGU_USER_AREA_SET0, FGU_USER_CAP_MASK, Ump9620EncodeSoc(soc->displayPermille));
    if (ret != 0) {
        return ret;
    }
    return Ump9620FguPlatformWriteUserArea(fgu->platform, FGU_USER_AREA_SET0, FGU_USER_MODE_MASK, FGU_USER_MODE_NORMAL);
}

static int Ump9620ReadBootOcv(const struct Ump9620Fgu *fgu)
{
    unsigned int status, vAdc, iAdc;
    int voltageUv;
    int64_t currentUa, ocvUv;

    if (Ump9620FguPlatformRead(fgu->platform, FGU_STATUS, &status) != 0 || (status & FGU_INVALID_POCV) ||
        Ump9620FguPlatformRead(fgu->platform, FGU_POCV, &vAdc) != 0 || vAdc > FGU_WORD_MASK ||
        Ump9620FguPlatformRead(fgu->platform, FGU_POCI, &iAdc) != 0 || iAdc > FGU_WORD_MASK / 2) {
        return HDF_DEV_ERR_NODATA;
    }
    voltageUv = Ump9620VoltageUv(fgu, vAdc);
    currentUa = Ump9620CurrentUa(fgu, iAdc << 1);
    ocvUv = Ump9620CompensatedOcv(fgu, voltageUv, currentUa);
    if (voltageUv < FGU_MIN_POCV_UV || voltageUv > UMP9620_FGU_MAX_VOLTAGE_UV ||
        Ump9620Magnitude(currentUa) > FGU_MAX_CURRENT_MA * 1000 ||
        ocvUv < UMP9620_FGU_MIN_VOLTAGE_UV || ocvUv > UMP9620_FGU_MAX_VOLTAGE_UV) {
        return HDF_ERR_OUT_OF_RANGE;
    }
    return (int)ocvUv;
}

static int Ump9620VoltageSoc(const struct Ump9620Fgu *fgu, const struct BatterySnapshot *sample)
{
    int64_t ocvUv = fgu->bootSeedPending ? Ump9620ReadBootOcv(fgu) : HDF_DEV_ERR_NODATA;
    bool bootOcv = ocvUv >= 0;
    int soc;

    if (!bootOcv) {
        ocvUv = Ump9620CompensatedOcv(fgu, sample->voltageUv, sample->currentUa);
        if (ocvUv < UMP9620_FGU_MIN_VOLTAGE_UV || ocvUv > UMP9620_FGU_MAX_VOLTAGE_UV) {
            return HDF_ERR_OUT_OF_RANGE;
        }
    }

    soc = Ump9620OcvToSoc(fgu, ocvUv);
    HDF_LOGE("SOC seed %{public}s voltage=%{public}d uV soc=%{public}d permille",
        bootOcv ? "POCV" : "compensated VBAT", (int)ocvUv, soc);
    return soc;
}

static int Ump9620BootCalibMargin(const struct Ump9620FguConfig *config, uint32_t ocvUv)
{
    size_t i;

    for (i = 0; i < config->bootCalibOcvRangeCount; ++i) {
        const struct Ump9620OcvRange *range = &config->bootCalibOcvRanges[i];

        if (ocvUv > range->lowUv && ocvUv < range->highUv) {
            return FGU_BOOT_CALIB_LOW_DENSITY_MARGIN_PM;
        }
    }
    return FGU_BOOT_CALIB_DEFAULT_MARGIN_PM;
}

static bool Ump9620CalibrateBootSoc(const struct Ump9620Fgu *fgu, const struct BatterySnapshot *sample,
    struct Ump9620Soc *soc)
{
    int ocvUv, ocvSoc, margin, low, high;
    int oldNormal = soc->normalPermille;
    int oldDisplay = soc->displayPermille;

    if (fgu->config.bootCalibMinOffSeconds == 0) {
        return false;
    }
    if (fgu->shutdownSeconds < 0) {
        HDF_LOGE("SOC boot calibration skipped: shutdown_rtc=%{public}lld err=%{public}d",
            (long long)fgu->shutdownRtcSeconds, (int)fgu->shutdownSeconds);
        return false;
    }
    if (fgu->shutdownSeconds < fgu->config.bootCalibMinOffSeconds) {
        HDF_LOGE("SOC boot calibration skipped: off_s=%{public}lld min_s=%{public}u",
            (long long)fgu->shutdownSeconds, fgu->config.bootCalibMinOffSeconds);
        return false;
    }
    if (!(sample->validMask & BATTERY_TEMPERATURE) || sample->temperatureDeciC < FGU_BOOT_CALIB_MIN_TEMP_DC ||
        sample->temperatureDeciC > FGU_BOOT_CALIB_MAX_TEMP_DC) {
        HDF_LOGE("SOC boot calibration skipped: temperature missing or out of range");
        return false;
    }
    // 前面算开机时间时差小于hcs设置的900s 还有温度有效位
    // 再根据FGU_POCV 再根据FGU_POCI 带电池内阻的电压补偿，获取电池实际电压
    ocvUv = Ump9620ReadBootOcv(fgu);
    if (ocvUv < 0) {
        HDF_LOGE("SOC boot calibration skipped: hardware POCV err=%{public}d", ocvUv);
        return false;
    }
    // 推算ocv表，电池实际电压在ocv表中的那个阶段
    ocvSoc = Ump9620OcvToSoc(fgu, ocvUv);
    margin = Ump9620BootCalibMargin(&fgu->config, ocvUv);
    low = Ump9620Clamp(ocvSoc - margin, 0, FGU_SOC_FULL);
    high = Ump9620Clamp(ocvSoc + margin, 0, FGU_SOC_FULL);
    soc->normalPermille = Ump9620Clamp(oldNormal, low, high);
    soc->displayPermille = Ump9620Clamp(oldDisplay, low, high);
    if (soc->normalPermille == oldNormal && soc->displayPermille == oldDisplay) {
        HDF_LOGE("SOC boot calibration within tolerance: off_s=%{public}lld ocv_uv=%{public}d ocv_pm=%{public}d",
            (long long)fgu->shutdownSeconds, ocvUv, ocvSoc);
        return false;
    }
    HDF_LOGE("SOC boot calibrated off_s=%{public}lld ocv_uv=%{public}d ocv_pm=%{public}d normal_pm=%{public}d->%{public}d display_pm=%{public}d->%{public}d",
        (long long)fgu->shutdownSeconds, ocvUv, ocvSoc, oldNormal, soc->normalPermille, oldDisplay, soc->displayPermille);
    return true;
}

// 第一次开机，只跑一次该方法 跑完fgu->bootSeedPending = false fgu->seeded = true;
static int Ump9620SeedSoc(struct Ump9620Fgu *fgu, const struct BatterySnapshot *sample)
{
    struct Ump9620Soc soc;

    if (fgu->bootSeedPending && Ump9620ReadSavedSoc(fgu, &soc) == 0) {
        fgu->lastSavedSoc = soc;
        if (soc.normalPermille < 0) {
            soc.normalPermille = soc.displayPermille;
        }
        // 第一次开机 如果读取状态STATUS0模式为正常解码 算下补偿后的电池容量
        if (Ump9620CalibrateBootSoc(fgu, sample, &soc)) {
            /* Commit the corrected seed on this sample. */
            fgu->nextSaveMs = 0;
        }
        HDF_LOGE("SOC seed USER_AREA normal_pm=%{public}d display_pm=%{public}d",
            soc.normalPermille, soc.displayPermille);
    } else {
        // 开机第一次fgu->bootSeedPending = true 且 Ump9620ReadSavedSoc读取STATUS0模式位，不能正常解码则走这里，也就是完全断电后第一次开机
        // 去FGU_POCV FGU_POCI去读adc测量值，然后根据ocv表查大概电压值换算电池容量
        int voltageSoc = Ump9620VoltageSoc(fgu, sample);

        if (voltageSoc < 0) {
            return voltageSoc;
        }
        soc = (struct Ump9620Soc) {.normalPermille = voltageSoc, .displayPermille = voltageSoc};
    }
    fgu->normalSeedCount = Ump9620FguPlatformDivRoundS64(fgu->fullCount * soc.normalPermille, FGU_SOC_FULL);
    fgu->displaySeedCount = Ump9620FguPlatformDivRoundS64(fgu->fullCount * soc.displayPermille, FGU_SOC_FULL);
    fgu->remainingCount = fgu->normalSeedCount;
    fgu->bootSeedPending = false;
    fgu->seeded = true;
    return 0;
}

static int64_t Ump9620DisplayCount(const struct Ump9620Fgu *fgu)
{
    int64_t count = fgu->remainingCount;

    if (fgu->normalSeedCount == fgu->displaySeedCount) {
        return count;
    }
    if (count == fgu->normalSeedCount) {
        return fgu->displaySeedCount;
    }
    /* Interpolate through the saved pair and the empty/full endpoints.
     * The bounded capacity and ADC scale keep fullCount squared within 64 bits. */
    if (count < fgu->normalSeedCount) {
        return Ump9620FguPlatformDivRoundU64(count * fgu->displaySeedCount, fgu->normalSeedCount);
    }
    return fgu->fullCount - Ump9620FguPlatformDivRoundU64(
        (fgu->fullCount - count) * (fgu->fullCount - fgu->displaySeedCount), fgu->fullCount - fgu->normalSeedCount);
}

static void Ump9620MaybeSaveSoc(struct Ump9620Fgu *fgu, uint64_t now, int64_t displayCount)
{
    struct Ump9620Soc soc;
    int ret;

    if (now < fgu->nextSaveMs) {
        return;
    }
    fgu->nextSaveMs = now + FGU_SOC_SAVE_INTERVAL_MS;
    soc.normalPermille = Ump9620FguPlatformDivRoundU64(fgu->remainingCount * FGU_SOC_FULL, fgu->fullCount);
    soc.displayPermille = Ump9620FguPlatformDivRoundU64(displayCount * FGU_SOC_FULL, fgu->fullCount);
    if (soc.normalPermille == fgu->lastSavedSoc.normalPermille &&
        soc.displayPermille == fgu->lastSavedSoc.displayPermille) {
        return;
    }
    ret = Ump9620SaveSoc(fgu, &soc);
    if (ret != 0) {
        fgu->lastSavedSoc.normalPermille = HDF_DEV_ERR_NODATA;
        Ump9620FguPlatformWarn(UMP9620_FGU_WARN_SAVE_SOC, ret);
        return;
    }
    fgu->lastSavedSoc = soc;
    HDF_LOGI("SOC USER_AREA saved normal_pm=%{public}d display_pm=%{public}d", soc.normalPermille, soc.displayPermille);
}

static int Ump9620UpdateCapacity(struct Ump9620Fgu *fgu, struct BatterySnapshot *sample)
{
    uint32_t count;
    uint64_t now, maxDelta;
    int64_t displayCount;
    int ret = Ump9620ReadCount(fgu, &count);

    if (ret != 0) {
        return ret;
    }
    now = BatteryPlatformNowMs();
    if (!fgu->seeded) {
        // 第一次采样
        fgu->nextSaveMs = now + FGU_SOC_SAVE_INTERVAL_MS;
        ret = Ump9620SeedSoc(fgu, sample);
        if (ret != 0) {
            return ret;
        }
    } else {
        // 库仑计算法 除第一次采样
        /* Modular subtraction handles wrap in either direction. Include two ADC periods of slack. */
        int64_t delta = (int32_t)(count - fgu->lastCount);
        uint64_t elapsedMs = now - fgu->lastCountMs;

        uint64_t periods = elapsedMs / (1000 / FGU_SAMPLE_HZ) + 2;
        uint32_t countsPerPeriod = fgu->currentAdcPerAmp * (FGU_MAX_CURRENT_MA / 1000);

        if (now < fgu->lastCountMs || periods > ((1U << 31) - 1U) / countsPerPeriod) {
            maxDelta = 0;
        } else {
            maxDelta = periods * countsPerPeriod;
        }
        if (maxDelta == 0 || Ump9620Magnitude(delta) > maxDelta) {
            /* Keep the last estimate, discard the unknown interval and rebase the count. */
            fgu->lastCount = count;
            fgu->lastCountMs = now;
            HDF_LOGW("FGU counter discontinuity, discarded interval");
            return HDF_ERR_OUT_OF_RANGE;
        }
        fgu->remainingCount = Ump9620Clamp(fgu->remainingCount + delta, 0, fgu->fullCount);
        if (delta != 0 && (fgu->remainingCount == 0 || fgu->remainingCount == fgu->fullCount)) {
            fgu->normalSeedCount = fgu->remainingCount;
            fgu->displaySeedCount = fgu->remainingCount;
        }
    }
    fgu->lastCount = count;
    fgu->lastCountMs = now;
    displayCount = Ump9620DisplayCount(fgu);
    Ump9620MaybeSaveSoc(fgu, now, displayCount);
    sample->capacityPercent = Ump9620FguPlatformDivRoundU64(displayCount * 100, fgu->fullCount);
    sample->remainingCapacityUah = Ump9620FguPlatformDivRoundU64(
        fgu->remainingCount * sample->fullCapacityUah, fgu->fullCount);
    sample->validMask |= BATTERY_CAPACITY | BATTERY_REMAINING_CAPACITY;
    return 0;
}

static void Ump9620BatteryAbsent(struct Ump9620Fgu *fgu)
{
    uint64_t now = BatteryPlatformNowMs();
    int ret;

    if (fgu->seeded || fgu->bootSeedPending) {
        fgu->nextSaveMs = now;
    }
    fgu->seeded = false;
    fgu->bootSeedPending = false;
    fgu->lastSavedSoc.normalPermille = HDF_DEV_ERR_NODATA;
    if (fgu->savedSocInvalidated || now < fgu->nextSaveMs) {
        return;
    }
    fgu->nextSaveMs = now + FGU_SOC_SAVE_INTERVAL_MS;
    ret = Ump9620FguPlatformWriteUserArea(fgu->platform, FGU_USER_AREA_SET0, FGU_USER_MODE_MASK, FGU_USER_MODE_FIRST_POWER_ON);
    if (ret != 0) {
        Ump9620FguPlatformWarn(UMP9620_FGU_WARN_INVALIDATE_SOC, ret);
        return;
    }
    fgu->savedSocInvalidated = true;
}

static int Ump9620FguSample(struct Ump9620Fgu *fgu, struct BatterySnapshot *sample)
{
    unsigned int vAdc, iAdc;
    int64_t currentUa;
    int present = Ump9620FguPlatformBatteryPresent(fgu->platform);
    int ret;

    if (present < 0) {
        return present;
    }
    sample->validMask = BATTERY_PRESENT;
    sample->present = !!present;
    /* The board has no battery NTC in this overlay. Report the configured
     * constant instead of pretending the reading is missing: the charge
     * controller refuses to act without a temperature. */
    if (fgu->config.hasConstantTemperature) {
        sample->temperatureDeciC = fgu->config.constantTemperatureDeciC;
        sample->validMask |= BATTERY_TEMPERATURE;
    }
    if (!present) {
        Ump9620BatteryAbsent(fgu);
        return 0;
    }
    fgu->savedSocInvalidated = false;
    ret = Ump9620FguPlatformRead(fgu->platform, FGU_VOLTAGE, &vAdc);
    if (ret != 0) {
        return ret;
    }
    ret = Ump9620FguPlatformRead(fgu->platform, FGU_CURRENT, &iAdc);
    if (ret != 0) {
        return ret;
    }
    if (vAdc > FGU_WORD_MASK || iAdc > FGU_WORD_MASK) {
        return HDF_ERR_OUT_OF_RANGE;
    }
    sample->voltageUv = Ump9620VoltageUv(fgu, vAdc);
    currentUa = Ump9620CurrentUa(fgu, iAdc);
    if (sample->voltageUv < UMP9620_FGU_MIN_VOLTAGE_UV || sample->voltageUv > UMP9620_FGU_MAX_VOLTAGE_UV ||
        Ump9620Magnitude(currentUa) > FGU_MAX_CURRENT_MA * 1000) {
        return HDF_ERR_OUT_OF_RANGE;
    }
    sample->currentUa = currentUa;
    sample->validMask |= BATTERY_VOLTAGE | BATTERY_CURRENT;
    sample->fullCapacityUah = fgu->config.fullCapacityMah * 1000;
    sample->validMask |= BATTERY_FULL_CAPACITY;
    if (fgu->config.technology != NULL) {
        memcpy(sample->technology, fgu->config.technology, strlen(fgu->config.technology) + 1);
        sample->validMask |= BATTERY_TECHNOLOGY;
    }
    if (Ump9620ReadCurrentAverage(fgu, &sample->currentAverageUa) == 0) {
        sample->validMask |= BATTERY_CURRENT_AVERAGE;
    }
    /* An unavailable SOC does not invalidate the measurements. */
    ret = Ump9620UpdateCapacity(fgu, sample);
    if (ret != 0) {
        Ump9620FguPlatformWarn(UMP9620_FGU_WARN_SOC_UNAVAILABLE, ret);
    }
    return 0;
}

static int32_t Ump9620FguPrepare(void *context)
{
    struct Ump9620Fgu *fgu = context;
    bool firstSample;
    int ret;

    if (fgu->fullCount == 0) {
        ret = Ump9620ReadCalibration(fgu);
        if (ret != 0) {
            Ump9620FguPlatformWarn(UMP9620_FGU_WARN_CALIBRATION, ret);
            return ret;
        }
    }
    ret = Ump9620FguPlatformBeginSample(fgu->platform, &firstSample);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    Ump9620FguPlatformEndSample(fgu->platform);
    if (firstSample) {
        HDF_LOGI("UMP9620 FGU ready capacity=%{public}u mAh", fgu->config.fullCapacityMah);
    }
    return HDF_SUCCESS;
}

static int32_t Ump9620FguRead(void *context, struct BatteryDeviceSample *result)
{
    struct Ump9620Fgu *fgu = context;
    struct BatterySnapshot sample = {0};
    bool firstSample;
    int ret;

    if (fgu->bootSeedPending && fgu->config.bootCalibMinOffSeconds != 0) {
        fgu->shutdownSeconds = Ump9620FguPlatformShutdownSeconds(&fgu->shutdownRtcSeconds);
    }
    ret = Ump9620FguPlatformBeginSample(fgu->platform, &firstSample);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    ret = Ump9620FguSample(fgu, &sample);
    Ump9620FguPlatformEndSample(fgu->platform);
    if (ret != 0) {
        Ump9620FguPlatformWarn(UMP9620_FGU_WARN_SAMPLE, ret);
        return HDF_ERR_IO;
    }
    result->snapshot = sample;
    return HDF_SUCCESS;
}

static int32_t Ump9620FguCalibrateFull(void *context)
{
    struct Ump9620Fgu *fgu = context;
    bool firstSample;
    int32_t ret;

    if (!fgu->seeded) {
        return HDF_ERR_DEVICE_BUSY;
    }
    ret = Ump9620FguPlatformBeginSample(fgu->platform, &firstSample);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (Ump9620FguPlatformBatteryPresent(fgu->platform) <= 0) {
        Ump9620FguPlatformEndSample(fgu->platform);
        return HDF_ERR_IO;
    }

    /* lastCount is the hardware count captured by this cycle's gauge read. */
    fgu->remainingCount = fgu->fullCount;
    fgu->normalSeedCount = fgu->fullCount;
    fgu->displaySeedCount = fgu->fullCount;
    fgu->nextSaveMs = 0;
    Ump9620MaybeSaveSoc(fgu, BatteryPlatformNowMs(), fgu->fullCount);
    Ump9620FguPlatformEndSample(fgu->platform);
    HDF_LOGE("SOC calibrated full user_area_saved=%{public}u",
        (unsigned)(fgu->lastSavedSoc.normalPermille == FGU_SOC_FULL && fgu->lastSavedSoc.displayPermille == FGU_SOC_FULL));
    return HDF_SUCCESS;
}

static const struct BatteryOps g_ump9620FguOps = {
    .prepare = Ump9620FguPrepare,
    .read = Ump9620FguRead,
    .calibrateFull = Ump9620FguCalibrateFull,
};

static void Ump9620FguFree(struct Ump9620Fgu *fgu)
{
    Ump9620FguPlatformClose(fgu->platform);
    OsalMemFree(fgu);
}

/* The device node identifies the driver. All measurements use the shared
 * hdf_battery snapshot, so this endpoint must not start another PMIC read. */
static int32_t Ump9620FguDispatch(struct HdfDeviceIoClient *client, int cmd,
    struct HdfSBuf *data, struct HdfSBuf *reply)
{
    (void)client;
    (void)cmd;
    (void)data;
    (void)reply;
    return HDF_ERR_NOT_SUPPORT;
}

static int32_t Ump9620FguBind(struct HdfDeviceObject *device)
{
    static struct IDeviceIoService service = {.Dispatch = Ump9620FguDispatch};
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    device->service = &service;
    return HDF_SUCCESS;
}

static int32_t Ump9620FguInit(struct HdfDeviceObject *device)
{
    struct Ump9620FguConfig config;
    struct Ump9620Fgu *fgu;
    int32_t ret;

    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryParseUmp9620Config(device->property, &config);
    if (ret != HDF_SUCCESS) {
        return ret;
    }
    if (!config.device.enableSampling) {
        HDF_LOGI("%{public}s fuel gauge sampling disabled", config.device.chipName);
        return HDF_SUCCESS;
    }
    fgu = OsalMemCalloc(sizeof(*fgu));
    if (fgu == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    fgu->config = config;
    fgu->bootSeedPending = true;
    fgu->lastSavedSoc.normalPermille = HDF_DEV_ERR_NODATA;
    ret = Ump9620FguPlatformOpen(&fgu->platform);
    if (ret != HDF_SUCCESS) {
        Ump9620FguFree(fgu);
        return ret;
    }
    /* Only the slot owner may prepare and enable the gauge. */
    ret = BatteryRegister(BATTERY_GAUGE, device->property, &g_ump9620FguOps, fgu);
    if (ret != HDF_SUCCESS) {
        Ump9620FguFree(fgu);
        return ret;
    }

    device->priv = fgu;
    HDF_LOGI("%{public}s registered as battery gauge", config.device.chipName);
    return HDF_SUCCESS;
}

static void Ump9620FguRelease(struct HdfDeviceObject *device)
{
    struct Ump9620Fgu *fgu;

    if (device == NULL) {
        return;
    }
    device->service = NULL;
    if (device->priv == NULL) {
        return;
    }
    fgu = device->priv;
    BatteryUnregister(BATTERY_GAUGE, fgu);
    device->priv = NULL;
    Ump9620FguFree(fgu);
}

static struct HdfDriverEntry g_ump9620FguEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_BATTERY_UMP9620_FGU",
    .Bind = Ump9620FguBind,
    .Init = Ump9620FguInit,
    .Release = Ump9620FguRelease,
};
HDF_INIT(g_ump9620FguEntry);
