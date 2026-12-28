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

#include <assert.h>
#include <pthread.h>
#include <securec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battery_platform.c"
#include "battery_device_manager.c"
#include "hdf_battery_manager.c"
#undef HDF_LOG_TAG
#include "hdf_battery_service.c"
#undef HDF_LOG_TAG
#include "sc8960x_core.c"
#include "sc8960x_watchdog.c"
#undef HDF_LOG_TAG
#include "sc8960x_hdf.c"
#include "battery_config_parser.h"
#include "sc8960x_platform_config.h"
#include "device_resource_if.h"
#include "hcs_blob_if.h"
#include "hcs_parser.h"

static uint8_t regs[SC8960X_REGISTER_COUNT];
static int opens, writes, transfers, faultReads, pmicCount, pmicWrites;
static int statusReads, pmicReads;
static int failAt, failPmicRead, failPsy, psyRegistrations;
static bool ignoreChargeEnable;
static struct Sc8960x *psyChip;
struct Sc8960xPmic { uint32_t disabled; };

#ifdef SC8960X_TYPEC_EXTCON
static int32_t typecSinkState = HDF_ERR_NOT_SUPPORT;
static enum Sc8960xUsbSource usbSource;
static unsigned int usbMaxCurrentMa;
static int sinkReads, sourceReads;

int32_t Sc8960xTypecStart(void *owner, struct Sc8960xTypec **out)
{
    assert(owner != NULL);
    assert(out != NULL);
    *out = NULL;
    return HDF_SUCCESS;
}

void Sc8960xTypecStop(struct Sc8960xTypec *typec)
{
    assert(typec == NULL);
}

int32_t Sc8960xTypecGetSink(void)
{
    ++sinkReads;
    return typecSinkState;
}

enum Sc8960xUsbSource Sc8960xUsbGetSource(unsigned int *maxCurrentMa)
{
    ++sourceReads;
    *maxCurrentMa = usbMaxCurrentMa;
    return usbSource;
}
#endif

errno_t strcpy_s(char *dest, size_t size, const char *src)
{
    if (src == NULL || dest == NULL || strlen(src) >= size) { return EINVAL; }
    strcpy(dest, src);
    return EOK;
}
int32_t OsalMutexInit(struct OsalMutex *mutex)
{
    mutex->realMutex = malloc(sizeof(pthread_mutex_t));
    assert(mutex->realMutex);
    return pthread_mutex_init(mutex->realMutex, NULL);
}
int32_t OsalMutexLock(struct OsalMutex *mutex) { return pthread_mutex_lock(mutex->realMutex); }
int32_t OsalMutexUnlock(struct OsalMutex *mutex) { return pthread_mutex_unlock(mutex->realMutex); }
int32_t OsalMutexDestroy(struct OsalMutex *mutex)
{
    assert(pthread_mutex_destroy(mutex->realMutex) == 0);
    free(mutex->realMutex);
    return HDF_SUCCESS;
}
DevHandle I2cOpen(int16_t bus) { assert(bus == 6); ++opens; return regs; }
void I2cClose(DevHandle handle) { assert(handle == regs); --opens; }
int32_t I2cTransfer(DevHandle handle, struct I2cMsg *messages, int16_t count)
{
    uint8_t reg = messages[0].buf[0];
    assert(handle == regs && messages[0].addr == 0x6b && reg < sizeof(regs));
    if (++transfers == failAt) { return -1; }
    if (count == 2) {
        assert(messages[0].len == 1 && messages[1].len == 1 && messages[1].flags == I2C_FLAG_READ);
        messages[1].buf[0] = regs[reg];
        if (reg == SC_STATUS) { ++statusReads; }
        if (reg == SC_FAULT) { ++faultReads; regs[reg] = 0; }
    } else {
        assert(count == 1 && messages[0].len == 2);
        ++writes;
        regs[reg] = messages[0].buf[1];
        if (ignoreChargeEnable && reg == SC_POWER) {
            regs[reg] &= ~SC_CHG;
        }
    }
    return count;
}
int32_t Sc8960xPmicOpen(struct Sc8960xPmic **pmic)
{
    assert(pmic);
    *pmic = calloc(1, sizeof(**pmic));
    assert(*pmic);
    ++pmicCount;
    return HDF_SUCCESS;
}
void Sc8960xPmicClose(struct Sc8960xPmic *pmic) { if (pmic) { --pmicCount; free(pmic); } }
int32_t Sc8960xPmicSetCharging(struct Sc8960xPmic *pmic, bool enable)
{
    ++pmicWrites;
    pmic->disabled = !enable;
    return HDF_SUCCESS;
}
int32_t Sc8960xPmicRead(struct Sc8960xPmic *pmic, uint32_t *disabled, uint32_t *detection)
{
    ++pmicReads;
    if (failPmicRead) { return HDF_ERR_IO; }
    *disabled = pmic->disabled;
    *detection = 0;
    return HDF_SUCCESS;
}
int32_t Sc8960xPsyRegister(struct Sc8960x *chip)
{
    if (failPsy) { return HDF_ERR_IO; }
    assert(psyChip == NULL);
    psyChip = chip;
    ++psyRegistrations;
    return HDF_SUCCESS;
}
void Sc8960xPsyUnregister(void) { assert(psyChip); psyChip = NULL; --psyRegistrations; }

static const struct DeviceResourceNode *Node(const struct DeviceResourceNode *root, const char *name)
{
    const struct DeviceResourceNode *node =
        DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetNodeByMatchAttr(root, name);
    assert(node);
    return node;
}

static void TestPmicConfig(void)
{
    struct Sc8960xPmicConfig config = g_sc8960xPmicConfig;

    assert(Sc8960xPmicConfigValid(&config));
    assert(strcmp(config.pmicSysconPath, "/soc/aon/spi@400000/pmic@0/syscon@2000") == 0);
    assert(config.pmicChargeDetectReg == 0x23a0 && config.pmicChargeDisableReg == 0x2398);
    config.pmicChargeDetectReg = 0x23a1;
    assert(!Sc8960xPmicConfigValid(&config));
    config.pmicChargeDetectReg = config.pmicChargeDisableReg;
    assert(!Sc8960xPmicConfigValid(&config));
    config.pmicChargeDetectReg = 0;
    assert(!Sc8960xPmicConfigValid(&config));
    config.pmicChargeDisableReg = 0;
    assert(Sc8960xPmicConfigValid(&config));
}

