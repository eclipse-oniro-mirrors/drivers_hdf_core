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

#ifndef BATTERY_MANAGEMENT_H
#define BATTERY_MANAGEMENT_H

#include "hdf_battery_protocol.h"

#define BATTERY_OCV_MAX_POINTS 32U
#define BATTERY_DEFAULT_FULL_CONFIRM_MS 2000U

struct BatteryOcvPoint {
    int32_t voltageUv; /* Ascending. Rested battery voltage, NOT charge voltage. */
    int32_t socPermille; /* Strictly ascending, endpoints 0 and 1000. */
};

struct BatteryProfile {
    uint32_t designCapacityMah;
    uint32_t voltageUv;
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
    uint32_t prechargeCurrentUa;
    uint32_t terminationCurrentUa;
    uint32_t minVoltageUv;
    uint32_t prechargeVoltageUv;
    uint32_t rechargeDropUv;
    uint32_t fullVoltageUv; /* Zero selects hardware termination. */
    uint32_t fullCurrentUa;
    uint32_t topOffMarginUv;
    uint32_t topOffCurrentUa;
    uint32_t voltageHysteresisUv;
    int32_t coldDeciC;
    int32_t hotDeciC;
    uint32_t temperatureHysteresisDeciC;
    uint32_t topOffHoldMs;
    uint32_t prechargeTimeoutMs;
    uint32_t chargeTimeoutMs;
    uint32_t sampleMaxAgeMs;
    uint32_t integrationMaxGapMs;
    uint32_t restCurrentUa;
    uint32_t restTimeMs;
    uint32_t restCorrectionIntervalMs;
    uint32_t restCorrectionPermille;
    uint32_t displayStepMs; /* At most one displayed percentage point per step. */
    uint32_t ocvCount;
    struct BatteryOcvPoint ocv[BATTERY_OCV_MAX_POINTS];
    uint32_t maxInputVoltageUv; /* Board input rating for hardware-managed charging. */
    uint32_t fullConfirmMs; /* Zero in a legacy C profile selects the default. */
};

enum BatteryEstimatorMode { 
    BATTERY_ESTIMATOR_GAUGE = 0, 
    BATTERY_ESTIMATOR_SIMPLE 
};

enum BatteryEstimateSource {
    BATTERY_ESTIMATE_NONE = 0, 
    BATTERY_ESTIMATE_GAUGE, 
    BATTERY_ESTIMATE_INITIAL_OCV,
    BATTERY_ESTIMATE_INTEGRATED, 
    BATTERY_ESTIMATE_RESTED_OCV,
};

struct BatteryEstimate {
    bool valid;
    int32_t socPermille;
    int32_t displayPercent;
    enum BatteryEstimateSource source;
    bool unknownInterval; /* No current coverage; never extrapolate over suspend. */
};

struct BatteryEstimator {
    struct BatteryEstimate result;
    int64_t remainderUaMs;
    uint64_t previousMs;
    uint64_t restSinceMs;
    uint64_t correctedAtMs;
    uint64_t displayAtMs;
    int32_t previousCurrentUa;
    bool previousCurrentValid;
    bool resting;
    bool seeded;
};

struct BatteryInput {
    bool onlineKnown;
    bool online;
    bool capabilityKnown;
    bool sink;
    uint32_t maxCurrentUa;
    uint32_t voltageUv;
    uint64_t sampledAtMs;
};

struct BatteryChargeLimits {
    uint32_t chargeVoltageUv;
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
};

struct BatteryChargerCapabilities {
    /* Hardware enforces precharge, termination and battery protection autonomously. */
    bool autonomousCharging;
    struct BatteryChargeLimits fixedLimits; /* Guaranteed ceilings for setEnabled. */
    /* Lowest programmable nonzero limits. Never round an external ceiling up. */
    uint32_t minChargeCurrentUa;
    uint32_t minChargeVoltageUv;
};

enum BatteryChargeStage {
    BATTERY_STAGE_IDLE = 0, 
    BATTERY_STAGE_PRECHARGE, 
    BATTERY_STAGE_ACTIVE, 
    BATTERY_STAGE_DONE,
};

struct BatteryRelationship {
    uint32_t batteryId;
    uint32_t expectedId[BATTERY_ROLE_COUNT]; /* Zero means no explicit reference. */
};

