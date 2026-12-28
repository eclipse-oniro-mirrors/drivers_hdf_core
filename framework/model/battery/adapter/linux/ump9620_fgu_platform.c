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

#include <linux/alarmtimer.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/kstrtox.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/printk.h>
#include <linux/regmap.h>
#include <linux/rtc.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>

#include "hdf_log.h"
#include "osal_mem.h"
#include "ump9620_fgu_platform.h"

#define HDF_LOG_TAG ump9620_fgu_platform

#define FGU_COMPATIBLE "sprd,ump9620-fgu"
#define FGU_BASE 0x800
#define FGU_INT_EN 0x10
#define FGU_INT_MASK GENMASK(9, 0)
#define FGU_MODULE_EN 0x2008
#define FGU_CLOCK_EN 0x2010
#define FGU_MODULE_BIT BIT(7)
#define FGU_RTC_BIT BIT(6)
#define FGU_USER_AREA_CLEAR_OFFSET 0x04
#define FGU_USER_AREA_STATUS_OFFSET 0x08
#define FGU_USER_UPDATE_MIN_US 200
#define FGU_USER_UPDATE_MAX_US 210
#define FGU_MIN_RTC_SECONDS 1621355101LL /* Same minimum epoch as the vendor FGU. */

struct Ump9620FguPlatform {
    struct device_node *node;
    struct device_node *parent;
    struct device *pmic;
    struct regmap *map;
    struct gpio_desc *batteryDetect;
    bool ownsModuleBit;
    bool ownsClockBit;
};

static int Ump9620FguGetResources(struct Ump9620FguPlatform *platform)
{
    struct device_node *other;
    const char *status;
    uint32_t base;

    platform->node = of_find_compatible_node(NULL, NULL, FGU_COMPATIBLE);
    if (platform->node == NULL) {
        return -ENODEV;
    }
    other = of_find_compatible_node(of_node_get(platform->node), NULL, FGU_COMPATIBLE);
    if (other != NULL) {
        of_node_put(other);
        return -EINVAL;
    }
    /* The disabled Linux FGU node supplies resources for the HDF gauge. */
    if (of_property_read_string(platform->node, "status", &status) != 0 || strcmp(status, "disabled") != 0) {
        HDF_LOGE("disable the Linux UMP9620 FGU node before using HDF");
        return -EBUSY;
    }
    if (of_property_read_u32(platform->node, "reg", &base) != 0 || base != FGU_BASE) {
        return -EINVAL;
    }
    platform->parent = of_get_parent(platform->node);
    if (platform->parent == NULL || !of_device_is_compatible(platform->parent, "sprd,ump9620") ||
        !of_device_is_available(platform->parent)) {
        return -ENODEV;
    }
    return 0;
}

int32_t Ump9620FguPlatformOpen(struct Ump9620FguPlatform **out)
{
    struct Ump9620FguPlatform *platform;
    int ret;

    platform = OsalMemCalloc(sizeof(*platform));
    if (platform == NULL) {
        HDF_LOGE("UMP9620 FGU resource setup failed: %{public}d", -ENOMEM);
        return HDF_ERR_MALLOC_FAIL;
    }
    ret = Ump9620FguGetResources(platform);
    if (ret != 0) {
        HDF_LOGE("UMP9620 FGU resource setup failed: %{public}d", ret);
        Ump9620FguPlatformClose(platform);
        return ret == -EBUSY ? HDF_ERR_DEVICE_BUSY : HDF_ERR_INVALID_OBJECT;
    }
    *out = platform;
    return HDF_SUCCESS;
}

static int32_t Ump9620ResourceError(int error)
{
    switch (error) {
        case -EPROBE_DEFER:
        case -EAGAIN:
        case -EBUSY:
            return HDF_ERR_DEVICE_BUSY;
        case -ENOENT:
        case -EINVAL:
            return HDF_ERR_INVALID_PARAM;
        default:
            return HDF_ERR_IO;
    }
}