static void ResetRegisters(void)
{
    memset(regs, 0, sizeof(regs));
    regs[SC_ID] = 0x18;
    regs[SC_FAULT] = 0x80;
    failAt = failPmicRead = failPsy = 0;
}
static void CheckChargeRead(struct Sc8960x *chip)
{
    struct Sc8960xChargeState sample, before;
    int beforeWrites = writes, beforePmic = pmicWrites;
    unsigned i;

    regs[SC_INPUT] = 0;
    regs[SC_POWER] = SC_CHG;
    regs[SC_STATUS] = 0x14; /* Fast charge + power good. */
    regs[SC_DPM] = 0x80;
    assert(Sc8960xReadChargeState(chip, &sample) == HDF_SUCCESS);
    assert(sample.inputPresent && sample.powerGood && sample.chargeEnabled &&
        sample.powerPathEnabled && !sample.otgEnabled && sample.chargeStatus == 2);
    assert(writes == beforeWrites && pmicWrites == beforePmic && faultReads == 0 && regs[SC_FAULT] == 0x80);
    before = sample;
    for (i = 1; i <= 4; ++i) {
        failAt = transfers + (int)i;
        assert(Sc8960xReadChargeState(chip, &sample) == HDF_ERR_IO);
        assert(memcmp(&before, &sample, sizeof(sample)) == 0);
    }
    failAt = 0;
    failPmicRead = 1;
    assert(Sc8960xReadChargeState(chip, &sample) == HDF_ERR_IO &&
        memcmp(&before, &sample, sizeof(sample)) == 0);
    failPmicRead = 0;
    assert(Sc8960xReadChargeState(NULL, &sample) == HDF_ERR_INVALID_OBJECT);
    assert(Sc8960xReadChargeState(chip, NULL) == HDF_ERR_INVALID_PARAM);
    assert(writes == beforeWrites && pmicWrites == beforePmic && faultReads == 0);
}

static uint64_t nowMs = 10000;
static int events;
static struct notifier_block *pmNotifier;

int register_pm_notifier(struct notifier_block *notifier)
{
    assert(!pmNotifier);
    pmNotifier = notifier;
    return 0;
}

int unregister_pm_notifier(struct notifier_block *notifier)
{
    assert(pmNotifier == notifier);
    pmNotifier = NULL;
    return 0;
}

static int NotifyPm(unsigned long event)
{
    assert(pmNotifier);
    return pmNotifier->notifier_call(pmNotifier, event, NULL);
}

uint64_t ktime_get_boottime_ns(void) { return nowMs * NSEC_PER_MSEC; }
int32_t HdfDeviceSendEvent(const struct HdfDeviceObject *device, uint32_t id, const struct HdfSBuf *data)
{
    assert(device && data && id == HDF_BATTERY_EVENT_CHANGED);
    ++events;
    return HDF_SUCCESS;
}
static void Sample(void)
{
    (void)cancel_delayed_work_sync(&g_sampleWork);
    g_sampleWork.work.func(&g_sampleWork.work);
}
static struct BatterySnapshot gaugeSample = {.validMask = BATTERY_GAUGE_FIELDS, .capacityPercent = 53,
    .voltageUv = 3819000, .currentUa = 240000, .temperatureDeciC = 200, .present = 1,
    .health = HDF_BATTERY_HEALTH_GOOD, .currentAverageUa = 235000, .fullCapacityUah = 5108000,
    .technology = "Li-poly", .remainingCapacityUah = 2707240};
static int fullCalibrationCalls;
static bool failFullCalibration;

static int32_t GaugeRead(void *context, struct BatteryDeviceSample *sample)
{
    assert(context);
    sample->snapshot = gaugeSample;
    return HDF_SUCCESS;
}

static int32_t GaugeCalibrateFull(void *context)
{
    assert(context);
    ++fullCalibrationCalls;
    if (failFullCalibration) {
        return HDF_ERR_DEVICE_BUSY;
    }
    gaugeSample.capacityPercent = 100;
    gaugeSample.remainingCapacityUah = gaugeSample.fullCapacityUah;
    return HDF_SUCCESS;
}

static const struct BatteryOps gaugeOps = {.read = GaugeRead, .calibrateFull = GaugeCalibrateFull};

static int32_t DispatchBatteryField(struct HdfDeviceIoClient *client, int cmd,
    struct HdfSBuf *request, struct HdfSBuf *reply)
{
    uint32_t version;
    int32_t ret;

    HdfSbufFlush(request);
    HdfSbufFlush(reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    ret = client->device->service->Dispatch(client, cmd, request, reply);
    if (ret == HDF_SUCCESS) {
        assert(HdfSbufReadUint32(reply, &version) && version == HDF_BATTERY_VERSION);
    } else {
        assert(HdfSbufGetDataSize(reply) == 0);
    }
    return ret;
}

static void TestBatteryFieldCommands(struct HdfDeviceObject *service)
{
    struct HdfDeviceIoClient client = {.device = service};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    struct HdfSBuf *reply = HdfSbufObtainDefaultSize();
    struct BatterySnapshot snapshot;
    struct BatterySnapshot original = gaugeSample;
    int32_t value;
    uint64_t metadata;
    const char *technology;

    assert(request && reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(client.device->service->Dispatch(&client, HDF_BATTERY_GET_MANAGEMENT,
        request, reply) == HDF_SUCCESS);
    HdfSbufFlush(request);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    for (int i = 0; i < 4; ++i) {
        assert(HdfSbufWriteUint32(request, 0));
    }
    assert(client.device->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS,
        request, reply) == HDF_ERR_NOT_SUPPORT);
    gaugeSample.currentUa = -240000;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_ALL_FIELDS);
    const struct {
        int cmd;
        int32_t expected;
    } fields[] = {
        {HDF_BATTERY_GET_CAPACITY_PERCENT, snapshot.capacityPercent},
        {HDF_BATTERY_GET_VOLTAGE_UV, snapshot.voltageUv},
        {HDF_BATTERY_GET_CURRENT_UA, snapshot.currentUa},
        {HDF_BATTERY_GET_TEMPERATURE_DECI_C, snapshot.temperatureDeciC},
        {HDF_BATTERY_GET_PRESENT, snapshot.present},
        {HDF_BATTERY_GET_HEALTH, snapshot.health},
        {HDF_BATTERY_GET_STATUS, snapshot.status},
        {HDF_BATTERY_GET_PLUGGED, snapshot.plugged},
        {HDF_BATTERY_GET_CURRENT_AVERAGE_UA, snapshot.currentAverageUa},
        {HDF_BATTERY_GET_FULL_CAPACITY_UAH, snapshot.fullCapacityUah},
        {HDF_BATTERY_GET_REMAINING_CAPACITY_UAH, snapshot.remainingCapacityUah},
        {HDF_BATTERY_GET_PLUGGED_MAX_CURRENT_UA, snapshot.pluggedMaxCurrentUa},
        {HDF_BATTERY_GET_PLUGGED_MAX_VOLTAGE_UV, snapshot.pluggedMaxVoltageUv},
    };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        assert(DispatchBatteryField(&client, fields[i].cmd, request, reply) == HDF_SUCCESS);
        assert(HdfSbufReadInt32(reply, &value) && value == fields[i].expected);
    }
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_SEQUENCE, request, reply) == HDF_SUCCESS);
    assert(HdfSbufReadUint64(reply, &metadata) && metadata == snapshot.sequence);
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_SAMPLED_AT_MS, request, reply) == HDF_SUCCESS);
    assert(HdfSbufReadUint64(reply, &metadata) && metadata == snapshot.sampledAtMs);
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_TECHNOLOGY, request, reply) == HDF_SUCCESS);
    technology = HdfSbufReadString(reply);
    assert(technology && strcmp(technology, snapshot.technology) == 0);

    gaugeSample.validMask = BATTERY_VOLTAGE;
    Sample();
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_CAPACITY_PERCENT, request, reply) == HDF_ERR_NOT_SUPPORT);
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_TECHNOLOGY, request, reply) == HDF_ERR_NOT_SUPPORT);
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_VOLTAGE_UV, request, reply) == HDF_SUCCESS);
    assert(HdfSbufReadInt32(reply, &value) && value == snapshot.voltageUv);

    nowMs += 10001;
    assert(DispatchBatteryField(&client, HDF_BATTERY_GET_VOLTAGE_UV, request, reply) == HDF_ERR_TIMEOUT);
    HdfSbufFlush(request);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION + 1));
    assert(service->service->Dispatch(&client, HDF_BATTERY_GET_VOLTAGE_UV, request, reply) == HDF_ERR_INVALID_PARAM);
    gaugeSample = original;
    Sample();

    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    puts("PASS battery field IPC: all 16 response values, missing fields, timeout and request version");
}

