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

#ifndef HDF_BATTERY_PROTOCOL_H
#define HDF_BATTERY_PROTOCOL_H

#include "hdf_sbuf.h"

/* Shared wire ABI with drivers/peripheral/battery/interfaces/hdi_service.
 * Keep command IDs, field bits, units and serialization order stable. Append
 * snapshot extensions and update both repositories and compatibility tests
 * together. C struct layout is not the wire format. */
#ifdef __cplusplus
extern "C" {
#endif

#define HDF_BATTERY_SERVICE "hdf_battery"
#define HDF_BATTERY_VERSION 2U
/* GET_SNAPSHOT request versions are appended in order so older peers can use the prefix. */
#define HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION 3U
#define HDF_BATTERY_REMAINING_SNAPSHOT_VERSION 4U
#define HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION 5U
#define HDF_BATTERY_DEVICE_SNAPSHOT_VERSION 6U

static inline uint32_t BatterySnapshotVersionAt(size_t index)
{
    static const uint32_t versions[] = {
        HDF_BATTERY_VERSION, HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION,
        HDF_BATTERY_REMAINING_SNAPSHOT_VERSION, HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION,
        HDF_BATTERY_DEVICE_SNAPSHOT_VERSION,
    };
    return index < sizeof(versions) / sizeof(versions[0]) ? versions[index] : 0;
}

static inline bool BatteryWriteSnapshotRequest(struct HdfSBuf *buf)
{
    size_t index;
    uint32_t version;
    if (buf == NULL) {
        return false;
    }
    for (index = 0; (version = BatterySnapshotVersionAt(index)) != 0; ++index) {
        if (!HdfSbufWriteUint32(buf, version)) {
            return false;
        }
    }
    return true;
}

#define HDF_BATTERY_GET_SNAPSHOT 1
#define HDF_BATTERY_GET_MANAGEMENT 2

/* Field requests contain uint32 HDF_BATTERY_VERSION. Successful replies
 * contain the same version followed by one int32 value unless specified. */
#define HDF_BATTERY_GET_CAPACITY_PERCENT 3
#define HDF_BATTERY_GET_VOLTAGE_UV 4
#define HDF_BATTERY_GET_CURRENT_UA 5
#define HDF_BATTERY_GET_TEMPERATURE_DECI_C 6
#define HDF_BATTERY_GET_PRESENT 7
#define HDF_BATTERY_GET_HEALTH 8
#define HDF_BATTERY_GET_STATUS 9
#define HDF_BATTERY_GET_PLUGGED 10
#define HDF_BATTERY_GET_SEQUENCE 11      /* uint64 */
#define HDF_BATTERY_GET_SAMPLED_AT_MS 12 /* uint64 */
#define HDF_BATTERY_GET_CURRENT_AVERAGE_UA 13
#define HDF_BATTERY_GET_FULL_CAPACITY_UAH 14
#define HDF_BATTERY_GET_TECHNOLOGY 15 /* HdfSBuf string */
#define HDF_BATTERY_GET_REMAINING_CAPACITY_UAH 16
#define HDF_BATTERY_GET_PLUGGED_MAX_CURRENT_UA 17
#define HDF_BATTERY_GET_PLUGGED_MAX_VOLTAGE_UV 18

/* uint32 fields in order: version, disable (0 or 1), chargeCurrentUa,
 * inputCurrentUa, voltageUv. The dispatch return value acknowledges submission. */
#define HDF_BATTERY_SET_CHARGE_LIMITS 19

/* Independent HDI limits. A present zero withdraws only that field and channel.
 * Wire order: version, then (fields, chargeCurrentUa, voltageUv) per channel. */
#define HDF_BATTERY_UPDATE_HDI_LIMITS 20
#define HDF_BATTERY_LIMIT_CURRENT (1U << 0)
#define HDF_BATTERY_LIMIT_VOLTAGE (1U << 1)
#define HDF_BATTERY_MAX_CURRENT_UA 10000000U
#define HDF_BATTERY_MAX_VOLTAGE_UV 4500000U

enum BatteryLimitChannel {
    HDF_BATTERY_LIMIT_DEFAULT = 0,
    HDF_BATTERY_LIMIT_SC,
    HDF_BATTERY_LIMIT_BUCK,
    HDF_BATTERY_LIMIT_CHANNELS,
};

struct BatteryChannelLimit {
    uint32_t fields;
    uint32_t chargeCurrentUa;
    uint32_t voltageUv;
};

struct BatteryHdiLimits {
    struct BatteryChannelLimit channel[HDF_BATTERY_LIMIT_CHANNELS];
};

static inline bool BatteryHdiLimitsValid(const struct BatteryHdiLimits *limits)
{
    uint32_t fields = 0;
    int i;
    if (limits == NULL) {
        return false;
    }
    for (i = 0; i < HDF_BATTERY_LIMIT_CHANNELS; ++i) {
        const struct BatteryChannelLimit *entry = &limits->channel[i];
        if (entry->chargeCurrentUa > HDF_BATTERY_MAX_CURRENT_UA || entry->voltageUv > HDF_BATTERY_MAX_VOLTAGE_UV ||
            (entry->chargeCurrentUa && !(entry->fields & HDF_BATTERY_LIMIT_CURRENT)) ||
            (entry->voltageUv && !(entry->fields & HDF_BATTERY_LIMIT_VOLTAGE))) {
            return false;
        }
        fields |= entry->fields;
    }
    return fields != 0 && !(fields & ~(HDF_BATTERY_LIMIT_CURRENT | HDF_BATTERY_LIMIT_VOLTAGE));
}

static inline bool BatteryWriteHdiLimits(struct HdfSBuf *buf, const struct BatteryHdiLimits *limits)
{
    int i;
    if (buf == NULL || !BatteryHdiLimitsValid(limits) || !HdfSbufWriteUint32(buf, HDF_BATTERY_VERSION)) {
        return false;
    }
    for (i = 0; i < HDF_BATTERY_LIMIT_CHANNELS; ++i) {
        const struct BatteryChannelLimit *entry = &limits->channel[i];
        if (!HdfSbufWriteUint32(buf, entry->fields) || !HdfSbufWriteUint32(buf, entry->chargeCurrentUa) ||
            !HdfSbufWriteUint32(buf, entry->voltageUv)) {
            return false;
        }
    }
    return true;
}

#define HDF_BATTERY_EVENT_CHANGED 1U
#define BATTERY_TECHNOLOGY_SIZE 32U

/* Private wire enums: never cast these directly to HDI or Linux enums. */
enum BatteryManagementMode {
    BATTERY_MANAGEMENT_OBSERVE = 0,
    BATTERY_MANAGEMENT_CONTROL = 1,
};

enum BatteryStatus {
    HDF_BATTERY_STATUS_UNKNOWN = 0,
    HDF_BATTERY_STATUS_CHARGING,
    HDF_BATTERY_STATUS_DISCHARGING,
    HDF_BATTERY_STATUS_NOT_CHARGING,
    HDF_BATTERY_STATUS_FULL,
};

enum BatteryHealth {
    HDF_BATTERY_HEALTH_UNKNOWN = 0,
    HDF_BATTERY_HEALTH_GOOD,
    HDF_BATTERY_HEALTH_OVERHEAT,
    HDF_BATTERY_HEALTH_OVERVOLTAGE,
    HDF_BATTERY_HEALTH_COLD,
    HDF_BATTERY_HEALTH_DEAD,
};

enum BatteryPlug {
    HDF_BATTERY_PLUG_NONE = 0,
    HDF_BATTERY_PLUG_AC,
    HDF_BATTERY_PLUG_USB,
    HDF_BATTERY_PLUG_WIRELESS,
};

enum BatteryField {
    BATTERY_CAPACITY = 1U << 0,
    BATTERY_VOLTAGE = 1U << 1,
    BATTERY_CURRENT = 1U << 2,
    BATTERY_TEMPERATURE = 1U << 3,
    BATTERY_PRESENT = 1U << 4,
    BATTERY_HEALTH = 1U << 5,
    BATTERY_STATUS = 1U << 6,
    BATTERY_PLUG = 1U << 7,
    BATTERY_CURRENT_AVERAGE = 1U << 8,
    BATTERY_FULL_CAPACITY = 1U << 9,
    BATTERY_TECHNOLOGY = 1U << 10,
    BATTERY_REMAINING_CAPACITY = 1U << 11,
    BATTERY_INPUT_LIMITS = 1U << 12,
};

#define BATTERY_GAUGE_V2_FIELDS 0x3fU
#define BATTERY_CHARGER_V2_FIELDS (BATTERY_STATUS | BATTERY_PLUG)
#define BATTERY_V2_FIELDS (BATTERY_GAUGE_V2_FIELDS | BATTERY_CHARGER_V2_FIELDS)
#define BATTERY_GAUGE_V3_FIELDS \
    (BATTERY_GAUGE_V2_FIELDS | BATTERY_CURRENT_AVERAGE | BATTERY_FULL_CAPACITY | BATTERY_TECHNOLOGY)
#define BATTERY_V3_FIELDS (BATTERY_GAUGE_V3_FIELDS | BATTERY_CHARGER_V2_FIELDS)
#define BATTERY_GAUGE_FIELDS (BATTERY_GAUGE_V3_FIELDS | BATTERY_REMAINING_CAPACITY)
#define BATTERY_V4_FIELDS (BATTERY_GAUGE_FIELDS | BATTERY_CHARGER_V2_FIELDS)
#define BATTERY_CHARGER_SENSOR_FIELDS (BATTERY_TEMPERATURE | BATTERY_HEALTH)
#define BATTERY_CHARGER_FIELDS (BATTERY_CHARGER_V2_FIELDS | BATTERY_CHARGER_SENSOR_FIELDS | BATTERY_INPUT_LIMITS)
#define BATTERY_ALL_FIELDS (BATTERY_GAUGE_FIELDS | BATTERY_CHARGER_FIELDS)

enum BatteryRole {
    BATTERY_GAUGE = 0,
    BATTERY_CHARGER,
    BATTERY_ROLE_COUNT,
};

enum BatteryDeviceState {
    BATTERY_DEVICE_UNKNOWN = 0, /* Pre-v6 peer. */
    BATTERY_DEVICE_EMPTY,
    BATTERY_DEVICE_REGISTERED,
    BATTERY_DEVICE_READY,
    BATTERY_DEVICE_SUSPENDED,
    BATTERY_DEVICE_OFFLINE,
    BATTERY_DEVICE_ERROR,
    BATTERY_DEVICE_STALE,
};

enum BatteryDeviceCapability {
    BATTERY_CAP_SAMPLE = 1U << 0,
    BATTERY_CAP_CALIBRATE_FULL = 1U << 1,
    BATTERY_CAP_TEMPERATURE = 1U << 2,
    BATTERY_CAP_FEEDBACK = 1U << 3,
    BATTERY_CAP_CONTROL = 1U << 4,
    BATTERY_CAP_HEALTH_CHECK = 1U << 5,
};

struct BatteryDeviceInfo {
    uint32_t deviceId; /* HCS identity, zero when the slot is empty. */
    uint32_t state;
    uint32_t capabilities;
};

struct BatterySnapshot {
    uint32_t validMask; /* Unset bit means unavailable, NOT a valid zero. */
    int32_t capacityPercent; /* 0..100 */
    int32_t voltageUv;
    int32_t currentUa; /* Positive: into battery; negative: discharging. */
    int32_t temperatureDeciC;
    int32_t present; /* 0 or 1 */
    int32_t health; /* enum BatteryHealth */
    int32_t status; /* enum BatteryStatus */
    int32_t plugged; /* enum BatteryPlug */
    uint64_t sequence; /* Kernel state revision; compare only within one service connection. */
    uint64_t sampledAtMs; /* CLOCK_BOOTTIME milliseconds of the oldest included role sample. */
    int32_t currentAverageUa;
    int32_t fullCapacityUah;
    char technology[BATTERY_TECHNOLOGY_SIZE];
    int32_t remainingCapacityUah;
    int32_t pluggedMaxCurrentUa; /* Board input current ceiling. Zero when input is offline. */
    int32_t pluggedMaxVoltageUv; /* Board nominal input voltage. Zero when input is offline. */
    struct BatteryDeviceInfo devices[BATTERY_ROLE_COUNT];
};

static inline bool BatterySnapshotValid(const struct BatterySnapshot *s)
{
    return s != NULL && (s->validMask & ~BATTERY_ALL_FIELDS) == 0 &&
        (!(s->validMask & BATTERY_CAPACITY) || (s->capacityPercent >= 0 && s->capacityPercent <= 100)) &&
        (!(s->validMask & BATTERY_PRESENT) || (s->present == 0 || s->present == 1)) &&
        (!(s->validMask & BATTERY_HEALTH) ||
            (s->health >= HDF_BATTERY_HEALTH_UNKNOWN && s->health <= HDF_BATTERY_HEALTH_DEAD)) &&
        (!(s->validMask & BATTERY_STATUS) ||
            (s->status >= HDF_BATTERY_STATUS_UNKNOWN && s->status <= HDF_BATTERY_STATUS_FULL)) &&
        (!(s->validMask & BATTERY_PLUG) ||
            (s->plugged >= HDF_BATTERY_PLUG_NONE && s->plugged <= HDF_BATTERY_PLUG_WIRELESS)) &&
        (!(s->validMask & BATTERY_FULL_CAPACITY) || s->fullCapacityUah > 0) &&
        (!(s->validMask & BATTERY_REMAINING_CAPACITY) ||
            ((s->validMask & BATTERY_FULL_CAPACITY) &&
            s->remainingCapacityUah >= 0 && s->remainingCapacityUah <= s->fullCapacityUah)) &&
        (!(s->validMask & BATTERY_INPUT_LIMITS) ||
            (s->pluggedMaxCurrentUa >= 0 && s->pluggedMaxVoltageUv >= 0)) &&
        (!(s->validMask & BATTERY_TECHNOLOGY) ||
            (s->technology[0] != '\0' && memchr(s->technology, '\0', sizeof(s->technology)) != NULL));
}

static inline uint32_t BatterySnapshotFields(uint32_t version)
{
    switch (version) {
        case HDF_BATTERY_VERSION:
            return BATTERY_V2_FIELDS;
        case HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION:
            return BATTERY_V3_FIELDS;
        case HDF_BATTERY_REMAINING_SNAPSHOT_VERSION:
            return BATTERY_V4_FIELDS;
        case HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION:
        case HDF_BATTERY_DEVICE_SNAPSHOT_VERSION:
            return BATTERY_ALL_FIELDS;
        default:
            return 0;
    }
}

/* GET_MANAGEMENT starts with two uint32 values. Clients checking the mode
 * do not need the remaining driver diagnostics. */
static inline bool BatteryReadControlMode(struct HdfSBuf *buf, bool *control)
{
    uint32_t version, mode;
    if (buf == NULL || control == NULL || !HdfSbufReadUint32(buf, &version) || version != HDF_BATTERY_VERSION ||
        !HdfSbufReadUint32(buf, &mode) || (mode != BATTERY_MANAGEMENT_OBSERVE && mode != BATTERY_MANAGEMENT_CONTROL)) {
        return false;
    }
    *control = mode == BATTERY_MANAGEMENT_CONTROL;
    return true;
}

/* Field-wise encoding avoids depending on compiler padding or pointer size. */
static inline bool BatteryWriteSnapshot(struct HdfSBuf *buf, const struct BatterySnapshot *s, uint32_t version)
{
    uint32_t fields = BatterySnapshotFields(version);
    if (buf == NULL || !BatterySnapshotValid(s) || fields == 0 ||
        !HdfSbufWriteUint32(buf, version) ||
        !HdfSbufWriteUint32(buf, s->validMask & fields) ||
        !HdfSbufWriteInt32(buf, s->capacityPercent) || !HdfSbufWriteInt32(buf, s->voltageUv) ||
        !HdfSbufWriteInt32(buf, s->currentUa) || !HdfSbufWriteInt32(buf, s->temperatureDeciC) ||
        !HdfSbufWriteInt32(buf, s->present) || !HdfSbufWriteInt32(buf, s->health) ||
        !HdfSbufWriteInt32(buf, s->status) || !HdfSbufWriteInt32(buf, s->plugged) ||
        !HdfSbufWriteUint64(buf, s->sequence) || !HdfSbufWriteUint64(buf, s->sampledAtMs)) {
        return false;
    }
    if (version >= HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION &&
        (!HdfSbufWriteInt32(buf, s->currentAverageUa) || !HdfSbufWriteInt32(buf, s->fullCapacityUah) ||
        !HdfSbufWriteString(buf, (s->validMask & BATTERY_TECHNOLOGY) ? s->technology : ""))) {
        return false;
    }
    if (version >= HDF_BATTERY_REMAINING_SNAPSHOT_VERSION && !HdfSbufWriteInt32(buf, s->remainingCapacityUah)) {
        return false;
    }
    if (version >= HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION &&
        (!HdfSbufWriteInt32(buf, s->pluggedMaxCurrentUa) || !HdfSbufWriteInt32(buf, s->pluggedMaxVoltageUv))) {
        return false;
    }
    if (version >= HDF_BATTERY_DEVICE_SNAPSHOT_VERSION) {
        int role;
        for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
            const struct BatteryDeviceInfo *device = &s->devices[role];
            if (!HdfSbufWriteUint32(buf, device->deviceId) || !HdfSbufWriteUint32(buf, device->state) ||
                !HdfSbufWriteUint32(buf, device->capabilities)) {
                return false;
            }
        }
    }
    return true;
}

