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

#include "device_resource_if.h"

#include "hdf_battery_management.h"

static bool HasProperty(const struct DeviceResourceNode *node, const char *name)
{
    const struct DeviceResourceAttr *attr;

    for (attr = node->attrData; attr != NULL; attr = attr->next) {
        if (attr->name != NULL && strcmp(attr->name, name) == 0) {
            return true;
        }
    }
    return false;
}

static bool HasCurrentVersion(const struct DeviceResourceIface *resource, const struct DeviceResourceNode *node)
{
    uint32_t version;

    return node != NULL && resource != NULL && resource->GetUint32 != NULL &&
        resource->GetUint32(node, "configVersion", &version, 0) == HDF_SUCCESS &&
        version == BATTERY_HCS_CONFIG_VERSION;
}

static bool ReadDeviceId(const struct DeviceResourceIface *r, const struct DeviceResourceNode *node, uint32_t *id)
{
    return node != NULL && r != NULL && r->GetUint32 != NULL &&
        r->GetUint32(node, "deviceId", id, 0) == HDF_SUCCESS && *id != 0;
}

int32_t BatteryParseIdentity(const struct DeviceResourceNode *node, enum BatteryRole role,
    uint32_t *deviceId, uint32_t *batteryId)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    uint32_t id, configuredRole, cell = 0;
    if (deviceId == NULL || batteryId == NULL || !ReadDeviceId(r, node, &id) ||
        r->GetUint32(node, "role", &configuredRole, 0) != HDF_SUCCESS ||
        configuredRole >= BATTERY_ROLE_COUNT || configuredRole != (uint32_t)role) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (HasProperty(node, "batteryRef")) {
        const struct DeviceResourceNode *profile = r->GetNodeByRefAttr == NULL ? NULL :
            r->GetNodeByRefAttr(node, "batteryRef");
        if (!ReadDeviceId(r, profile, &cell) || cell == id || HasProperty(profile, "role")) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    *deviceId = id;
    *batteryId = cell;
    return HDF_SUCCESS;
}

int32_t BatteryParseRelationship(const struct DeviceResourceNode *node, struct BatteryRelationship *relationship)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    static const char *const refs[BATTERY_ROLE_COUNT] = {"gaugeRef", "chargerRef"};
    struct BatteryRelationship parsed = {0};
    int role;
    if (relationship == NULL || !ReadDeviceId(r, node, &parsed.batteryId) || HasProperty(node, "role")) {
        return HDF_ERR_INVALID_PARAM;
    }
    for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        uint32_t cell;
        if (!HasProperty(node, refs[role])) {
            continue;
        }
        if (r->GetNodeByRefAttr == NULL ||
            BatteryParseIdentity(r->GetNodeByRefAttr(node, refs[role]), role,
                &parsed.expectedId[role], &cell) != HDF_SUCCESS ||
            (cell != 0 && cell != parsed.batteryId) || parsed.expectedId[role] == parsed.batteryId) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    if (parsed.expectedId[BATTERY_GAUGE] != 0 &&
        parsed.expectedId[BATTERY_GAUGE] == parsed.expectedId[BATTERY_CHARGER]) {
        return HDF_ERR_INVALID_PARAM;
    }
    *relationship = parsed;
    return HDF_SUCCESS;
}

/* New chargers own chargePolicy. Old HCBs can reference the battery's policy.
 * Never let the device and the manager select different control modes. */