static void ExpectSnapshot(int status, int plugged, uint32_t mask)
{
    struct BatterySnapshot sample;
    Sample();
    assert(BatteryGetSnapshot(&sample) == HDF_SUCCESS);
    assert(sample.status == status && sample.plugged == plugged && sample.validMask == mask);
    assert(sample.capacityPercent == 53 && sample.currentUa == 240000 && sample.temperatureDeciC == 200);
    if (status == HDF_BATTERY_STATUS_DISCHARGING) {
        assert(sample.pluggedMaxCurrentUa == 0 && sample.pluggedMaxVoltageUv == 0);
    } else {
        assert(sample.pluggedMaxCurrentUa == 500000 && sample.pluggedMaxVoltageUv == 5000000);
    }
}
static void TestSampling(struct HdfDeviceObject *device)
{
    struct Sc8960xHdf *driver = device->priv;
    struct BatterySnapshot snapshot;
    struct HdfSBuf *request, *reply;
    int32_t value;
    int beforeWrites = writes, beforePmic = pmicWrites, beforeEvents;

    CheckChargeRead(driver->chip);
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    beforeEvents = events;
    Sample();
    assert(events == beforeEvents); /* Identical samples do not emit another change. */
    regs[SC_STATUS] = 0x0c;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_STATUS] = 0x1c;
    ExpectSnapshot(HDF_BATTERY_STATUS_FULL, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    assert(events > beforeEvents);
    regs[SC_STATUS] = 0x04;
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_STATUS] = 0x10; /* Fast charge with VBUS present, VINDPM active and PG low. */
    regs[SC_DPM] = 0xc0;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_STATUS] = 0x08; /* Precharge with PG low. */
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_STATUS] = 0x18; /* DONE and PG low while VINDPM is active. */
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_DPM] = 0xa0; /* Present, IINDPM active. */
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_DPM] = 0x84; /* Present, ACOV active. */
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_DPM] = 0x90; /* Board readback at hardware termination. */
    ExpectSnapshot(HDF_BATTERY_STATUS_FULL, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_STATUS] = 0x10;
    driver->chip->pmic->disabled = 1;
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    driver->chip->pmic->disabled = 0;
    regs[SC_POWER] = 0;
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_POWER] = SC_CHG;
    regs[SC_INPUT] = SC_HIZ;
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_INPUT] = 0;
    regs[SC_DPM] = 0;
    ExpectSnapshot(HDF_BATTERY_STATUS_DISCHARGING, HDF_BATTERY_PLUG_NONE, BATTERY_ALL_FIELDS);
    regs[SC_DPM] = 0x80;
    regs[SC_POWER] = SC_OTG | SC_CHG;
    ExpectSnapshot(HDF_BATTERY_STATUS_DISCHARGING, HDF_BATTERY_PLUG_NONE, BATTERY_ALL_FIELDS);
    regs[SC_POWER] = SC_CHG;
    driver->sampling.pluggedType = HDF_BATTERY_PLUG_NONE;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, 0, BATTERY_ALL_FIELDS & ~BATTERY_PLUG);
    driver->sampling.pluggedType = HDF_BATTERY_PLUG_USB;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
#ifdef SC8960X_TYPEC_EXTCON
    typecSinkState = 1;
    regs[SC_DPM] = 0; /* VBUS drops while the Type-C port stays attached as a sink. */
    ExpectSnapshot(HDF_BATTERY_STATUS_NOT_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    regs[SC_DPM] = 0x80;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    typecSinkState = 0; /* The Type-C detach arrives before the charger sees VBUS drop. */
    ExpectSnapshot(HDF_BATTERY_STATUS_DISCHARGING, HDF_BATTERY_PLUG_NONE, BATTERY_ALL_FIELDS);
    typecSinkState = HDF_ERR_NOT_SUPPORT;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
#endif
    assert(writes == beforeWrites && pmicWrites == beforePmic && faultReads == 0 && regs[SC_FAULT] == 0x80);

    request = HdfSbufObtainDefaultSize();
    reply = HdfSbufObtainDefaultSize();
    assert(request && reply && HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && snapshot.validMask == BATTERY_V2_FIELDS);
    HdfSbufFlush(request);
    HdfSbufFlush(reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && snapshot.validMask == BATTERY_V3_FIELDS);
    assert(snapshot.currentAverageUa == 235000 && snapshot.fullCapacityUah == 5108000 &&
        strcmp(snapshot.technology, "Li-poly") == 0);
    HdfSbufFlush(request);
    HdfSbufFlush(reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_REMAINING_SNAPSHOT_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && snapshot.validMask == BATTERY_V4_FIELDS);
    assert(snapshot.remainingCapacityUah == gaugeSample.remainingCapacityUah);
    HdfSbufFlush(request);
    HdfSbufFlush(reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_REMAINING_SNAPSHOT_VERSION));
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && snapshot.validMask == BATTERY_ALL_FIELDS);
    assert(snapshot.remainingCapacityUah == gaugeSample.remainingCapacityUah &&
        snapshot.pluggedMaxCurrentUa == 500000 && snapshot.pluggedMaxVoltageUv == 5000000);
    failAt = transfers + 1;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_GAUGE_FIELDS);
    assert(snapshot.capacityPercent == 53 && snapshot.voltageUv == gaugeSample.voltageUv);
    assert(BatteryGetVoltageUv(&value) == HDF_SUCCESS && value == gaugeSample.voltageUv);
    assert(BatteryGetPlugged(&value) == HDF_ERR_NOT_SUPPORT);
    HdfSbufFlush(request);
    HdfSbufFlush(reply);
    assert(HdfSbufWriteUint32(request, HDF_BATTERY_VERSION));
    assert(BatteryDispatch(NULL, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot) && snapshot.validMask == BATTERY_GAUGE_V2_FIELDS &&
        snapshot.capacityPercent == 53 && snapshot.voltageUv == gaugeSample.voltageUv);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    failAt = 0;
    nowMs += 500;
    ExpectSnapshot(HDF_BATTERY_STATUS_CHARGING, HDF_BATTERY_PLUG_USB, BATTERY_ALL_FIELDS);
    nowMs += 10001;
    assert(BatteryGetSnapshot(&snapshot) == HDF_ERR_TIMEOUT);
    Sample();
}

#ifdef SC8960X_TYPEC_EXTCON
static struct BatteryManagementStatus SampleCdp(uint8_t statusReg, uint8_t dpmReg)
{
    struct BatteryManagementStatus status;
    regs[SC_STATUS] = statusReg;
    regs[SC_DPM] = dpmReg;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown &&
        status.applyError == HDF_SUCCESS);
    return status;
}

