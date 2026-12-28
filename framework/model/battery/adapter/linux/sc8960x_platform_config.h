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

#ifndef HDF_SC8960X_PLATFORM_CONFIG_H
#define HDF_SC8960X_PLATFORM_CONFIG_H

#include "hdf_base.h"

/* Wukong100 P7885 Linux resources. Empty paths disable optional USB providers. */
#define SC8960X_USB_PHY_PATH "/soc/ssphy@25310000"
#define SC8960X_TYPEC_PATH "/soc/aon/spi@400000/pmic@0/typec@380"

struct Sc8960xPmicConfig {
    const char *pmicSysconPath; /* Empty selects the sole UMP962x syscon. */
    uint32_t pmicChargeDisableMask;
    uint32_t pmicChargeDetectReg; /* Both zero selects offsets from DT. */
    uint32_t pmicChargeDisableReg;
};

static const struct Sc8960xPmicConfig g_sc8960xPmicConfig = {
    .pmicSysconPath = "/soc/aon/spi@400000/pmic@0/syscon@2000",
    .pmicChargeDisableMask = 0x1,
    .pmicChargeDetectReg = 0x23a0,
    .pmicChargeDisableReg = 0x2398,
};

static inline bool Sc8960xPmicConfigValid(const struct Sc8960xPmicConfig *config)
{
    uint32_t detect = config->pmicChargeDetectReg;
    uint32_t disable = config->pmicChargeDisableReg;
    return config->pmicSysconPath != NULL && config->pmicChargeDisableMask == 1 &&
        ((detect == 0 && disable == 0) || (detect != 0 && disable != 0 && detect != disable &&
        (detect | disable) % sizeof(uint32_t) == 0));
}

#endif
