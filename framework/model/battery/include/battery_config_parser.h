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

#ifndef BATTERY_CONFIG_PARSER_H
#define BATTERY_CONFIG_PARSER_H

#include "hdf_base.h"
#include "battery_management.h"

struct BatteryManagementConfig;
struct BatteryChargePolicyOps;
struct BatterySamplingConfig;
struct DeviceResourceNode;

#define BATTERY_HCS_CONFIG_VERSION 2U

struct BatteryDeviceConfig {
    uint32_t deviceId;
    const char *chipName; /* Borrowed from the HCS node. */
    bool enableSampling;
    bool observeOnly; /* The local or referenced charge policy selected observation. */
};

struct BatteryI2cConfig {
    uint32_t i2cBus;
    uint32_t i2cAddress;
    uint32_t chipId;
};

struct BatteryCellConfig {
    uint32_t fullCapacityMah;
    uint32_t internalResistanceUohm;
    const char *technology; /* Borrowed from the HCS node. */
    uint32_t ocvCount;
    struct BatteryOcvPoint ocv[BATTERY_OCV_MAX_POINTS];
};

int32_t BatteryParseIdentity(const struct DeviceResourceNode *node, enum BatteryRole role,
    uint32_t *deviceId, uint32_t *batteryId);
int32_t BatteryParseRelationship(const struct DeviceResourceNode *node, struct BatteryRelationship *relationship);
int32_t BatteryParseDeviceConfig(const struct DeviceResourceNode *property, struct BatteryDeviceConfig *config);
/* A single wired input. HCBs without inputType retain their USB behavior. */
int32_t BatteryParseInputType(const struct DeviceResourceNode *property, enum BatteryPlug *type);
/* When required is false, unused bus fields default to zero. */
int32_t BatteryParseI2cConfig(const struct DeviceResourceNode *property, bool required, struct BatteryI2cConfig *config);
int32_t BatteryParseChargeLimits(const struct DeviceResourceNode *property, struct BatteryChargeLimits *limits);
int32_t BatteryParseCellConfig(const struct DeviceResourceNode *property, struct BatteryCellConfig *config);
/* The output table has room for BATTERY_OCV_MAX_POINTS entries. */
int32_t BatteryParseOcvTable(const struct DeviceResourceNode *property, uint32_t maxVoltageUv,
    struct BatteryOcvPoint *ocv, uint32_t *ocvCount);
int32_t BatteryManagementParseConfig(const struct DeviceResourceNode *property, struct BatteryManagementConfig *config);
int32_t BatteryParseSamplingConfig(const struct DeviceResourceNode *property, struct BatterySamplingConfig *config);
int32_t BatteryManagementParseConfigWithPolicy(const struct DeviceResourceNode *property,
    const struct BatteryChargePolicyOps *productPolicy, struct BatteryManagementConfig *config);

#endif