static void TestCdpAfterFull(void)
{
    struct BatterySnapshot snapshot;
    struct BatteryManagementStatus status;
    struct BatteryLimitRequest limit = {.inputCurrentUa = 300000};
    int beforeFaultReads = faultReads;

    /* Replace the full-charge source with USB. The first 500 mA sample is
     * current-limited, then the PHY identifies a 1.5 A CDP. */
    typecSinkState = 0;
    assert(!SampleCdp(0, 0).applied.enable);
    gaugeSample.capacityPercent = 100;
    gaugeSample.voltageUv = 4194000;
    gaugeSample.currentUa = -456000;
    typecSinkState = 1;
    usbSource = SC8960X_USB_UNKNOWN;
    assert(SampleCdp(0x04, 0xa0).applied.inputCurrentUa == 500000);
    usbSource = SC8960X_USB_CDP;
    assert(SampleCdp(0x14, 0xa0).applied.inputCurrentUa == 1500000);
    assert(SampleCdp(0x14, 0xc0).applied.inputCurrentUa == 1500000); /* Active in VINDPM. */
    assert((regs[SC_INPUT] & 0x1f) == 0x0e);

    /* Replay REG08=04, REG0A=c0: VBUS is still present but charging stalled. */
    status = SampleCdp(0x04, 0xc0);
    assert(status.applied.enable && status.applied.inputCurrentUa == 500000);
    assert((regs[SC_INPUT] & 0x1f) == 0x04);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.plugged == HDF_BATTERY_PLUG_USB &&
        snapshot.status == HDF_BATTERY_STATUS_NOT_CHARGING && snapshot.pluggedMaxCurrentUa == 500000);
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    assert(SampleCdp(0x14, 0xa0).applied.inputCurrentUa == 300000);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    assert(SampleCdp(0x14, 0xa0).applied.inputCurrentUa == 500000);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.status == HDF_BATTERY_STATUS_CHARGING);

    /* A new attachment can use the CDP budget again. A collapse can also
     * arrive directly, without an intermediate idle sample. */
    typecSinkState = 0;
    assert(!SampleCdp(0x00, 0x40).applied.enable);
    typecSinkState = 1;
    assert(SampleCdp(0x04, 0xa0).applied.inputCurrentUa == 1500000);
    assert(!SampleCdp(0x00, 0x40).applied.enable);
    assert(SampleCdp(0x04, 0xa0).applied.inputCurrentUa == 500000);
    assert(!SampleCdp(0x00, 0x40).applied.enable);
    for (int i = 0; i < 4; ++i) {
        usbSource = i % 2 ? SC8960X_USB_CDP : SC8960X_USB_UNKNOWN;
        status = SampleCdp(0x04, 0xa0);
        assert(!status.requested.enable && !status.applied.enable && !(regs[SC_POWER] & SC_CHG));
    }
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.plugged == HDF_BATTERY_PLUG_USB &&
        snapshot.status == HDF_BATTERY_STATUS_NOT_CHARGING && snapshot.capacityPercent == 100);
    typecSinkState = 0;
    assert(!SampleCdp(0, 0).applied.enable);
    typecSinkState = 1;
    assert(SampleCdp(0x04, 0xa0).applied.inputCurrentUa == 1500000);
    assert(faultReads == beforeFaultReads);
    typecSinkState = HDF_ERR_NOT_SUPPORT;
    usbSource = SC8960X_USB_UNKNOWN;
    puts("PASS CDP after full: VINDPM stall, VBUS loss, limited retry and detach recovery");
}
#endif

static void TestHardwareFullSocCalibration(const struct DeviceResourceNode *root, struct HdfDeviceObject *device)
{
    struct BatterySnapshot original = gaugeSample;
    struct BatterySnapshot snapshot;
    struct BatteryManagementConfig config;
    struct BatteryManagementStatus status;
    int beforeCalibration = fullCalibrationCalls;

    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    assert(config.profile.fullVoltageUv == 0);
    config.profile.fullConfirmMs = 3500;
    BatterySamplingDefaults(&config.sampling);
    config.sampling.defaultIntervalMs = 6000;
    assert(BatteryManagementStart(&config, device) == HDF_SUCCESS);
    gaugeSample.capacityPercent = 95;
    gaugeSample.voltageUv = 4396000;
    gaugeSample.currentUa = 0;
    regs[SC_DPM] = 0x90;
    regs[SC_STATUS] = 0x10;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample(); /* Enable charging before emulating the transition to DONE. */
    assert(g_sampleWork.delay == 6000);
    BatteryChanged();
    assert(g_sampleWork.delay == 0);
    regs[SC_STATUS] = 0x18;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.status == HDF_BATTERY_STATUS_FULL &&
        snapshot.plugged == HDF_BATTERY_PLUG_USB && snapshot.capacityPercent == 95);
    assert(fullCalibrationCalls == beforeCalibration);
    assert(g_sampleWork.delay == config.profile.fullConfirmMs);
    nowMs += config.profile.fullConfirmMs - 1;
    Sample();
    assert(fullCalibrationCalls == beforeCalibration);
    assert(g_sampleWork.delay == 1);
    ++nowMs;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.status == HDF_BATTERY_STATUS_FULL &&
        snapshot.plugged == HDF_BATTERY_PLUG_USB && snapshot.capacityPercent == 100);
    assert(fullCalibrationCalls == beforeCalibration + 1);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown && status.applied.enable &&
        status.requested.state == BATTERY_CHARGE_FULL_WAIT);
#ifdef SC8960X_TYPEC_EXTCON
    TestCdpAfterFull();
#endif
    assert(BatteryManagementStop(device) == HDF_SUCCESS && !(regs[SC_POWER] & SC_CHG));
    gaugeSample = original;
    puts("PASS hardware full: DONE with VBUS present and PG low, confirmed SOC calibration");
}