int Ump9620FguPlatformReadCalibration(struct Ump9620FguPlatform *platform, uint32_t *fuse)
{
    struct nvmem_cell *cell;
    uint8_t *bytes;
    size_t size;

    if (platform->pmic == NULL) {
        platform->pmic = bus_find_device_by_of_node(&spi_bus_type, platform->parent);
        if (platform->pmic == NULL) {
            return HDF_ERR_DEVICE_BUSY;
        }
    }
    cell = of_nvmem_cell_get(platform->node, "fgu_calib");
    if (IS_ERR(cell)) {
        return Ump9620ResourceError(PTR_ERR(cell));
    }
    bytes = nvmem_cell_read(cell, &size);
    nvmem_cell_put(cell);
    if (IS_ERR(bytes)) {
        return Ump9620ResourceError(PTR_ERR(bytes));
    }
    if (size < 2) {
        kfree(bytes);
        return HDF_ERR_INVALID_PARAM;
    }
    *fuse = bytes[0] | ((uint32_t)bytes[1] << 8);
    kfree(bytes);
    return 0;
}

static int Ump9620ReadShutdownRtc(int64_t *seconds)
{
    static const char key[] = "charge.shutdown_rtc_time=";
    static const char spaces[] = " \t\n\r";
    struct device_node *chosen = of_find_node_by_path("/chosen");
    const char *arg;
    int ret;

    if (chosen == NULL) {
        return -ENODATA;
    }
    ret = of_property_read_string(chosen, "bootargs", &arg);
    if (ret == 0) {
        ret = -ENODATA;
        for (arg += strspn(arg, spaces); *arg != '\0'; arg += strspn(arg, spaces)) {
            size_t len = strcspn(arg, spaces);

            if (len >= sizeof(key) - 1 && strncmp(arg, key, sizeof(key) - 1) == 0) {
                char value[24];
                const char *start = arg + sizeof(key) - 1;
                size_t valueLen = len - (sizeof(key) - 1);

                if (valueLen == 0 || valueLen >= sizeof(value)) {
                    ret = -EINVAL;
                    break;
                }
                memcpy(value, start, valueLen);
                value[valueLen] = '\0';
                ret = kstrtoll(value, 10, seconds);
                break;
            }
            arg += len;
        }
    }
    of_node_put(chosen);
    return ret;
}

int64_t Ump9620FguPlatformShutdownSeconds(int64_t *shutdownRtcSeconds)
{
    struct rtc_device *rtc;
    struct rtc_time tm;
    int64_t now;
    int ret;

    *shutdownRtcSeconds = 0;
    ret = Ump9620ReadShutdownRtc(shutdownRtcSeconds);
    if (ret != 0) {
        return ret;
    }
    if (*shutdownRtcSeconds < FGU_MIN_RTC_SECONDS) {
        return -EINVAL;
    }
    if (!IS_REACHABLE(CONFIG_RTC_CLASS)) {
        return -EOPNOTSUPP;
    }
    rtc = alarmtimer_get_rtcdev();
    if (rtc == NULL) {
        return -ENODEV;
    }
    ret = rtc_read_time(rtc, &tm);
    if (ret != 0) {
        return ret;
    }
    now = rtc_tm_to_time64(&tm);
    if (now < *shutdownRtcSeconds) {
        return -ERANGE;
    }
    return now - *shutdownRtcSeconds;
}

static void Ump9620FguDisable(struct Ump9620FguPlatform *platform, struct regmap *map)
{
    if (platform->ownsClockBit && regmap_update_bits(map, FGU_CLOCK_EN, FGU_RTC_BIT, 0) != 0) {
        HDF_LOGE("failed to release FGU RTC clock");
    }
    if (platform->ownsModuleBit && regmap_update_bits(map, FGU_MODULE_EN, FGU_MODULE_BIT, 0) != 0) {
        HDF_LOGE("failed to release FGU module enable");
    }
    platform->ownsClockBit = false;
    platform->ownsModuleBit = false;
}

