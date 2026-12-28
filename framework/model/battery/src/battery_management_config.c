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

#include "battery_config_parser.h"
#include "hdf_battery_management.h"
#include "hdf_device_desc.h"
#include "hdf_log.h"

#define HDF_LOG_TAG battery_management

static int32_t BatteryManagementInit(struct HdfDeviceObject *device)
{
    struct BatteryManagementConfig config;
    int32_t ret;
    if (device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    ret = BatteryManagementParseConfig(device->property, &config);
    return ret == HDF_SUCCESS ? BatteryManagementStart(&config, device) : ret;
}

static void BatteryManagementRelease(struct HdfDeviceObject *device)
{
    int32_t ret = BatteryManagementStop(device);
    if (ret != HDF_SUCCESS) {
        HDF_LOGE("battery management stop failed: %{public}d", ret);
    }
}

static struct HdfDriverEntry g_batteryManagementEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_BATTERY_MANAGEMENT",
    .Init = BatteryManagementInit,
    .Release = BatteryManagementRelease,
};
HDF_INIT(g_batteryManagementEntry);