static void TestFullSocCalibration(void)
{
    struct BatterySnapshot original = gaugeSample;
    struct BatterySnapshot snapshot;
    struct BatteryManagementStatus status;
    struct BatteryLimitRequest reducedVoltage = {.voltageUv = 4384000};

    gaugeSample.capacityPercent = 98;
    gaugeSample.remainingCapacityUah = 5000000;
    gaugeSample.voltageUv = 4339000;
    gaugeSample.currentUa = 0;
    regs[SC_STATUS] = 0x1c;
    for (int i = 0; i < 2; ++i) {
        nowMs += BATTERY_SAMPLE_INTERVAL_MS;
        Sample();
    }
    assert(fullCalibrationCalls == 0 && (regs[SC_POWER] & SC_CHG));

    regs[SC_STATUS] = 0x14; /* The software can terminate before hardware reports DONE. */
    gaugeSample.voltageUv = 4370000;
    assert(BatteryManagementSetLimit(&reducedVoltage) == HDF_SUCCESS);
    for (int i = 0; i < 2; ++i) {
        nowMs += BATTERY_SAMPLE_INTERVAL_MS;
        Sample();
    }
    assert(fullCalibrationCalls == 0);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    gaugeSample.currentUa = 190001;
    for (int i = 0; i < 2; ++i) {
        nowMs += BATTERY_SAMPLE_INTERVAL_MS;
        Sample();
    }
    assert(fullCalibrationCalls == 0);
    gaugeSample.currentUa = 190000;
    regs[SC_STATUS] = 0x10; /* Low PG blocks software full even while charging is reported. */
    for (int i = 0; i < 2; ++i) {
        nowMs += BATTERY_SAMPLE_INTERVAL_MS;
        Sample();
    }
    assert(fullCalibrationCalls == 0 && (regs[SC_POWER] & SC_CHG));
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.status == HDF_BATTERY_STATUS_CHARGING);

    regs[SC_STATUS] = 0x14;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    Sample(); /* Same timestamp cannot confirm full. */
    assert(fullCalibrationCalls == 0);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.capacityPercent == 98);

    failFullCalibration = true;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(fullCalibrationCalls == 1);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.capacityPercent == 98 &&
        snapshot.remainingCapacityUah == 5000000 && snapshot.status == HDF_BATTERY_STATUS_FULL &&
        !(regs[SC_POWER] & SC_CHG));
    regs[SC_STATUS] = 0x04; /* Hardware now reports idle after software disabled charging. */
    failFullCalibration = false;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(fullCalibrationCalls == 2);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.capacityPercent == 100 &&
        snapshot.remainingCapacityUah == snapshot.fullCapacityUah && snapshot.status == HDF_BATTERY_STATUS_FULL);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown && !status.applied.enable &&
        status.requested.state == BATTERY_CHARGE_FULL_WAIT && status.estimate.displayPercent == 100);

    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(fullCalibrationCalls == 2 && !(regs[SC_POWER] & SC_CHG));
    gaugeSample.voltageUv = 4232000;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(fullCalibrationCalls == 2 && (regs[SC_POWER] & SC_CHG));
    regs[SC_DPM] = 0;
    gaugeSample.capacityPercent = 99;
    nowMs += BATTERY_SAMPLE_INTERVAL_MS;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.capacityPercent == 99 &&
        snapshot.status == HDF_BATTERY_STATUS_DISCHARGING);
    gaugeSample = original;
    puts("PASS software full: voltage and tail-current boundaries, stop, calibration retry, and recharge");
}

#ifdef SC8960X_TYPEC_EXTCON
static void TestUsbSourceLimits(void)
{
    struct BatteryLimitRequest limit = {.inputCurrentUa = 750000};
    struct BatterySnapshot snapshot;
    struct BatteryManagementStatus status;
    const struct {
        enum Sc8960xUsbSource source;
        unsigned int maxCurrentMa;
        uint32_t expectedUa;
    } cases[] = {
        {SC8960X_USB_UNKNOWN, 0, 500000},
        {SC8960X_USB_DCP, 5000, 2000000},
        {SC8960X_USB_DCP, 0, 2000000},
        {SC8960X_USB_DCP, 2, 2000000},
        {SC8960X_USB_SDP, 900, 500000},
        {SC8960X_USB_SDP, 300, 300000},
        {SC8960X_USB_CDP, 5000, 1500000},
        {SC8960X_USB_CDP, 0, 1500000},
        {SC8960X_USB_SDP, 66, 0},
        {SC8960X_USB_SDP, 0, 0},
    };

    typecSinkState = 1;
    regs[SC_DPM] = 0x80;
    regs[SC_STATUS] = 0x14;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        usbSource = cases[i].source;
        usbMaxCurrentMa = cases[i].maxCurrentMa;
        /* A source change must take effect on the very first plan. */
        Sample();
        assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.plugged == HDF_BATTERY_PLUG_USB);
        assert(snapshot.pluggedMaxCurrentUa == (int32_t)cases[i].expectedUa);
        assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown);
        assert(status.requested.inputCurrentUa == cases[i].expectedUa);
        assert(status.applied.enable == (cases[i].expectedUa != 0));
        assert(status.applied.inputCurrentUa == cases[i].expectedUa);
        assert((regs[SC_INPUT] & 0x1f) == (cases[i].expectedUa ? cases[i].expectedUa / 100000 - 1 : 0));
    }

    usbSource = SC8960X_USB_DCP;
    usbMaxCurrentMa = 5000;
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.requested.inputCurrentUa == 750000 &&
        status.applied.inputCurrentUa == 700000); /* REG00 rounds down to 100 mA steps. */
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.applied.inputCurrentUa == 2000000);
    typecSinkState = 0;
    Sample();
    assert(!(regs[SC_POWER] & SC_CHG) && (regs[SC_INPUT] & 0x1f) == 0);
    typecSinkState = 1;
    usbSource = SC8960X_USB_SDP;
    usbMaxCurrentMa = 300;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.applied.inputCurrentUa == 300000);
    typecSinkState = HDF_ERR_NOT_SUPPORT;
    usbSource = SC8960X_USB_UNKNOWN;
    usbMaxCurrentMa = 0;
    puts("PASS USB input budgets: DCP and CDP source limits, SDP enumeration limit, and unclassified input");
}
#endif

static void TestUnifiedSampling(void)
{
    struct BatteryManagementStatus status;
    struct BatterySnapshot snapshot;
    int beforeTransfers = transfers;
    int beforePmic = pmicReads;
    int beforeStatus = statusReads;
#ifdef SC8960X_TYPEC_EXTCON
    int beforeSink = sinkReads;
    int beforeSource = sourceReads;
    typecSinkState = 1;
    usbSource = SC8960X_USB_CDP;
#endif
    regs[SC_DPM] = 0x80;
    regs[SC_STATUS] = 0x14;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && BatteryManagementGetStatus(&status) == HDF_SUCCESS);
    assert(status.requested.enable && status.requested.inputCurrentUa == (uint32_t)snapshot.pluggedMaxCurrentUa);
    assert(transfers == beforeTransfers + 4 && pmicReads == beforePmic + 1 && statusReads == beforeStatus + 1);
#ifdef SC8960X_TYPEC_EXTCON
    assert(sinkReads == beforeSink + 1 && sourceReads == beforeSource + 1);
    assert(status.requested.inputCurrentUa == 1500000);
    regs[SC_DPM] = 0;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.plugged == HDF_BATTERY_PLUG_USB);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && !status.requested.enable &&
        status.requested.reason == BATTERY_REASON_NO_INPUT);
    typecSinkState = 0;
    regs[SC_DPM] = 0x80;
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.plugged == HDF_BATTERY_PLUG_NONE);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && !status.requested.enable);
    typecSinkState = HDF_ERR_NOT_SUPPORT;
    usbSource = SC8960X_USB_UNKNOWN;
#endif
    puts("PASS unified sample: one charger state and PMIC read, shared input budget and separate attachment");
}