static int Ump9620FguEnable(struct Ump9620FguPlatform *platform, struct regmap *map)
{
    bool moduleChanged, clockChanged;
    int ret = regmap_update_bits_check(map, FGU_MODULE_EN, FGU_MODULE_BIT, FGU_MODULE_BIT, &moduleChanged);

    if (ret != 0) {
        return ret;
    }
    platform->ownsModuleBit = moduleChanged;
    ret = regmap_update_bits_check(map, FGU_CLOCK_EN, FGU_RTC_BIT, FGU_RTC_BIT, &clockChanged);
    if (ret == 0) {
        platform->ownsClockBit = clockChanged;
        /* The HDF manager polls. Mask interrupt sources inherited from firmware. */
        ret = regmap_update_bits(map, FGU_BASE + FGU_INT_EN, FGU_INT_MASK, 0);
    }
    if (ret != 0) {
        Ump9620FguDisable(platform, map);
    }
    return ret;
}

int32_t Ump9620FguPlatformBeginSample(struct Ump9620FguPlatform *platform, bool *firstSample)
{
    struct regmap *map;
    int ret;

    if (platform->batteryDetect == NULL) {
        struct gpio_desc *detect = fwnode_gpiod_get_index(of_fwnode_handle(platform->node), "bat-detect", 0,
            GPIOD_IN, "ump9620-fgu");
        if (IS_ERR(detect)) {
            pr_warn_ratelimited("ump9620_fgu: battery-detect unavailable (%ld)\n", PTR_ERR(detect));
            return Ump9620ResourceError(PTR_ERR(detect));
        }
        platform->batteryDetect = detect;
    }
    if (!device_trylock(platform->pmic)) {
        return HDF_ERR_DEVICE_BUSY;
    }
    map = dev_get_regmap(platform->pmic, NULL);
    if (map == NULL || platform->pmic->driver == NULL || (platform->map != NULL && map != platform->map)) {
        ret = -ENODEV;
        goto fail;
    }
    *firstSample = platform->map == NULL;
    if (*firstSample) {
        ret = Ump9620FguEnable(platform, map);
        if (ret != 0) {
            goto fail;
        }
        platform->map = map;
    }
    return HDF_SUCCESS;

fail:
    device_unlock(platform->pmic);
    pr_warn_ratelimited("ump9620_fgu: PMIC access failed (%d)\n", ret);
    return HDF_ERR_IO;
}

void Ump9620FguPlatformEndSample(struct Ump9620FguPlatform *platform)
{
    device_unlock(platform->pmic);
}

int Ump9620FguPlatformBatteryPresent(const struct Ump9620FguPlatform *platform)
{
    return gpiod_get_value_cansleep(platform->batteryDetect);
}

int Ump9620FguPlatformRead(const struct Ump9620FguPlatform *platform, uint32_t reg, uint32_t *value)
{
    return regmap_read(platform->map, FGU_BASE + reg, value);
}

