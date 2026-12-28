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

#ifndef HDF_BATTERY_MANAGEMENT_PROTOCOL_H
#define HDF_BATTERY_MANAGEMENT_PROTOCOL_H

#include "hdf_battery_management.h"

/* Zero limits remove additional constraints. A zero-initialized request clears them all. */
static inline bool BatteryWriteLimitRequest(struct HdfSBuf *buf, const struct BatteryLimitRequest *request)
{
    return request != NULL && HdfSbufWriteUint32(buf, HDF_BATTERY_VERSION) &&
        HdfSbufWriteUint32(buf, request->disable) && HdfSbufWriteUint32(buf, request->chargeCurrentUa) &&
        HdfSbufWriteUint32(buf, request->inputCurrentUa) && HdfSbufWriteUint32(buf, request->voltageUv);
}

static inline bool BatteryWriteChargePlan(struct HdfSBuf *buf, const struct BatteryChargePlan *p)
{
    return HdfSbufWriteUint32(buf, p->state) && HdfSbufWriteUint32(buf, p->reason) &&
        HdfSbufWriteUint32(buf, p->enable) && HdfSbufWriteUint32(buf, p->chargeCurrentUa) &&
        HdfSbufWriteUint32(buf, p->inputCurrentUa) && HdfSbufWriteUint32(buf, p->voltageUv) &&
        HdfSbufWriteUint32(buf, p->prechargeCurrentUa) && HdfSbufWriteUint32(buf, p->terminationCurrentUa) &&
        HdfSbufWriteUint32(buf, p->rechargeDropUv);
}

/* GET_MANAGEMENT requests contain uint32 HDF_BATTERY_VERSION. */
static inline bool BatteryWriteManagementStatus(struct HdfSBuf *buf, const struct BatteryManagementStatus *s)
{
    return HdfSbufWriteUint32(buf, HDF_BATTERY_VERSION) && HdfSbufWriteUint32(buf, s->mode) &&
        HdfSbufWriteUint32(buf, s->estimate.valid) && HdfSbufWriteInt32(buf, s->estimate.socPermille) &&
        HdfSbufWriteInt32(buf, s->estimate.displayPercent) && HdfSbufWriteUint32(buf, s->estimate.source) &&
        HdfSbufWriteUint32(buf, s->estimate.unknownInterval) && BatteryWriteChargePlan(buf, &s->requested) &&
        HdfSbufWriteUint32(buf, s->appliedKnown) && BatteryWriteChargePlan(buf, &s->applied) &&
        HdfSbufWriteInt32(buf, s->applyError) && HdfSbufWriteUint64(buf, s->sampledAtMs);
}
#endif