static void TestPlanTransferFailures(void)
{
    struct BatteryLimitRequest limit = {.inputCurrentUa = 300000};
    struct BatteryManagementStatus status;
    int beforeFaultReads = faultReads;

    regs[SC_STATUS] = 0x14;
    regs[SC_DPM] = 0x80;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.applied.inputCurrentUa == 500000);
    assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
    int start = transfers;
    Sample();
    /* Four sampling reads precede the limit rewrite, enable and readback. */
    int cycleTransfers = transfers - start;
    assert(cycleTransfers > 4 && BatteryManagementGetStatus(&status) == HDF_SUCCESS &&
        status.applied.inputCurrentUa == 300000);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    Sample();

    for (int i = 5; i <= cycleTransfers; ++i) {
        assert(BatteryManagementSetLimit(&limit) == HDF_SUCCESS);
        failAt = transfers + i;
        Sample();
        assert(transfers >= failAt);
        failAt = 0;
        assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS);
        assert(status.requested.reason == BATTERY_REASON_ACTUATOR && status.applyError != HDF_SUCCESS);
        /* A partial write invalidates the chip. Restoring the conservative
         * input limit can then fail, so confirmation may need one retry. */
        assert(!(regs[SC_POWER] & SC_CHG) && (!status.appliedKnown || !status.applied.enable));
        assert(!(regs[SC_INPUT] & SC_HIZ)); /* Emergency stop keeps the system path. */

        /* Clearing the request alone must not clear an actuator fault. */
        assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
        Sample();
        assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS &&
            status.requested.reason == BATTERY_REASON_ACTUATOR && status.appliedKnown && !status.applied.enable);
        assert(!(regs[SC_POWER] & SC_CHG));
        regs[SC_DPM] = 0;
        Sample();
        regs[SC_DPM] = 0x80;
        Sample();
        assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown &&
            status.applied.enable && status.applied.inputCurrentUa == 500000 && (regs[SC_POWER] & SC_CHG));
    }
    assert(faultReads == beforeFaultReads);
    printf("PASS SC8960x: %d individual I2C failures during plan change, stop and recovery\n", cycleTransfers - 4);
}

static int32_t SubmitHdiLimit(enum BatteryLimitChannel channel, uint32_t field, uint32_t value)
{
    struct BatteryHdiLimits update = {0};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    int before = writes + pmicWrites;
    update.channel[channel].fields = field;
    if (field == HDF_BATTERY_LIMIT_CURRENT) {
        update.channel[channel].chargeCurrentUa = value;
    } else {
        update.channel[channel].voltageUv = value;
    }
    assert(request && BatteryWriteHdiLimits(request, &update));
    int32_t ret = BatteryDispatch(NULL, HDF_BATTERY_UPDATE_HDI_LIMITS, request, NULL);
    assert(writes + pmicWrites == before); /* Submission is asynchronous. */
    HdfSbufRecycle(request);
    return ret;
}

static struct BatteryManagementStatus HdiLimitCycle(void)
{
    struct BatteryManagementStatus status;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown &&
        status.applyError == HDF_SUCCESS);
    return status;
}

static void TestHdiLimits(void)
{
    struct BatteryLimitRequest user = {.inputCurrentUa = 300000, .chargeCurrentUa = 900000};
    struct BatteryManagementStatus status;
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_SC, HDF_BATTERY_LIMIT_CURRENT, 1000000) == HDF_SUCCESS);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_BUCK, HDF_BATTERY_LIMIT_CURRENT, 1100000) == HDF_SUCCESS);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_SC, HDF_BATTERY_LIMIT_VOLTAGE, 4200000) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(status.requested.chargeCurrentUa == 1000000 && status.requested.inputCurrentUa == 500000);
    assert(status.requested.voltageUv == 4200000 && status.applied.voltageUv == 4176000);
    assert(status.applied.chargeCurrentUa == 960000);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_SC, HDF_BATTERY_LIMIT_CURRENT, 0) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(status.requested.chargeCurrentUa == 1100000 && status.requested.voltageUv == 4200000);

    /* A native request and HDI constraints may be withdrawn independently. */
    assert(BatteryManagementSetLimit(&user) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(status.applied.chargeCurrentUa == 900000 && status.applied.inputCurrentUa == 300000);
    user.disable = true;
    assert(BatteryManagementSetLimit(&user) == HDF_SUCCESS);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_SC, HDF_BATTERY_LIMIT_VOLTAGE, 0) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(!status.applied.enable && status.requested.reason == BATTERY_REASON_USER);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    assert(HdiLimitCycle().requested.chargeCurrentUa == 1100000);

    /* Reject unrepresentable voltages without an actuator fault or a cable replug. */
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_BUCK, HDF_BATTERY_LIMIT_VOLTAGE, 3800000) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(!status.applied.enable && status.requested.reason == BATTERY_REASON_LIMIT_UNSUPPORTED);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_BUCK, HDF_BATTERY_LIMIT_VOLTAGE, 1000000) == HDF_SUCCESS);
    assert(!HdiLimitCycle().applied.enable);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_BUCK, HDF_BATTERY_LIMIT_VOLTAGE, 0) == HDF_SUCCESS);
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_BUCK, HDF_BATTERY_LIMIT_CURRENT, 0) == HDF_SUCCESS);
    status = HdiLimitCycle();
    assert(status.applied.enable && status.requested.chargeCurrentUa == 1980000 &&
        status.requested.voltageUv == 4432000 && status.requested.inputCurrentUa == 500000);
    puts("PASS SC8960x HDI limits: minimum ceilings, independent withdrawal, inhibition and readback");
}

static void TestManagedCharging(const struct DeviceResourceNode *root)
{
    struct HdfDeviceObject device = {.property = Node(root, "wukong100_sc8960x_charger")};

    struct HdfDeviceIoClient client = {.device = &device};
    struct BatteryManagementConfig config;
    struct BatteryManagementStatus status;
    struct BatterySnapshot snapshot;
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    struct HdfSBuf *reply = HdfSbufObtainDefaultSize();
    const int blocked[] = {SC8960X_SET_LIMITS, SC8960X_SET_CHARGING,
        SC8960X_SET_POWER_PATH, SC8960X_FEED_WATCHDOG};
    size_t i;
    int beforeWrites, beforeTransfers;

    failPsy = 1;
    beforeWrites = writes + pmicWrites;
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS);
    assert(g_sc8960xEntry.Init(&device) == HDF_SUCCESS);
    assert(psyRegistrations == 0 && psyChip == NULL);
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && (snapshot.validMask & BATTERY_STATUS));
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.mode == BATTERY_MANAGEMENT_OBSERVE);
    assert(writes + pmicWrites == beforeWrites);
    for (i = 0; i < sizeof(blocked) / sizeof(blocked[0]); ++i) {
        HdfSbufFlush(request);
        assert(HdfSbufWriteUint32(request, SC8960X_HDF_VERSION));
        assert(ScDispatch(&client, blocked[i], request, reply) == HDF_ERR_NOT_SUPPORT);
    }
    HdfSbufFlush(request);
    assert(HdfSbufWriteUint32(request, SC8960X_HDF_VERSION));
    assert(ScDispatch(&client, SC8960X_GET_LIMITS, request, reply) == HDF_SUCCESS);
    assert(writes + pmicWrites == beforeWrites);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);

    assert(BatteryManagementParseConfig(Node(root, "wukong100_battery"), &config) == HDF_SUCCESS);
    /* Exercise optional software termination independently of the product setting. */
    config.mode = BATTERY_MANAGEMENT_OBSERVE;
    assert(BatteryManagementStart(&config, &device) == HDF_SUCCESS);
    TestUnifiedSampling();
    assert(SubmitHdiLimit(HDF_BATTERY_LIMIT_SC, HDF_BATTERY_LIMIT_CURRENT, 1000000) == HDF_ERR_NOT_SUPPORT);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && !status.appliedKnown);
    assert(BatteryManagementStop(&device) == HDF_SUCCESS && writes + pmicWrites == beforeWrites);
    puts("PASS sampling only and observation: writable backend registered, no chip or PMIC writes");
    config.mode = BATTERY_MANAGEMENT_CONTROL;
    config.profile.fullConfirmMs = 0; /* Legacy C profile: default to 2000 ms. */
    config.profile.fullVoltageUv = 4370000;
    config.profile.fullCurrentUa = 190000;
    assert(BatteryManagementStart(&config, &device) == HDF_SUCCESS);
    regs[SC_DPM] = 0x80;
    regs[SC_STATUS] = 0x14;
    int beforeStatus = statusReads;
    Sample();
    assert(statusReads == beforeStatus + 1);
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown &&
        status.applied.enable && status.applied.inputCurrentUa == 500000 && (regs[SC_POWER] & SC_CHG));
    assert(status.applied.prechargeCurrentUa == 0 && status.applied.rechargeDropUv == 0 &&
        status.applied.terminationCurrentUa > 0);
    TestHdiLimits();
    regs[SC_DPM] = 0x84;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.requested.reason == BATTERY_REASON_FAULT &&
        status.appliedKnown && !status.applied.enable && !(regs[SC_POWER] & SC_CHG) && faultReads == 0);
    regs[SC_DPM] = 0x80;
    Sample();
    assert(regs[SC_POWER] & SC_CHG);
    ignoreChargeEnable = true;
    Sample();
    ignoreChargeEnable = false;
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.applyError == HDF_ERR_IO &&
        status.requested.reason == BATTERY_REASON_ACTUATOR && !(regs[SC_POWER] & SC_CHG));
    Sample();
    assert(!(regs[SC_POWER] & SC_CHG));
    regs[SC_DPM] = 0;
    Sample();
    regs[SC_DPM] = 0x80;
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown && status.applied.enable &&
        status.applied.inputCurrentUa == 500000 && (regs[SC_POWER] & SC_CHG));
    puts("PASS managed SC8960x: ACOV veto, non-destructive health, ignored enable and reconnect recovery");
    assert(NotifyPm(PM_SUSPEND_PREPARE) == NOTIFY_OK && (regs[SC_POWER] & SC_CHG));
    regs[SC_DPM] = 0; /* The input is unplugged while the system is asleep. */
    assert(NotifyPm(PM_POST_SUSPEND) == NOTIFY_OK && g_sampleWork.pending);
    Sample();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS && status.appliedKnown &&
        status.requested.state == BATTERY_CHARGE_NO_INPUT && !(regs[SC_POWER] & SC_CHG));
    assert((regs[SC_INPUT] & 0x1f) == 0);
    regs[SC_DPM] = 0x80;
    Sample();
    assert(regs[SC_POWER] & SC_CHG);
    TestFullSocCalibration();
    TestPlanTransferFailures();