int Ump9620FguPlatformWriteUserArea(const struct Ump9620FguPlatform *platform, uint32_t setReg, uint32_t mask,
    uint32_t value)
{
    unsigned int clearReg = setReg + FGU_USER_AREA_CLEAR_OFFSET;
    unsigned int statusReg = setReg + FGU_USER_AREA_STATUS_OFFSET;
    unsigned int readback;
    int clearRet;
    int ret = regmap_write_bits(platform->map, FGU_BASE + clearReg, mask, mask);

    if (ret != 0) {
        pr_warn_ratelimited("ump9620_fgu: USER_AREA assert CLEAR reg=0x%x mask=0x%x err=%d\n",
            FGU_BASE + clearReg, mask, ret);
        return ret;
    }
    usleep_range(FGU_USER_UPDATE_MIN_US, FGU_USER_UPDATE_MAX_US);
    ret = regmap_write_bits(platform->map, FGU_BASE + setReg, mask, value);
    usleep_range(FGU_USER_UPDATE_MIN_US, FGU_USER_UPDATE_MAX_US);
    /* Release the CLEAR strobe even if the SET operation failed. */
    clearRet = regmap_write_bits(platform->map, FGU_BASE + clearReg, mask, 0);
    if (ret != 0) {
        pr_warn_ratelimited("ump9620_fgu: USER_AREA write SET reg=0x%x mask=0x%x value=0x%x err=%d\n",
            FGU_BASE + setReg, mask, value, ret);
    }
    if (clearRet != 0) {
        pr_warn_ratelimited("ump9620_fgu: USER_AREA release CLEAR reg=0x%x mask=0x%x err=%d\n",
            FGU_BASE + clearReg, mask, clearRet);
    }
    if (ret != 0 || clearRet != 0) {
        return ret != 0 ? ret : clearRet;
    }
    usleep_range(FGU_USER_UPDATE_MIN_US, FGU_USER_UPDATE_MAX_US);
    ret = regmap_read(platform->map, FGU_BASE + statusReg, &readback);
    if (ret != 0) {
        pr_warn_ratelimited("ump9620_fgu: USER_AREA read STATUS reg=0x%x err=%d\n", FGU_BASE + statusReg, ret);
        return ret;
    }
    if ((readback & mask) != value) {
        pr_warn_ratelimited("ump9620_fgu: USER_AREA verify reg=0x%x mask=0x%x expected=0x%x actual=0x%x\n",
            FGU_BASE + statusReg, mask, value, readback);
        return -EIO;
    }
    return 0;
}

void Ump9620FguPlatformClose(struct Ump9620FguPlatform *platform)
{
    if (platform == NULL) {
        return;
    }
    if (platform->map != NULL) {
        device_lock(platform->pmic);
        if (platform->pmic->driver != NULL && dev_get_regmap(platform->pmic, NULL) == platform->map) {
            Ump9620FguDisable(platform, platform->map);
        }
        device_unlock(platform->pmic);
    }
    if (platform->batteryDetect != NULL) {
        gpiod_put(platform->batteryDetect);
    }
    put_device(platform->pmic);
    of_node_put(platform->parent);
    of_node_put(platform->node);
    OsalMemFree(platform);
}

int64_t Ump9620FguPlatformDivS64(int64_t dividend, int32_t divisor)
{
    return div_s64(dividend, divisor);
}

int64_t Ump9620FguPlatformDivRoundS64(int64_t dividend, int32_t divisor)
{
    return DIV_S64_ROUND_CLOSEST(dividend, divisor);
}

uint64_t Ump9620FguPlatformDivRoundU64(uint64_t dividend, uint64_t divisor)
{
    return DIV64_U64_ROUND_CLOSEST(dividend, divisor);
}

void Ump9620FguPlatformWarn(enum Ump9620FguWarning warning, int error)
{
    switch (warning) {
        case UMP9620_FGU_WARN_SAVE_SOC:
            pr_warn_ratelimited("ump9620_fgu: SOC USER_AREA save failed (%d)\n", error);
            break;
        case UMP9620_FGU_WARN_INVALIDATE_SOC:
            pr_warn_ratelimited("ump9620_fgu: SOC USER_AREA invalidation failed (%d)\n", error);
            break;
        case UMP9620_FGU_WARN_SOC_UNAVAILABLE:
            pr_warn_ratelimited("ump9620_fgu: SOC unavailable (%d)\n", error);
            break;
        case UMP9620_FGU_WARN_CALIBRATION:
            pr_warn_ratelimited("ump9620_fgu: PMIC or eFuse unavailable (%d)\n", error);
            break;
        case UMP9620_FGU_WARN_SAMPLE:
            pr_warn_ratelimited("ump9620_fgu: sampling failed (%d)\n", error);
            break;
    }
}

MODULE_DESCRIPTION("UMP9620 HDF fuel gauge");
MODULE_LICENSE("GPL v2");
