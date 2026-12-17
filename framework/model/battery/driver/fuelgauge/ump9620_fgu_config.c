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

#include "ump9620_fgu_config.h"

#include "device_resource_if.h"
#include "ump9620_config.h"

static int32_t ParseUmp9620Profile(const struct DeviceResourceIface *resource, const struct DeviceResourceNode *node,
    struct Ump9620FguConfig *config)
{
    struct Ump9620FguConfig parsed = g_ump9620BoardDefaults;
    struct BatteryCellConfig cell = {0};

    if (resource->GetNodeByRefAttr == NULL ||
        BatteryParseDeviceConfig(node, &parsed.device) != HDF_SUCCESS ||
        BatteryParseI2cConfig(node, false, &parsed.i2c) != HDF_SUCCESS ||
        BatteryParseCellConfig(resource->GetNodeByRefAttr(node, "batteryRef"), &cell) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    parsed.fullCapacityMah = cell.fullCapacityMah;
    parsed.internalResistanceUohm = cell.internalResistanceUohm;
    parsed.technology = cell.technology;
    parsed.ocvCount = cell.ocvCount;
    memcpy(parsed.ocv, cell.ocv, sizeof(parsed.ocv));
    *config = parsed;
    return HDF_SUCCESS;
}

static int32_t ParseUmp9620CalibOcvRanges(const struct DeviceResourceIface *resource,
    const struct DeviceResourceNode *property, const char *name, struct Ump9620FguConfig *config)
{
    int32_t count = resource->GetElemNum(property, name);
    size_t i;

    if (count < 2 || count > (int32_t)UMP9620_FGU_MAX_CALIB_RANGES * 2 || count % 2 != 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    config->bootCalibOcvRangeCount = count / 2;
    for (i = 0; i < config->bootCalibOcvRangeCount; ++i) {
        struct Ump9620OcvRange *range = &config->bootCalibOcvRanges[i];

        if (resource->GetUint32ArrayElem(property, name, i * 2, &range->lowUv, 0) != HDF_SUCCESS ||
            resource->GetUint32ArrayElem(property, name, i * 2 + 1, &range->highUv, 0) != HDF_SUCCESS ||
            range->lowUv < UMP9620_FGU_MIN_VOLTAGE_UV || range->highUv > UMP9620_FGU_MAX_VOLTAGE_UV ||
            range->lowUv >= range->highUv) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    return HDF_SUCCESS;
}

int32_t BatteryParseUmp9620Config(const struct DeviceResourceNode *property, struct Ump9620FguConfig *config)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct Ump9620FguConfig parsed = {
        .device = {.chipName = "UMP9620", .enableSampling = true},
    };
    const struct DeviceResourceAttr *attr;
    uint32_t version;
    uint32_t temperature;

    if (property == NULL || config == NULL || resource == NULL || resource->GetUint32 == NULL ||
        resource->GetElemNum == NULL || resource->GetUint32ArrayElem == NULL ||
        resource->GetUint32(property, "configVersion", &version, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (version == BATTERY_HCS_CONFIG_VERSION) {
        return ParseUmp9620Profile(resource, property, config);
    }
    if (version != 1 || resource->GetUint32(property, "fullCapacityMah", &parsed.fullCapacityMah, 0) != HDF_SUCCESS ||
        parsed.fullCapacityMah < 100 || parsed.fullCapacityMah > 20000 ||
        resource->GetUint32(property, "senseResistanceUohm", &parsed.senseResistanceUohm, 0) != HDF_SUCCESS ||
        parsed.senseResistanceUohm == 0 || parsed.senseResistanceUohm > 0xffffU ||
        resource->GetUint32(property, "internalResistanceUohm", &parsed.internalResistanceUohm, 0) != HDF_SUCCESS ||
        parsed.internalResistanceUohm > 1000000 ||
        BatteryParseOcvTable(property, UMP9620_FGU_MAX_VOLTAGE_UV, parsed.ocv, &parsed.ocvCount) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }

    /* An absent key leaves temperature unknown. HCS encodes signed values as uint32. */
    for (attr = property->attrData; attr != NULL; attr = attr->next) {
        if (attr->name == NULL) {
            continue;
        }
        if (strcmp(attr->name, "technology") == 0) {
            if (resource->GetString == NULL ||
                resource->GetString(property, attr->name, &parsed.technology, NULL) != HDF_SUCCESS ||
                parsed.technology == NULL || parsed.technology[0] == '\0' ||
                strlen(parsed.technology) >= BATTERY_TECHNOLOGY_SIZE) {
                return HDF_ERR_INVALID_PARAM;
            }
        } else if (strcmp(attr->name, "constantTemperatureDeciC") == 0) {
            if (resource->GetUint32(property, attr->name, &temperature, 0) != HDF_SUCCESS) {
                return HDF_ERR_INVALID_PARAM;
            }
            parsed.constantTemperatureDeciC = (int32_t)temperature;
            parsed.hasConstantTemperature = true;
        } else if (strcmp(attr->name, "bootCalibMinOffSeconds") == 0) {
            if (resource->GetUint32(property, attr->name, &parsed.bootCalibMinOffSeconds, 0) != HDF_SUCCESS) {
                return HDF_ERR_INVALID_PARAM;
            }
        } else if (strcmp(attr->name, "bootCalibLowDensityOcvUv") == 0) {
            if (ParseUmp9620CalibOcvRanges(resource, property, attr->name, &parsed) != HDF_SUCCESS) {
                return HDF_ERR_INVALID_PARAM;
            }
        }
    }
    *config = parsed;
    return HDF_SUCCESS;
}