#ifdef SC8960X_TYPEC_EXTCON
    TestUsbSourceLimits();
#endif
    assert(BatteryManagementStop(&device) == HDF_SUCCESS && !(regs[SC_POWER] & SC_CHG));
    TestHardwareFullSocCalibration(root, &device);
    g_sc8960xEntry.Release(&device);

    device.property = Node(root, "charger_sampling_disabled");
    beforeWrites = writes + pmicWrites;
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && g_sc8960xEntry.Init(&device) == HDF_SUCCESS);
    assert(((struct Sc8960xHdf *)device.priv)->config.limits.chargeVoltageUv == 4400000);
    beforeTransfers = transfers;
    Sample();
    assert(transfers == beforeTransfers && !BatteryDeviceManagerHasChargerOps());
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_GAUGE_FIELDS);
    g_sc8960xEntry.Release(&device);
    assert(beforeWrites == writes + pmicWrites);
    device.property = Node(root, "charger_observe");
    beforeWrites = writes + pmicWrites;
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && g_sc8960xEntry.Init(&device) == HDF_SUCCESS);
    assert(BatteryDeviceManagerHasChargerOps() && !BatteryDeviceManagerCanApplyChargePlan());
    Sample();
    g_sc8960xEntry.Release(&device);
    assert(beforeWrites == writes + pmicWrites);
    puts("PASS charger.chargePolicy: managed observation does not write during init, sampling or release");
    assert(device.priv == NULL && psyRegistrations == 0 && opens == 0 &&
        !BatteryDeviceManagerContains(BATTERY_CHARGER));
    failPsy = 0;
}

static void TestSuspendCharging(struct Sc8960x *chip)
{
    const uint8_t timer = 0xa5;
    const int suspendFailures[] = {1, 3}; /* REG05 read and watchdog disable write. */
    struct BatterySnapshot snapshot;
    int beforeTransfers, beforePmic;
    uint8_t power;
    size_t i;

    assert(Sc8960xSetCharging(chip, true) == HDF_SUCCESS);
    regs[SC_TIMER] = timer; /* Exercise restoring a non-default watchdog mode. */
    power = regs[SC_POWER];
    beforePmic = pmicWrites;
    Sample();

    for (i = 0; i < sizeof(suspendFailures) / sizeof(suspendFailures[0]); ++i) {
        failAt = transfers + suspendFailures[i];
        assert(NotifyPm(PM_SUSPEND_PREPARE) == NOTIFY_OK);
        assert(chip->watchdogSuspended && !chip->watchdog->work.pending);
        beforeTransfers = transfers;
        Sample();
        assert(transfers == beforeTransfers && regs[SC_TIMER] == timer);
        failAt = 0;
        (void)cancel_delayed_work_sync(&g_sampleWork);
        assert(NotifyPm(PM_POST_SUSPEND) == NOTIFY_OK && g_sampleWork.pending);
        assert(!chip->watchdogSuspended && chip->watchdog->work.pending && regs[SC_TIMER] == timer);
        assert(BatteryGetSnapshot(&snapshot) == HDF_ERR_NOT_SUPPORT);
        Sample();
        assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS);
    }

    assert(NotifyPm(PM_SUSPEND_PREPARE) == NOTIFY_OK);
    assert(regs[SC_TIMER] == (timer & ~SC_WATCHDOG_MASK) && !chip->watchdog->work.pending);
    assert(regs[SC_POWER] == power && pmicWrites == beforePmic && !chip->pmic->disabled);
    nowMs += 30000;
    beforeTransfers = transfers;
    (void)cancel_delayed_work_sync(&g_sampleWork);
    BatteryChanged();
    Sample();
    assert(transfers == beforeTransfers);
    assert(BatteryGetSnapshot(&snapshot) == HDF_ERR_TIMEOUT);

    failAt = transfers + 1; /* First resume attempt cannot read the timer. */
    (void)cancel_delayed_work_sync(&g_sampleWork);
    assert(NotifyPm(PM_POST_SUSPEND) == NOTIFY_OK && g_sampleWork.pending);
    assert(chip->watchdogSuspended && !chip->watchdog->work.pending);
    failAt = transfers + 1; /* First sample retries resume and keeps gauge data on failure. */
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_GAUGE_FIELDS);
    assert(regs[SC_POWER] == power && pmicWrites == beforePmic);
    failAt = 0;
    nowMs += 500;
    Sample();
    assert(!chip->watchdogSuspended && chip->watchdog->work.pending);
    assert(regs[SC_TIMER] == timer && regs[SC_POWER] == power && pmicWrites == beforePmic);
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_ALL_FIELDS);
    chip->watchdog->work.work.func(&chip->watchdog->work.work);
    assert(regs[SC_POWER] == (power | SC_WD_RST));

    assert(Sc8960xSetCharging(chip, false) == HDF_SUCCESS);
    assert(NotifyPm(PM_SUSPEND_PREPARE) == NOTIFY_OK);
    assert(NotifyPm(PM_POST_SUSPEND) == NOTIFY_OK);
    assert((regs[SC_TIMER] & SC_WATCHDOG_MASK) == SC_WATCHDOG_OFF && !(regs[SC_POWER] & SC_CHG));
    puts("PASS suspend/resume: charging path preserved, non-vetoing I/O errors, watchdog restore and sampling retry");
}