static inline bool BatteryReadExtendedFields(struct HdfSBuf *buf, struct BatterySnapshot *s)
{
    const char *technology;
    size_t length;
    if (!HdfSbufReadInt32(buf, &s->currentAverageUa) || !HdfSbufReadInt32(buf, &s->fullCapacityUah)) {
        return false;
    }
    technology = HdfSbufReadString(buf);
    if (technology == NULL) {
        return false;
    }
    length = strlen(technology);
    if (length >= sizeof(s->technology)) {
        return false;
    }
    memcpy(s->technology, technology, length + 1);
    return true;
}

static inline bool BatteryReadSnapshot(struct HdfSBuf *buf, struct BatterySnapshot *s)
{
    uint32_t version = 0;
    uint32_t fields;
    struct BatterySnapshot tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (buf == NULL || s == NULL || !HdfSbufReadUint32(buf, &version)) {
        return false;
    }
    fields = BatterySnapshotFields(version);
    if (fields == 0 || !HdfSbufReadUint32(buf, &tmp.validMask) || (tmp.validMask & ~fields) ||
        !HdfSbufReadInt32(buf, &tmp.capacityPercent) || !HdfSbufReadInt32(buf, &tmp.voltageUv) ||
        !HdfSbufReadInt32(buf, &tmp.currentUa) || !HdfSbufReadInt32(buf, &tmp.temperatureDeciC) ||
        !HdfSbufReadInt32(buf, &tmp.present) || !HdfSbufReadInt32(buf, &tmp.health) ||
        !HdfSbufReadInt32(buf, &tmp.status) || !HdfSbufReadInt32(buf, &tmp.plugged) ||
        !HdfSbufReadUint64(buf, &tmp.sequence) || !HdfSbufReadUint64(buf, &tmp.sampledAtMs) ||
        (version >= HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION && !BatteryReadExtendedFields(buf, &tmp)) ||
        (version >= HDF_BATTERY_REMAINING_SNAPSHOT_VERSION &&
            !HdfSbufReadInt32(buf, &tmp.remainingCapacityUah)) ||
        (version >= HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION &&
            (!HdfSbufReadInt32(buf, &tmp.pluggedMaxCurrentUa) ||
            !HdfSbufReadInt32(buf, &tmp.pluggedMaxVoltageUv))) ||
        !BatterySnapshotValid(&tmp)) {
        return false;
    }
    if (version >= HDF_BATTERY_DEVICE_SNAPSHOT_VERSION) {
        int role;
        for (role = 0; role < BATTERY_ROLE_COUNT; ++role) {
            struct BatteryDeviceInfo *device = &tmp.devices[role];
            if (!HdfSbufReadUint32(buf, &device->deviceId) || !HdfSbufReadUint32(buf, &device->state) ||
                !HdfSbufReadUint32(buf, &device->capabilities) ||
                device->state < BATTERY_DEVICE_EMPTY || device->state > BATTERY_DEVICE_STALE ||
                (device->state == BATTERY_DEVICE_EMPTY) != (device->deviceId == 0)) {
                return false;
            }
        }
    }
    *s = tmp;
    return true;
}

#ifdef __cplusplus
}
#endif
#endif
