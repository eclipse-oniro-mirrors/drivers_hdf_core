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

/* In-memory teaching driver. Replace the virtual register access when porting. */
#include "fuelgauge_template.h"
#include "battery_config_parser.h"
#include "battery_units.h"
#include "device_resource_if.h"
#include "hdf_battery_manager.h"
#include "osal_mem.h"

#define EXAMPLE_GAUGE_ID 0x51U

static int32_t GaugeProbe(const struct DeviceResourceNode *node, struct ExampleGauge *chip)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    struct BatteryDeviceConfig device;
    struct BatteryI2cConfig bus;
    struct BatteryCellConfig cell;
    if (r == NULL || r->GetNodeByRefAttr == NULL ||
        BatteryParseDeviceConfig(node, &device) != HDF_SUCCESS ||
        BatteryParseI2cConfig(node, true, &bus) != HDF_SUCCESS ||
        BatteryParseCellConfig(r->GetNodeByRefAttr(node, "batteryRef"), &cell) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (!device.enableSampling) {
        return HDF_ERR_NOT_SUPPORT;
    }
    if (bus.chipId != EXAMPLE_GAUGE_ID || strcmp(device.chipName, "VirtualGauge") != 0) {
        return HDF_ERR_INVALID_OBJECT;
    }
    /* BatteryParseCellConfig checked capacity range and the technology length. */
    chip->fullCapacityUah = (int32_t)cell.fullCapacityMah * 1000;
    memcpy(chip->technology, cell.technology, strlen(cell.technology) + 1);
    chip->registers = (struct ExampleGaugeRegisters){
        .present = true, .socPermille = 653, .voltageMv = 3890,
        .dischargeMa = 240, .temperatureDeciC = 250,
    };
    return HDF_SUCCESS;
}

static int32_t GaugePrepare(void *context)
{
    struct ExampleGauge *chip = context;
    ++chip->preparations;
    /* Model a first conversion that completes before the next scheduled
     * attempt. A real driver checks the provider or conversion-ready flag. */
    if (!chip->conversionStarted) {
        chip->conversionStarted = true;
        return HDF_ERR_DEVICE_BUSY;
    }
    return chip->ioError ? HDF_ERR_IO : HDF_SUCCESS;
}

static int32_t GaugeRead(void *context, struct BatteryDeviceSample *sample)
{
    struct ExampleGauge *chip = context;
    struct BatterySnapshot *s = &sample->snapshot;
    struct ExampleGaugeRegisters raw;
    if (chip->suspended) {
        return HDF_ERR_DEVICE_BUSY;
    }
    ++chip->reads;
    if (chip->ioError) {
        return HDF_ERR_IO;
    }
    raw = chip->registers;
    s->present = raw.present;
    s->validMask = BATTERY_PRESENT;
    if (!raw.present) {
        return HDF_SUCCESS; /* Keep detecting insertion. No inferred 0% SOC. */
    }
    s->voltageUv = (int32_t)raw.voltageMv * 1000;
    s->currentUa = -(int32_t)raw.dischargeMa * 1000;
    s->temperatureDeciC = raw.temperatureDeciC;
    s->fullCapacityUah = chip->fullCapacityUah;
    memcpy(s->technology, chip->technology, sizeof(s->technology));
    s->validMask |= BATTERY_VOLTAGE | BATTERY_CURRENT | BATTERY_TEMPERATURE |
        BATTERY_FULL_CAPACITY | BATTERY_TECHNOLOGY;

    /* An invalid SOC does not erase valid independent measurements.
     * Convert from the original permille before rounding for the display. */
    if (BatteryCapacityToPercent(raw.socPermille, 1000, &s->capacityPercent) == HDF_SUCCESS) {
        s->remainingCapacityUah = (chip->fullCapacityUah / 1000) * raw.socPermille;
        s->validMask |= BATTERY_CAPACITY | BATTERY_REMAINING_CAPACITY;
    }
    return HDF_SUCCESS;
}

static int32_t GaugeCalibrateFull(void *context)
{
    struct ExampleGauge *chip = context;
    if (!chip->registers.present || chip->suspended || chip->ioError) {
        return HDF_ERR_IO;
    }
    ++chip->calibrations;
    chip->registers.socPermille = 1000;
    return HDF_SUCCESS;
}

static int32_t GaugeSuspend(void *context)
{
    struct ExampleGauge *chip = context;
    chip->suspended = true;
    return HDF_SUCCESS;
}

static int32_t GaugeResume(void *context)
{
    struct ExampleGauge *chip = context;
    chip->suspended = false;
    return HDF_SUCCESS;
}

static const struct BatteryOps g_gaugeSampling = {
    .prepare = GaugePrepare,
    .read = GaugeRead,
    .calibrateFull = GaugeCalibrateFull,
    .suspend = GaugeSuspend,
    .resume = GaugeResume,
};

static int32_t GaugeInit(struct HdfDeviceObject *device)
{
    struct ExampleGauge *chip;
    int32_t ret;
    if (device == NULL || device->priv != NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    chip = OsalMemCalloc(sizeof(*chip));
    if (chip == NULL) {
        return HDF_ERR_MALLOC_FAIL;
    }
    ret = GaugeProbe(device->property, chip);
    if (ret == HDF_SUCCESS) {
        /* The worker may run as soon as registration succeeds. All callback
         * dependencies must already exist. prepare replaces BatteryDeviceReady. */
        ret = BatteryRegister(BATTERY_GAUGE, device->property, &g_gaugeSampling, chip);
    }
    if (ret != HDF_SUCCESS) {
        OsalMemFree(chip);
        return ret;
    }
    device->priv = chip;
    return HDF_SUCCESS;
}

static void GaugeRelease(struct HdfDeviceObject *device)
{
    struct ExampleGauge *chip;
    if (device == NULL || device->priv == NULL) {
        return;
    }
    chip = device->priv;
    BatteryUnregister(BATTERY_GAUGE, chip);
    device->priv = NULL;
    OsalMemFree(chip);
}

static struct HdfDriverEntry g_exampleGaugeEntry = {
    .moduleVersion = 1,
    .moduleName = "HDF_EXAMPLE_GAUGE",
    .Init = GaugeInit,
    .Release = GaugeRelease,
};
HDF_INIT(g_exampleGaugeEntry);