static int32_t ChargerPolicyNode(const struct DeviceResourceIface *r, const struct DeviceResourceNode *charger,
    const struct DeviceResourceNode **policy)
{
    if (r->GetChildNode == NULL || HasProperty(charger, "chargePolicy")) {
        return HDF_ERR_INVALID_PARAM;
    }
    *policy = r->GetChildNode(charger, "chargePolicy");
    if (HasProperty(charger, "chargePolicyRef")) {
        if (*policy != NULL || r->GetNodeByRefAttr == NULL) {
            return HDF_ERR_INVALID_PARAM;
        }
        *policy = r->GetNodeByRefAttr(charger, "chargePolicyRef");
        if (*policy == NULL) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    return HDF_SUCCESS;
}

int32_t BatteryParseDeviceConfig(const struct DeviceResourceNode *property, struct BatteryDeviceConfig *config)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryDeviceConfig parsed = {0};
    const struct DeviceResourceNode *policy;
    uint32_t sampling;

    if (config == NULL || !HasCurrentVersion(resource, property) || resource->GetString == NULL ||
        !ReadDeviceId(resource, property, &parsed.deviceId) ||
        resource->GetString(property, "chipName", &parsed.chipName, NULL) != HDF_SUCCESS ||
        parsed.chipName == NULL || parsed.chipName[0] == '\0' ||
        resource->GetUint32(property, "enableSampling", &sampling, 0) != HDF_SUCCESS || sampling > 1) {
        return HDF_ERR_INVALID_PARAM;
    }
    parsed.enableSampling = sampling != 0;
    if (ChargerPolicyNode(resource, property, &policy) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (policy != NULL) {
        uint32_t mode;
        if (resource->GetUint32(policy, "mode", &mode, 0) != HDF_SUCCESS || mode > BATTERY_MANAGEMENT_CONTROL) {
            return HDF_ERR_INVALID_PARAM;
        }
        parsed.observeOnly = mode == BATTERY_MANAGEMENT_OBSERVE;
    }
    *config = parsed;
    return HDF_SUCCESS;
}

int32_t BatteryParseInputType(const struct DeviceResourceNode *property, enum BatteryPlug *type)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    const char *name = "usb";
    if (type == NULL || !HasCurrentVersion(r, property) || (HasProperty(property, "inputType") &&
        (r->GetString == NULL || r->GetString(property, "inputType", &name, NULL) != HDF_SUCCESS || name == NULL))) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (strcmp(name, "usb") == 0) {
        *type = HDF_BATTERY_PLUG_USB;
    } else if (strcmp(name, "ac") == 0) {
        *type = HDF_BATTERY_PLUG_AC;
    } else {
        return HDF_ERR_INVALID_PARAM;
    }
    return HDF_SUCCESS;
}

int32_t BatteryParseI2cConfig(const struct DeviceResourceNode *property, bool required, struct BatteryI2cConfig *config)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryI2cConfig parsed = {0};
    const struct { const char *name; uint32_t *value; } fields[] = {
        {"i2cBus", &parsed.i2cBus}, {"i2cAddress", &parsed.i2cAddress}, {"chipId", &parsed.chipId},
    };
    size_t i;

    if (config == NULL || !HasCurrentVersion(resource, property)) {
        return HDF_ERR_INVALID_PARAM;
    }
    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        if ((required || HasProperty(property, fields[i].name)) &&
            resource->GetUint32(property, fields[i].name, fields[i].value, 0) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    if (parsed.i2cBus > 0x7fff || ((required || HasProperty(property, "i2cAddress")) &&
        (parsed.i2cAddress < 0x08 || parsed.i2cAddress > 0x77))) {
        return HDF_ERR_INVALID_PARAM;
    }
    *config = parsed;
    return HDF_SUCCESS;
}

int32_t BatteryParseChargeLimits(const struct DeviceResourceNode *property, struct BatteryChargeLimits *limits)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryChargeLimits parsed = {0};

    if (limits == NULL || !HasCurrentVersion(resource, property) ||
        resource->GetUint32(property, "chargeVoltageUv", &parsed.chargeVoltageUv, 0) != HDF_SUCCESS ||
        resource->GetUint32(property, "chargeCurrentUa", &parsed.chargeCurrentUa, 0) != HDF_SUCCESS ||
        resource->GetUint32(property, "inputCurrentUa", &parsed.inputCurrentUa, 0) != HDF_SUCCESS ||
        parsed.chargeVoltageUv == 0 || parsed.chargeCurrentUa == 0 || parsed.inputCurrentUa == 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    *limits = parsed;
    return HDF_SUCCESS;
}