struct BatteryChargerFeedback {
    bool valid; /* Includes a trustworthy fault assessment, not merely CHG enable. */
    bool fault;
    bool inputPowerNotGood; /* The charger reports that input power is outside its power-good condition. */
    enum BatteryChargeStage stage;
    uint64_t sampledAtMs;
    uint32_t validFields; /* Zero with valid=true is the legacy complete report. */
};

enum BatteryFeedbackField {
    BATTERY_FEEDBACK_STAGE = 1U << 0,
    BATTERY_FEEDBACK_FAULT = 1U << 1,
    BATTERY_FEEDBACK_POWER_GOOD = 1U << 2,
};

static inline uint32_t BatteryFeedbackFields(const struct BatteryChargerFeedback *feedback)
{
    if (feedback->validFields != 0) {
        return feedback->validFields;
    }
    return feedback->valid ? BATTERY_FEEDBACK_STAGE | BATTERY_FEEDBACK_FAULT | BATTERY_FEEDBACK_POWER_GOOD : 0;
}

enum BatteryChargeState {
    BATTERY_CHARGE_NO_INPUT = 0, 
    BATTERY_CHARGE_WAIT_READY, 
    BATTERY_CHARGE_PRECHARGE,
    BATTERY_CHARGE_NORMAL, 
    BATTERY_CHARGE_TOP_OFF, 
    BATTERY_CHARGE_FULL_WAIT,
    BATTERY_CHARGE_INHIBITED,
};

enum BatteryChargeReason {
    BATTERY_REASON_NONE = 0, 
    BATTERY_REASON_NO_INPUT, 
    BATTERY_REASON_DATA,
    BATTERY_REASON_NO_BATTERY, 
    BATTERY_REASON_INPUT, 
    BATTERY_REASON_COLD,
    BATTERY_REASON_HOT, 
    BATTERY_REASON_HEALTH, 
    BATTERY_REASON_FAULT,
    BATTERY_REASON_UNDERVOLTAGE, 
    BATTERY_REASON_OVERVOLTAGE,
    BATTERY_REASON_PRECHARGE_TIMEOUT, 
    BATTERY_REASON_CHARGE_TIMEOUT,
    BATTERY_REASON_USER, 
    BATTERY_REASON_ACTUATOR,
    BATTERY_REASON_LIMIT_UNSUPPORTED,
};

/* Zero limit means no additional constraint. Disable is explicit, never ICHG=0. */
struct BatteryLimitRequest {
    bool disable;
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
    uint32_t voltageUv;
};

struct BatteryChargePlan {
    enum BatteryChargeState state;
    enum BatteryChargeReason reason;
    bool enable;
    uint32_t chargeCurrentUa;
    uint32_t inputCurrentUa;
    uint32_t voltageUv;
    uint32_t prechargeCurrentUa;
    uint32_t terminationCurrentUa;
    uint32_t rechargeDropUv;
};

struct BatteryChargeController {
    uint64_t chargeSinceMs;
    uint64_t prechargeSinceMs;
    uint64_t topOffSinceMs;
    uint64_t previousMs;
    bool chargingSession;
    bool precharging;
    bool approachingFull;
    bool topOff;
    bool full;
    bool temperatureSeen;
    bool faultFeedbackSeen;
    enum BatteryChargeReason temperatureBlock;
    enum BatteryChargeReason timeout;
};

int32_t BatteryProfileValidate(const struct BatteryProfile *profile);
int32_t BatteryStandardProfileValidate(const struct BatteryProfile *profile);
int32_t BatteryEstimatorProfileValidate(const struct BatteryProfile *profile, enum BatteryEstimatorMode mode);
int32_t BatteryProfileOcvSoc(const struct BatteryProfile *profile, int32_t voltageUv, int32_t *socPermille);
void BatteryEstimatorReset(struct BatteryEstimator *estimator);
int32_t BatteryEstimatorUpdate(struct BatteryEstimator *estimator, const struct BatteryProfile *profile,
    enum BatteryEstimatorMode mode, const struct BatterySnapshot *sample, uint64_t nowMs);
void BatteryChargeControllerReset(struct BatteryChargeController *controller);
int32_t BatteryChargeEvaluate(struct BatteryChargeController *controller, const struct BatteryProfile *profile,
    const struct BatterySnapshot *sample, const struct BatteryInput *input,
    const struct BatteryChargerFeedback *charger, const struct BatteryLimitRequest *request,
    uint64_t nowMs, struct BatteryChargePlan *plan);

#endif
