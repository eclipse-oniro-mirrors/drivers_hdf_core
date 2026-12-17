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

/* UNISOC P7885: UMP962x regmap access for the SC8960x charger. */
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "sc8960x_charger.h"
#include "sc8960x_platform_config.h"
#include "hdf_log.h"
#include "osal_mem.h"

#define HDF_LOG_TAG sc8960x_pmic

struct Sc8960xPmic {
    struct platform_device *syscon;
    struct device *owner;
    struct regmap *regmap;
    uint32_t detectReg;
    uint32_t disableReg;
    uint32_t disableMask;
};

void Sc8960xPmicClose(struct Sc8960xPmic *pmic)
{
    if (pmic == NULL) {
        return;
    }
    if (pmic->syscon != NULL) {
        put_device(&pmic->syscon->dev);
    }
    if (pmic->owner != NULL) {
        put_device(pmic->owner);
    }
    OsalMemFree(pmic);
}

int32_t Sc8960xPmicOpen(struct Sc8960xPmic **out)
{
    const struct Sc8960xPmicConfig *config = &g_sc8960xPmicConfig;
    struct Sc8960xPmic *pmic;
    struct device_node *node;
    struct device_node *other;
    int maxReg;
    int32_t ret = HDF_ERR_INVALID_OBJECT;

    if (out == NULL || !Sc8960xPmicConfigValid(config)) {
        return HDF_ERR_INVALID_PARAM;
    }
    *out = NULL;
    node = config->pmicSysconPath[0] != '\0' ? of_find_node_by_path(config->pmicSysconPath) :
        of_find_compatible_node(NULL, NULL, "sprd,ump962x-syscon");
    if (node == NULL) {
        HDF_LOGE("UMP962x syscon node unavailable");
        return HDF_ERR_INVALID_OBJECT;
    }
    if (config->pmicSysconPath[0] == '\0') {
        /* of_find_compatible_node consumes its 'from' reference. */
        other = of_find_compatible_node(of_node_get(node), NULL, "sprd,ump962x-syscon");
        if (other != NULL) {
            of_node_put(other);
            of_node_put(node);
            HDF_LOGE("Multiple UMP962x syscons: configure pmicSysconPath");
            return HDF_ERR_INVALID_PARAM;
        }
    }
    if (!of_device_is_available(node) || !of_device_is_compatible(node, "sprd,ump962x-syscon")) {
        of_node_put(node);
        return HDF_ERR_NOT_SUPPORT;
    }
    pmic = OsalMemCalloc(sizeof(*pmic));
    if (pmic == NULL) {
        of_node_put(node);
        return HDF_ERR_MALLOC_FAIL;
    }
    pmic->syscon = of_find_device_by_node(node);
    if (pmic->syscon == NULL || pmic->syscon->dev.parent == NULL) {
        goto out;
    }
    pmic->owner = get_device(pmic->syscon->dev.parent);
    pmic->regmap = dev_get_regmap(pmic->owner, NULL);
    if (pmic->regmap == NULL) {
        goto out;
    }
    if (config->pmicChargeDetectReg != 0) {
        pmic->detectReg = config->pmicChargeDetectReg;
        pmic->disableReg = config->pmicChargeDisableReg;
        maxReg = regmap_get_max_register(pmic->regmap);
        if (maxReg >= 0 && (pmic->detectReg > (uint32_t)maxReg || pmic->disableReg > (uint32_t)maxReg)) {
            HDF_LOGE("SC8960x PMIC charge registers exceed the regmap range");
            ret = HDF_ERR_INVALID_PARAM;
            goto out;
        }
    } else if (of_property_read_u32_index(node, "reg", 1, &pmic->detectReg) != 0 ||
        of_property_read_u32_index(node, "reg", 2, &pmic->disableReg) != 0) {
        /* Older HCS files rely on the syscon offsets. */
        ret = HDF_ERR_INVALID_PARAM;
        goto out;
    }
    pmic->disableMask = config->pmicChargeDisableMask;
    HDF_LOGE("UMP962x detect=0x%{public}x disable=0x%{public}x mask=0x%{public}x",
        pmic->detectReg, pmic->disableReg, pmic->disableMask);
    *out = pmic;
    ret = HDF_SUCCESS;
out:
    of_node_put(node);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("UMP962x regmap not ready or invalid, ret=%{public}d", ret);
        Sc8960xPmicClose(pmic);
    }
    return ret;
}

int32_t Sc8960xPmicSetCharging(struct Sc8960xPmic *pmic, bool enable)
{
    return regmap_update_bits(pmic->regmap, pmic->disableReg, pmic->disableMask,
        enable ? 0 : pmic->disableMask) == 0 ? HDF_SUCCESS : HDF_ERR_IO;
}

int32_t Sc8960xPmicRead(struct Sc8960xPmic *pmic, uint32_t *disabled, uint32_t *detection)
{
    unsigned int value;
    unsigned int detect;
    if (regmap_read(pmic->regmap, pmic->disableReg, &value) != 0 ||
        regmap_read(pmic->regmap, pmic->detectReg, &detect) != 0) {
        return HDF_ERR_IO;
    }
    *disabled = (value & pmic->disableMask) != 0;
    *detection = detect;
    return HDF_SUCCESS;
}
