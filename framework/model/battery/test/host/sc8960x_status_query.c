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

#include <inttypes.h>
#include <stdio.h>

#include "hdf_io_service_if.h"
#include "sc8960x_charger.h"

static int32_t ReadRegister(struct HdfIoService *service, uint32_t address, uint32_t *value)
{
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    struct HdfSBuf *reply = HdfSbufObtainDefaultSize();
    int32_t result = HDF_ERR_MALLOC_FAIL;
    uint32_t version;

    if (request != NULL && reply != NULL) {
        if (!HdfSbufWriteUint32(request, SC8960X_HDF_VERSION) || !HdfSbufWriteUint32(request, address)) {
            result = HDF_ERR_IO;
        } else {
            result = service->dispatcher->Dispatch(&service->object, SC8960X_READ_REGISTER, request, reply);
            if (result == HDF_SUCCESS &&
                (!HdfSbufReadUint32(reply, &version) || version != SC8960X_HDF_VERSION ||
                !HdfSbufReadUint32(reply, value))) {
                result = HDF_ERR_IO;
            }
        }
    }
    if (request != NULL) {
        HdfSbufRecycle(request);
    }
    if (reply != NULL) {
        HdfSbufRecycle(reply);
    }
    return result;
}

int main(void)
{
    enum { INPUT = 0x00, POWER = 0x01, INPUT_VOLTAGE = 0x06, STATUS = 0x08, DPM = 0x0a };
    const uint32_t registers[] = {INPUT, POWER, INPUT_VOLTAGE, STATUS, DPM};
    uint32_t values[DPM + 1] = {0};
    struct HdfIoService *service = HdfIoServiceBind(SC8960X_HDF_SERVICE);
    if (service == NULL) {
        fprintf(stderr, "Cannot open /dev/%s\n", SC8960X_HDF_SERVICE);
        return 1;
    }
    for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); ++i) {
        const uint32_t address = registers[i];
        int32_t result = ReadRegister(service, address, &values[address]);
        if (result != HDF_SUCCESS) {
            fprintf(stderr, "Reading REG%02" PRIX32 " failed (%" PRId32 ")\n", address, result);
            HdfIoServiceRecycle(service);
            return 2;
        }
        printf("REG%02" PRIX32 "=0x%02" PRIx32 "\n", address, values[address]);
    }
    HdfIoServiceRecycle(service);

    printf("VBUS_GD=%u PG_STAT=%u CHRG_STAT=%u HIZ=%u CHG_CONFIG=%u OTG=%u\n",
        (values[DPM] >> 7) & 1U, (values[STATUS] >> 2) & 1U, (values[STATUS] >> 3) & 3U,
        (values[INPUT] >> 7) & 1U, (values[POWER] >> 4) & 1U, (values[POWER] >> 5) & 1U);
    printf("VINDPM_STAT=%u IINDPM_STAT=%u VINDPM_MV=%u IINLIM_MA=%u\n",
        (values[DPM] >> 6) & 1U, (values[DPM] >> 5) & 1U,
        3900U + (values[INPUT_VOLTAGE] & 0x0fU) * 100U, 100U + (values[INPUT] & 0x1fU) * 100U);
    return 0;
}