int32_t BatteryParseOcvTable(const struct DeviceResourceNode *node, uint32_t maxVoltageUv,
    struct BatteryOcvPoint *ocv, uint32_t *ocvCount)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryOcvPoint points[BATTERY_OCV_MAX_POINTS];
    uint32_t voltage, soc, i;
    int32_t count;

    if (node == NULL || ocv == NULL || ocvCount == NULL || resource == NULL ||
        resource->GetElemNum == NULL || resource->GetUint32ArrayElem == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    count = resource->GetElemNum(node, "ocvTable");
    if (count < 4 || count > (int32_t)BATTERY_OCV_MAX_POINTS * 2 || count % 2 != 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    count /= 2;
    for (i = 0; i < (uint32_t)count; ++i) {
        if (resource->GetUint32ArrayElem(node, "ocvTable", i * 2, &voltage, 0) != HDF_SUCCESS ||
            resource->GetUint32ArrayElem(node, "ocvTable", i * 2 + 1, &soc, 0) != HDF_SUCCESS ||
            voltage < 2000000 || voltage > maxVoltageUv || soc > 1000) {
            return HDF_ERR_INVALID_PARAM;
        }
        if (i != 0 && (voltage <= (uint32_t)points[i - 1].voltageUv || soc <= (uint32_t)points[i - 1].socPermille)) {
            return HDF_ERR_INVALID_PARAM;
        }
        points[i].voltageUv = (int32_t)voltage;
        points[i].socPermille = (int32_t)soc;
    }
    if (points[0].socPermille != 0 || points[count - 1].socPermille != 1000) {
        return HDF_ERR_INVALID_PARAM;
    }
    memcpy(ocv, points, count * sizeof(*ocv));
    *ocvCount = (uint32_t)count;
    return HDF_SUCCESS;
}

int32_t BatteryParseCellConfig(const struct DeviceResourceNode *node, struct BatteryCellConfig *cell)
{
    const struct DeviceResourceIface *resource = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryCellConfig parsed = {0};
    const char *name;

    if (cell == NULL || !HasCurrentVersion(resource, node) || resource->GetString == NULL ||
        resource->GetString(node, "batteryName", &name, NULL) != HDF_SUCCESS || name == NULL || name[0] == '\0' ||
        resource->GetUint32(node, "fullCapacityMah", &parsed.fullCapacityMah, 0) != HDF_SUCCESS ||
        parsed.fullCapacityMah < 100 || parsed.fullCapacityMah > 20000 ||
        resource->GetUint32(node, "internalResistanceUohm", &parsed.internalResistanceUohm, 0) != HDF_SUCCESS ||
        parsed.internalResistanceUohm > 1000000 ||
        resource->GetString(node, "technology", &parsed.technology, NULL) != HDF_SUCCESS ||
        parsed.technology == NULL || parsed.technology[0] == '\0' ||
        strlen(parsed.technology) >= BATTERY_TECHNOLOGY_SIZE ||
        BatteryParseOcvTable(node, 4500000, parsed.ocv, &parsed.ocvCount) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    *cell = parsed;
    return HDF_SUCCESS;
}

struct PolicyProperty {
    const char *name;
    uint32_t *value;
};

static int32_t ReadPolicyProperties(const struct DeviceResourceIface *r, const struct DeviceResourceNode *node,
    const struct PolicyProperty *fields, size_t count, bool required)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        if ((required || HasProperty(node, fields[i].name)) &&
            r->GetUint32(node, fields[i].name, fields[i].value, 0) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    return HDF_SUCCESS;
}

static int32_t ParseEstimatorPolicy(const struct DeviceResourceIface *r, const struct DeviceResourceNode *node,
    struct BatteryManagementConfig *config)
{
    struct BatteryProfile *p = &config->profile;
    uint32_t estimator = BATTERY_ESTIMATOR_GAUGE, publish = 0;
    const struct PolicyProperty options[] = {
        {"estimator", &estimator}, {"publishEstimate", &publish}, {"displayStepMs", &p->displayStepMs},
    };
    const struct PolicyProperty integration[] = {
        {"integrationMaxGapMs", &p->integrationMaxGapMs}, {"restCurrentUa", &p->restCurrentUa},
        {"restTimeMs", &p->restTimeMs}, {"restCorrectionIntervalMs", &p->restCorrectionIntervalMs},
        {"restCorrectionPermille", &p->restCorrectionPermille},
    };
    if (node == NULL) {
        return HDF_SUCCESS;
    }
    if (ReadPolicyProperties(r, node, options, HDF_ARRAY_SIZE(options), false) != HDF_SUCCESS ||
        estimator > BATTERY_ESTIMATOR_SIMPLE || publish > 1 ||
        ReadPolicyProperties(r, node, integration, HDF_ARRAY_SIZE(integration),
            estimator == BATTERY_ESTIMATOR_SIMPLE) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    config->estimator = (enum BatteryEstimatorMode)estimator;
    config->publishEstimate = publish != 0;
    return HDF_SUCCESS;
}

static int32_t ParseChargePolicy(const struct DeviceResourceIface *r, const struct DeviceResourceNode *property,
    struct BatteryManagementConfig *config)
{
    struct BatteryProfile *p = &config->profile;
    const struct PolicyProperty standardFields[] = {
        {"prechargeCurrentUa", &p->prechargeCurrentUa}, {"terminationCurrentUa", &p->terminationCurrentUa},
        {"minVoltageUv", &p->minVoltageUv}, {"prechargeVoltageUv", &p->prechargeVoltageUv},
        {"rechargeDropUv", &p->rechargeDropUv}, {"topOffMarginUv", &p->topOffMarginUv},
        {"voltageHysteresisUv", &p->voltageHysteresisUv}, {"temperatureHysteresisDeciC", &p->temperatureHysteresisDeciC},
        {"topOffHoldMs", &p->topOffHoldMs}, {"prechargeTimeoutMs", &p->prechargeTimeoutMs},
        {"chargeTimeoutMs", &p->chargeTimeoutMs},
    };
    const struct PolicyProperty optionalFields[] = {
        {"diagnosticIntervalMs", &config->diagnosticIntervalMs},
        {"fullVoltageUv", &p->fullVoltageUv}, {"fullCurrentUa", &p->fullCurrentUa},
        {"fullConfirmMs", &p->fullConfirmMs},
        {"topOffCurrentUa", &p->topOffCurrentUa},
    };
    const char *policy = "standard";
    uint32_t mode, verified, cold, hot;
    if ((HasProperty(property, "policy") && (r->GetString == NULL ||
        r->GetString(property, "policy", &policy, NULL) != HDF_SUCCESS || policy == NULL)) ||
        r->GetUint32(property, "mode", &mode, 0) != HDF_SUCCESS || mode > BATTERY_MANAGEMENT_CONTROL ||
        r->GetUint32(property, "profileVerified", &verified, 0) != HDF_SUCCESS || verified > 1 ||
        r->GetUint32(property, "sampleMaxAgeMs", &p->sampleMaxAgeMs, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    config->mode = (enum BatteryManagementMode)mode;
    config->profileVerified = verified != 0;
    if (strcmp(policy, g_batteryStandardPolicy.name) == 0) {
        config->policy = &g_batteryStandardPolicy;
        if (ReadPolicyProperties(r, property, standardFields, HDF_ARRAY_SIZE(standardFields), true) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
    } else if (strcmp(policy, g_batteryHardwarePolicy.name) == 0) {
        config->policy = &g_batteryHardwarePolicy;
        if (r->GetUint32(property, "maxInputVoltageUv", &p->maxInputVoltageUv, 0) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
    } else if (config->policy == NULL || config->policy->name == NULL || strcmp(policy, config->policy->name) != 0) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (config->policy == &g_batteryStandardPolicy || config->estimator == BATTERY_ESTIMATOR_SIMPLE) {
        if (r->GetUint32(property, "coldDeciC", &cold, 0) != HDF_SUCCESS ||
            r->GetUint32(property, "hotDeciC", &hot, 0) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
        p->coldDeciC = (int32_t)cold;
        p->hotDeciC = (int32_t)hot;
    }
    p->fullConfirmMs = BATTERY_DEFAULT_FULL_CONFIRM_MS;
    if (ReadPolicyProperties(r, property, optionalFields, HDF_ARRAY_SIZE(optionalFields), false) != HDF_SUCCESS ||
        p->fullConfirmMs == 0 || p->fullConfirmMs > 60000) {
        return HDF_ERR_INVALID_PARAM;
    }
    return HDF_SUCCESS;
}

static int32_t ParseBatteryManagementV1(const struct DeviceResourceIface *r,
    const struct DeviceResourceNode *node, struct BatteryManagementConfig *config)
{
    struct BatteryProfile *profile = &config->profile;

    if (r->GetUint32(node, "designCapacityMah", &profile->designCapacityMah, 0) != HDF_SUCCESS ||
        r->GetUint32(node, "voltageUv", &profile->voltageUv, 0) != HDF_SUCCESS ||
        r->GetUint32(node, "chargeCurrentUa", &profile->chargeCurrentUa, 0) != HDF_SUCCESS ||
        r->GetUint32(node, "inputCurrentUa", &profile->inputCurrentUa, 0) != HDF_SUCCESS ||
        r->GetUint32(node, "topOffCurrentUa", &profile->topOffCurrentUa, 0) != HDF_SUCCESS ||
        BatteryParseOcvTable(node, 4500000, profile->ocv, &profile->ocvCount) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (ParseEstimatorPolicy(r, node, config) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    return ParseChargePolicy(r, node, config);
}

static int32_t ParseBatteryManagementProfile(const struct DeviceResourceIface *r,
    const struct DeviceResourceNode *node, struct BatteryManagementConfig *config)
{
    const struct DeviceResourceNode *policy = NULL;
    const struct DeviceResourceNode *legacy;
    const struct DeviceResourceNode *estimator;
    const struct DeviceResourceNode *chargerNode = NULL;
    struct BatteryChargeLimits limits;

    if (r->GetNodeByRefAttr == NULL || r->GetChildNode == NULL ||
        HasProperty(node, "chargePolicy") || HasProperty(node, "estimatorPolicy")) {
        return HDF_ERR_INVALID_PARAM;
    }
    legacy = r->GetChildNode(node, "chargePolicy");
    estimator = r->GetChildNode(node, "estimatorPolicy");
    if (HasProperty(node, "chargerRef")) {
        chargerNode = r->GetNodeByRefAttr(node, "chargerRef");
        if (chargerNode == NULL || ChargerPolicyNode(r, chargerNode, &policy) != HDF_SUCCESS ||
            (legacy != NULL && policy != NULL && legacy != policy)) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    if (policy == NULL) {
        policy = legacy;
    }
    /* Old V2 profiles stored estimator fields inside battery.chargePolicy. */
    if (ParseEstimatorPolicy(r, estimator != NULL ? estimator : legacy, config) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if ((HasProperty(node, "fullCapacityMah") && r->GetUint32(node, "fullCapacityMah",
        &config->profile.designCapacityMah, 0) != HDF_SUCCESS) ||
        (HasProperty(node, "ocvTable") && BatteryParseOcvTable(node, 4500000, config->profile.ocv,
        &config->profile.ocvCount) != HDF_SUCCESS)) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (policy == NULL) {
        uint32_t cold, hot;
        config->mode = BATTERY_MANAGEMENT_OBSERVE;
        config->policy = &g_batteryMonitorPolicy;
        config->profile.sampleMaxAgeMs = BATTERY_MAX_SAMPLE_AGE_MS;
        if (config->estimator == BATTERY_ESTIMATOR_SIMPLE) {
            if (r->GetUint32(estimator, "coldDeciC", &cold, 0) != HDF_SUCCESS ||
                r->GetUint32(estimator, "hotDeciC", &hot, 0) != HDF_SUCCESS) {
                return HDF_ERR_INVALID_PARAM;
            }
            config->profile.coldDeciC = (int32_t)cold;
            config->profile.hotDeciC = (int32_t)hot;
        }
        return HDF_SUCCESS;
    }
    if (chargerNode == NULL || BatteryParseChargeLimits(chargerNode, &limits) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    config->profile.voltageUv = limits.chargeVoltageUv;
    config->profile.chargeCurrentUa = limits.chargeCurrentUa;
    config->profile.inputCurrentUa = limits.inputCurrentUa;
    config->profile.topOffCurrentUa = limits.chargeCurrentUa;
    return ParseChargePolicy(r, policy, config);
}

int32_t BatteryParseSamplingConfig(const struct DeviceResourceNode *property, struct BatterySamplingConfig *config)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    const struct DeviceResourceNode *node;
    struct BatterySamplingConfig parsed = {0};
    const char *name;
    if (config == NULL || (property != NULL && (r == NULL || r->GetChildNode == NULL ||
        HasProperty(property, "samplingPolicy")))) {
        return HDF_ERR_INVALID_PARAM;
    }
    node = property == NULL ? NULL : r->GetChildNode(property, "samplingPolicy");
    if (node != NULL) {
        struct BatteryAdaptiveConfig *a = &parsed.adaptive;
        struct BatteryRetryConfig *retry = &parsed.retry;
        struct BatteryEventConfig *events = &parsed.events;
        const struct PolicyProperty fields[] = {
            {"defaultIntervalMs", &parsed.defaultIntervalMs},
            {"prechargeIntervalMs", &a->prechargeIntervalMs}, {"chargingIntervalMs", &a->chargingIntervalMs},
            {"topOffIntervalMs", &a->topOffIntervalMs}, {"fullIntervalMs", &a->fullIntervalMs},
            {"dischargingIntervalMs", &a->dischargingIntervalMs}, {"absentIntervalMs", &a->absentIntervalMs},
            {"lowCapacityIntervalMs", &a->lowCapacityIntervalMs},
            {"criticalCapacityIntervalMs", &a->criticalCapacityIntervalMs},
            {"lowCapacityPercent", &a->lowCapacityPercent}, {"criticalCapacityPercent", &a->criticalCapacityPercent},
            {"capacityHysteresisPercent", &a->capacityHysteresisPercent},
            {"prepareRetryMs", &retry->prepareRetryMs}, {"maxPrepareRetryMs", &retry->maxPrepareRetryMs},
            {"errorRetryMs", &retry->errorRetryMs}, {"maxErrorRetryMs", &retry->maxErrorRetryMs},
            {"eventMergeMs", &events->eventMergeMs}, {"eventDebounceMs", &events->eventDebounceMs},
            {"inputRecheckMs", &events->inputRecheckMs}, {"maxEventDelayMs", &events->maxEventDelayMs},
            {"voltageDeltaUv", &events->voltageDeltaUv}, {"currentDeltaUa", &events->currentDeltaUa},
            {"temperatureDeltaDeciC", &events->temperatureDeltaDeciC},
            {"remainingDeltaUah", &events->remainingDeltaUah}, {"maxNotifyIntervalMs", &events->maxNotifyIntervalMs},
        };
        BatterySamplingDefaults(&parsed);
        name = parsed.policy->name;
        if (HasProperty(node, "policy") && (r->GetString == NULL ||
            r->GetString(node, "policy", &name, NULL) != HDF_SUCCESS || name == NULL)) {
            return HDF_ERR_INVALID_PARAM;
        }
        if (strcmp(name, g_batteryAdaptiveSamplingPolicy.name) == 0) {
            parsed.policy = &g_batteryAdaptiveSamplingPolicy;
        } else if (strcmp(name, g_batteryCustomSamplingPolicy.name) == 0) {
            parsed.policy = &g_batteryCustomSamplingPolicy;
        } else if (strcmp(name, parsed.policy->name) != 0) {
            return HDF_ERR_INVALID_PARAM;
        }
        if (r->GetUint32 == NULL ||
            ReadPolicyProperties(r, node, fields, HDF_ARRAY_SIZE(fields), false) != HDF_SUCCESS ||
            !retry->prepareRetryMs || !events->maxEventDelayMs || !events->maxNotifyIntervalMs ||
            BatterySamplingValidate(&parsed) != HDF_SUCCESS) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    *config = parsed;
    return HDF_SUCCESS;
}

int32_t BatteryManagementParseConfigWithPolicy(const struct DeviceResourceNode *property,
    const struct BatteryChargePolicyOps *productPolicy, struct BatteryManagementConfig *config)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryManagementConfig parsed = {.policy = productPolicy};
    uint32_t version;
    int32_t ret;

    if (property == NULL || config == NULL || r == NULL || r->GetUint32 == NULL ||
        r->GetUint32(property, "configVersion", &version, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    switch (version) {
        case 1:
            ret = ParseBatteryManagementV1(r, property, &parsed);
            break;
        case BATTERY_HCS_CONFIG_VERSION:
            ret = ParseBatteryManagementProfile(r, property, &parsed);
            break;
        default:
            return HDF_ERR_INVALID_PARAM;
    }
    if (ret != HDF_SUCCESS || BatteryParseRelationship(property, &parsed.relationship) != HDF_SUCCESS ||
        BatteryParseSamplingConfig(property, &parsed.sampling) != HDF_SUCCESS ||
        BatteryManagementValidateConfig(&parsed) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    *config = parsed;
    return HDF_SUCCESS;
}

int32_t BatteryManagementParseConfig(const struct DeviceResourceNode *property, struct BatteryManagementConfig *config)
{
    return BatteryManagementParseConfigWithPolicy(property, NULL, config);
}