static void TestBoardConfig(const struct DeviceResourceNode *root)
{
    struct HdfDeviceObject device = {.property = Node(root, "charger_ac")};
    struct Sc8960xBoardConfig config;
    struct BatteryDeviceSample sample = {0};
    const char *invalid[] = {"bad_ac", "bad_voltage", "bad_source", "conflicting_policy"};
    int beforeWrites = writes + pmicWrites;
#ifdef SC8960X_TYPEC_EXTCON
    int beforeSink = sinkReads, beforeSource = sourceReads;
    typecSinkState = 0;
#endif
    assert(Sc8960xParseConfig(device.property, &config) == HDF_SUCCESS);
    assert(config.sampling.pluggedType == HDF_BATTERY_PLUG_AC && config.sampling.sinkMaxCurrentUa == 900000);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        assert(Sc8960xParseConfig(Node(root, invalid[i]), &config) == HDF_ERR_INVALID_PARAM);
        assert(config.sampling.pluggedType == HDF_BATTERY_PLUG_AC && config.sampling.sinkMaxCurrentUa == 900000);
    }
    ResetRegisters();
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && g_sc8960xEntry.Init(&device) == HDF_SUCCESS);
    regs[SC_DPM] = 0x80;
    assert(ScHdfRead(device.priv, &sample) == HDF_SUCCESS && sample.input.online &&
        sample.input.maxCurrentUa == 900000 && sample.input.voltageUv == 5000000 &&
        sample.snapshot.plugged == HDF_BATTERY_PLUG_AC);
    regs[SC_DPM] = 0;
    assert(ScHdfRead(device.priv, &sample) == HDF_SUCCESS && !sample.input.online &&
        sample.snapshot.plugged == HDF_BATTERY_PLUG_NONE);
    g_sc8960xEntry.Release(&device);
    assert(beforeWrites == writes + pmicWrites);
#ifdef SC8960X_TYPEC_EXTCON
    assert(sinkReads == beforeSink && sourceReads == beforeSource);
    typecSinkState = HDF_ERR_NOT_SUPPORT;
#endif
    puts("PASS board config: fixed 5 V AC, no USB lookup, invalid sources and conflicting policies");
}

static void TestFramework(const struct DeviceResourceNode *root)
{
    struct HdfDeviceObject service = {0}, device = {0}, duplicate = {0};
    struct Sc8960xBoardConfig legacy;
    struct Sc8960x *owner;
    struct BatterySnapshot snapshot;
    int beforeWrites, beforePmic;

    assert(Sc8960xParseConfig(Node(root, "wukong100_sc8960x_charger"), &legacy) == HDF_SUCCESS);
    legacy.hardware.initializeHardware = 0;
    legacy.hardware.managedCharging = false;
    assert(BatteryBind(&service) == HDF_SUCCESS && BatteryInit(&service) == HDF_SUCCESS);
    duplicate.property = device.property = Node(root, "wukong100_sc8960x_charger");
    assert(BatteryRegister(BATTERY_GAUGE, Node(root, "wukong100_ump9620_fgu"), &gaugeOps, &service) == HDF_SUCCESS);
    assert(BatteryDeviceReady(BATTERY_GAUGE, &service) == HDF_SUCCESS);
    ResetRegisters();
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && Sc8960xInitWithConfig(&device, &legacy) == HDF_SUCCESS);
    owner = psyChip;
    assert(owner && opens == 1 && pmicCount == 1 && psyRegistrations == 1 && hostQueueCount == 1);
    beforeWrites = writes;
    beforePmic = pmicWrites;
    legacy.hardware.initializeHardware = 1;
    assert(g_sc8960xEntry.Bind(&duplicate) == HDF_SUCCESS &&
        Sc8960xInitWithConfig(&duplicate, &legacy) == HDF_ERR_DEVICE_BUSY);
    legacy.hardware.initializeHardware = 0;
    assert(duplicate.priv == NULL && duplicate.service == NULL && psyChip == owner && opens == 1 &&
        psyRegistrations == 1 && hostQueueCount == 1 && writes == beforeWrites && pmicWrites == beforePmic);
    TestSampling(&device);
    TestBatteryFieldCommands(&service);
    g_sc8960xEntry.Release(&device);
    assert(device.priv == NULL && device.service == NULL && opens == 0 && pmicCount == 0 &&
        psyRegistrations == 0 && hostQueueCount == 0);
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_SUCCESS && snapshot.validMask == BATTERY_GAUGE_FIELDS);
    g_sc8960xEntry.Release(&device);

    failPsy = 1;
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && Sc8960xInitWithConfig(&device, &legacy) == HDF_ERR_IO);
    assert(!BatteryDeviceManagerContains(BATTERY_CHARGER) && device.priv == NULL && opens == 0 &&
        pmicCount == 0 && psyRegistrations == 0 && hostQueueCount == 0);
    failPsy = 0;
    ResetRegisters();
    legacy.hardware.initializeHardware = 1;
    assert(g_sc8960xEntry.Bind(&device) == HDF_SUCCESS && Sc8960xInitWithConfig(&device, &legacy) == HDF_SUCCESS);
    assert(writes > beforeWrites && pmicWrites > beforePmic); /* Existing writable startup still works. */
    TestSuspendCharging(((struct Sc8960xHdf *)device.priv)->chip);
    g_sc8960xEntry.Release(&device);
    assert(!BatteryDeviceManagerContains(BATTERY_CHARGER) && hostQueueCount == 0 && opens == 0);
    ResetRegisters();
    TestManagedCharging(root);
    BatteryUnregister(BATTERY_GAUGE, &service);
    BatteryRelease(&service);
    assert(pmNotifier == NULL);
    Sample();
    assert(BatteryGetSnapshot(&snapshot) == HDF_ERR_NOT_SUPPORT);
    puts("PASS SC8960x: real HCS, charger/gauge snapshots, non-destructive polling, HDF events/service,");
    puts("  charging/precharge/full/idle/unplug/OTG/HIZ/PMIC states, I/O failure/recovery, duplicate ownership and cleanup");
}

static struct DeviceResourceNode *g_testHcsRoot;

static const struct DeviceResourceNode *TestHcsRoot(void)
{
    return g_testHcsRoot;
}

int main(int argc, char **argv)
{
    struct DeviceResourceNode *root = NULL;
    FILE *file;
    char *blob;
    long size;

    assert(argc == 2);
    file = fopen(argv[1], "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    size = ftell(file);
    assert(size > 0);
    rewind(file);
    blob = malloc((size_t)size);
    assert(blob && fread(blob, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    assert(HcsCheckBlobFormat(blob, (uint32_t)size) && HcsDecompile(blob, HBC_HEADER_LENGTH, &root));
    g_testHcsRoot = root;
    DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetRootNode = TestHcsRoot;
    TestPmicConfig();
    TestBoardConfig(root);
    TestFramework(root);
    g_testHcsRoot = NULL;
    free(root);
    free(blob);
    return 0;
}
