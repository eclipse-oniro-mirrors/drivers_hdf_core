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

#include "battery_management.h"

int32_t BatteryStandardProfileValidate(const struct BatteryProfile *p)
{
    if (p == NULL ||
        p->minVoltageUv < 2000000 || p->minVoltageUv >= p->prechargeVoltageUv ||
        p->prechargeVoltageUv >= p->voltageUv || p->voltageUv > 4500000 ||
        p->chargeCurrentUa == 0 || p->chargeCurrentUa > 10000000 ||
        p->inputCurrentUa == 0 || p->inputCurrentUa > 10000000 ||
        p->prechargeCurrentUa == 0 || p->prechargeCurrentUa > p->chargeCurrentUa ||
        p->terminationCurrentUa == 0 || p->terminationCurrentUa > p->chargeCurrentUa ||
        p->topOffCurrentUa < p->terminationCurrentUa || p->topOffCurrentUa > p->chargeCurrentUa ||
        p->rechargeDropUv == 0 || p->topOffMarginUv == 0 ||
        p->rechargeDropUv >= p->voltageUv - p->prechargeVoltageUv ||
        p->topOffMarginUv >= p->voltageUv - p->prechargeVoltageUv ||
        p->voltageHysteresisUv == 0 || p->voltageHysteresisUv > 100000 ||
        p->topOffMarginUv + p->voltageHysteresisUv >= p->voltageUv - p->prechargeVoltageUv ||
        p->topOffMarginUv + p->rechargeDropUv + p->voltageHysteresisUv >=
            p->voltageUv - p->prechargeVoltageUv ||
        p->coldDeciC < -400 || p->hotDeciC > 1000 || p->coldDeciC >= p->hotDeciC ||
        p->temperatureHysteresisDeciC == 0 ||
        p->temperatureHysteresisDeciC * 2ULL >= (uint32_t)(p->hotDeciC - p->coldDeciC) ||
        p->fullConfirmMs > 60000 ||
        p->topOffHoldMs == 0 || p->prechargeTimeoutMs == 0 ||
        p->prechargeTimeoutMs >= p->chargeTimeoutMs || p->chargeTimeoutMs > 86400000 ||
        p->sampleMaxAgeMs == 0 || p->sampleMaxAgeMs > 60000) {
        return HDF_ERR_INVALID_PARAM;
    }
    if ((p->fullVoltageUv == 0) != (p->fullCurrentUa == 0) ||
        (p->fullVoltageUv != 0 && (p->fullVoltageUv > p->voltageUv ||
        p->fullVoltageUv <= p->voltageUv - p->rechargeDropUv || p->fullCurrentUa > p->chargeCurrentUa))) {
        return HDF_ERR_INVALID_PARAM;
    }
    return HDF_SUCCESS;
}

static int32_t BatteryValidateOcv(const struct BatteryProfile *p)
{
    uint32_t i;
    if (p == NULL || p->ocvCount < 2 || p->ocvCount > BATTERY_OCV_MAX_POINTS) {
        return HDF_ERR_INVALID_PARAM;
    }
    for (i = 0; i < p->ocvCount; ++i) {
        if (p->ocv[i].voltageUv < 2000000 || p->ocv[i].voltageUv > 4500000 ||
            p->ocv[i].socPermille < 0 || p->ocv[i].socPermille > 1000 ||
            (i != 0 && (p->ocv[i].voltageUv <= p->ocv[i - 1].voltageUv ||
            p->ocv[i].socPermille <= p->ocv[i - 1].socPermille))) {
            return HDF_ERR_INVALID_PARAM;
        }
    }
    return p->ocv[0].socPermille == 0 && p->ocv[p->ocvCount - 1].socPermille == 1000 ?
        HDF_SUCCESS : HDF_ERR_INVALID_PARAM;
}

int32_t BatteryEstimatorProfileValidate(const struct BatteryProfile *p, enum BatteryEstimatorMode mode)
{
    if (p == NULL || p->sampleMaxAgeMs == 0 || p->sampleMaxAgeMs > 60000) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (mode == BATTERY_ESTIMATOR_GAUGE) {
        return HDF_SUCCESS;
    }
    if (mode != BATTERY_ESTIMATOR_SIMPLE || p->designCapacityMah == 0 || p->designCapacityMah > 100000 ||
        p->integrationMaxGapMs == 0 || p->integrationMaxGapMs > 60000 || p->displayStepMs == 0 ||
        p->coldDeciC < -400 || p->hotDeciC > 1000 || p->coldDeciC >= p->hotDeciC ||
        p->restCurrentUa == 0 || p->restCurrentUa > 10000000 ||
        (p->chargeCurrentUa != 0 && p->restCurrentUa > p->chargeCurrentUa) ||
        p->restTimeMs == 0 || p->restCorrectionIntervalMs == 0 ||
        p->restCorrectionPermille == 0 || p->restCorrectionPermille > 100) {
        return HDF_ERR_INVALID_PARAM;
    }
    return BatteryValidateOcv(p);
}

int32_t BatteryProfileValidate(const struct BatteryProfile *p)
{
    if (BatteryStandardProfileValidate(p) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    return BatteryEstimatorProfileValidate(p, BATTERY_ESTIMATOR_SIMPLE);
}

int32_t BatteryProfileOcvSoc(const struct BatteryProfile *p, int32_t voltageUv, int32_t *soc)
{
    uint32_t i;
    if (soc == NULL || BatteryValidateOcv(p) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (voltageUv <= p->ocv[0].voltageUv) {
        *soc = 0;
        return HDF_SUCCESS;
    }
    for (i = 1; i < p->ocvCount; ++i) {
        const struct BatteryOcvPoint *lo = &p->ocv[i - 1];
        const struct BatteryOcvPoint *hi = &p->ocv[i];
        if (voltageUv <= hi->voltageUv) {
            *soc = lo->socPermille + (int64_t)(voltageUv - lo->voltageUv) *
                (hi->socPermille - lo->socPermille) / (hi->voltageUv - lo->voltageUv);
            return HDF_SUCCESS;
        }
    }
    *soc = 1000;
    return HDF_SUCCESS;
}
