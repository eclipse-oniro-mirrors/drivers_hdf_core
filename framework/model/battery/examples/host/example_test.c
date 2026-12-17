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

/* Host-only HDF loader and deterministic platform clock. The application
 * exercises the actual registry, policy, scheduler, service and SBuf codec. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "battery_platform.h"
#include "device_resource_if.h"
#include "hcs_blob_if.h"
#include "hcs_parser.h"
#include "hdf_battery_management_protocol.h"
#include "example_host.h"
#include "../charger_template/charger_template.h"
#include "../fuelgauge_template/fuelgauge_template.h"

/* HDF_INIT emits these addresses in .hdf.driver. On the board the HDF host
 * discovers that section and supplies device->property automatically. */
extern const size_t g_batteryEntryHdfEntry;
extern const size_t g_batteryManagementEntryHdfEntry;
extern const size_t g_exampleChargerEntryHdfEntry;
extern const size_t g_exampleGaugeEntryHdfEntry;
extern const size_t g_batteryPsySourceEntryHdfEntry;
extern const size_t g_batteryPsyEntryHdfEntry;

static pthread_mutex_t g_locks[] = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
};
static uint64_t g_nowMs = 1000;
static uint32_t g_delayMs;
static uint32_t g_events;
static const struct DeviceResourceNode *g_root;

void BatteryPlatformLock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_lock(&g_locks[lock]) == 0);
}

void BatteryPlatformUnlock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_unlock(&g_locks[lock]) == 0);
}

uint64_t BatteryPlatformNowMs(void)
{
    return g_nowMs;
}

void BatteryPlatformQueueSample(uint32_t delayMs)
{
    g_delayMs = delayMs;
}

int32_t BatteryPlatformRegisterPm(void)
{
    return HDF_SUCCESS;
}

void BatteryPlatformUnregisterPm(void)
{
}

int32_t HdfDeviceSendEvent(const struct HdfDeviceObject *device, uint32_t id, const struct HdfSBuf *data)
{
    assert(device != NULL && data != NULL && id == HDF_BATTERY_EVENT_CHANGED);
    ++g_events;
    return HDF_SUCCESS;
}

static const struct DeviceResourceNode *Root(void)
{
    return g_root;
}

static struct DeviceResourceNode *LoadHcb(const char *path, char **blob)
{
    struct DeviceResourceNode *root = NULL;
    FILE *file = fopen(path, "rb");
    assert(file != NULL && fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    assert(size > 0 && size <= UINT32_MAX);
    rewind(file);
    *blob = malloc((size_t)size);
    assert(*blob != NULL && fread(*blob, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    assert(HcsCheckBlobFormat(*blob, (uint32_t)size));
    assert(HcsDecompile(*blob, HBC_HEADER_LENGTH, &root));
    return root;
}

const struct HdfDriverEntry *LoadDevice(const char *name, struct HdfDeviceObject *device)
{
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    const size_t entries[] = {g_batteryEntryHdfEntry, g_batteryManagementEntryHdfEntry,
        g_exampleGaugeEntryHdfEntry, g_exampleChargerEntryHdfEntry, g_batteryPsySourceEntryHdfEntry,
        g_batteryPsyEntryHdfEntry};
    const struct DeviceResourceNode *node = r->GetNodeByMatchAttr(g_root, "hdf_manager");
    const char *module = NULL;
    const char *match = NULL;
    assert(node != NULL);
    node = r->GetChildNode(node, "example_host");
    assert(node != NULL);
    node = r->GetChildNode(node, name);
    assert(node != NULL);
    node = r->GetChildNode(node, "device0");
    assert(node != NULL);
    assert(r->GetString(node, "moduleName", &module, NULL) == HDF_SUCCESS);
    assert(r->GetString(node, "deviceMatchAttr", &match, NULL) == HDF_SUCCESS);
    if (match[0] != '\0') {
        device->property = r->GetNodeByMatchAttr(g_root, match);
        assert(device->property != NULL);
    }
    for (size_t i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)entries[i];
        if (strcmp(entry->moduleName, module) != 0) {
            continue;
        }
        if (entry->Bind != NULL) {
            const char *service = NULL;
            assert(r->GetString(node, "serviceName", &service, NULL) == HDF_SUCCESS);
            assert(strcmp(service, HDF_BATTERY_SERVICE) == 0);
            assert(entry->Bind(device) == HDF_SUCCESS);
        }
        assert(entry->Init(device) == HDF_SUCCESS);
        return entry;
    }
    fprintf(stderr, "Missing HDF_INIT for %s\n", module);
    abort();
}

/* Exercise the same version-prefix protocol as the HDI provider. */
struct BatterySnapshot ReadService(struct HdfDeviceObject *service)
{
    struct HdfDeviceIoClient client = {.device = service};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    struct HdfSBuf *reply = HdfSbufObtainDefaultSize();
    struct BatterySnapshot snapshot;
    assert(request && reply);
    for (uint32_t version = HDF_BATTERY_VERSION; version <= HDF_BATTERY_DEVICE_SNAPSHOT_VERSION; ++version) {
        assert(HdfSbufWriteUint32(request, version));
    }
    assert(service->service->Dispatch(&client, HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    assert(BatteryReadSnapshot(reply, &snapshot));
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    return snapshot;
}

static void SubmitLimit(struct HdfDeviceObject *service, const struct BatteryLimitRequest *limit)
{
    struct HdfDeviceIoClient client = {.device = service};
    struct HdfSBuf *request = HdfSbufObtainDefaultSize();
    assert(request && BatteryWriteLimitRequest(request, limit));
    assert(service->service->Dispatch(&client, HDF_BATTERY_SET_CHARGE_LIMITS, request, NULL) == HDF_SUCCESS);
    HdfSbufRecycle(request);
}

struct BatteryManagementStatus Step(const char *label)
{
    struct BatteryManagementStatus status;
    g_nowMs += g_delayMs;
    g_delayMs = BatteryManagerSampleAndPlan();
    assert(BatteryManagementGetStatus(&status) == HDF_SUCCESS);
    printf("  %-18s ready=%u next=%ums plan=%u applied=%s input=%uuA\n", label,
        BatteryGetDeviceCount(true), g_delayMs, status.requested.enable,
        !status.appliedKnown ? "unknown" : status.applied.enable ? "on" : "off", status.applied.inputCurrentUa);
    return status;
}

static void SetCable(struct ExampleCharger *chip, bool attached)
{
    chip->registers.attached = attached;
    chip->registers.powerGood = attached;
    assert(BatteryReportEvent(BATTERY_CHARGER, chip, attached ?
        BATTERY_EVENT_INPUT_ATTACHED : BATTERY_EVENT_INPUT_DETACHED) == HDF_SUCCESS);
    assert(g_delayMs == 0);
}

static void TestReadbackFailure(struct HdfDeviceObject *service, struct ExampleCharger *charger)
{
    struct BatteryLimitRequest limit = {.disable = true};
    struct BatteryManagementStatus status;
    assert(charger->registers.enabled);
    charger->ignoreNextWrite = true;
    SubmitLimit(service, &limit);
    status = Step("ignored stop");
    assert(status.requested.reason == BATTERY_REASON_ACTUATOR && status.applyError == HDF_ERR_IO);
    assert(status.appliedKnown && !status.applied.enable && !charger->registers.enabled);
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);
    assert(!Step("fault latched").requested.enable);
    SetCable(charger, false);
    assert(Step("unplug").requested.state == BATTERY_CHARGE_NO_INPUT);
    SetCable(charger, true);
    assert(Step("reconnect").applied.enable);
}

static void TestSamples(struct HdfDeviceObject *service, struct ExampleGauge *gauge,
    struct ExampleCharger *charger, bool control)
{
    struct BatteryLimitRequest limit = {.inputCurrentUa = 375000};
    struct BatteryManagementStatus status = Step("prepare");
    assert(status.mode == (control ? BATTERY_MANAGEMENT_CONTROL : BATTERY_MANAGEMENT_OBSERVE));
    assert(g_delayMs == 1000 && gauge->preparations == 1 && !gauge->reads);
    assert(BatteryGetDeviceCount(true) == 1);
    struct BatterySnapshot snapshot = ReadService(service);
    assert(!(snapshot.validMask & BATTERY_CAPACITY) && (snapshot.validMask & BATTERY_PLUG));
    assert(Step("discharge").requested.state == BATTERY_CHARGE_NO_INPUT);
    assert(gauge->preparations == 2 && gauge->reads == 1 && g_delayMs == 5000);
    snapshot = ReadService(service);
    assert(snapshot.devices[BATTERY_GAUGE].deviceId == 102 && snapshot.devices[BATTERY_CHARGER].deviceId == 103);
    assert(snapshot.capacityPercent == 65 && snapshot.remainingCapacityUah == 1959000);
    assert(snapshot.voltageUv == 3890000 && snapshot.currentUa == -240000);
    assert(snapshot.present && !strcmp(snapshot.technology, "Li-ion"));
    assert(gauge->reads == 1); /* IPC reads the cache. */

    gauge->registers.socPermille = 1001;
    Step("invalid SOC");
    snapshot = ReadService(service);
    assert(!(snapshot.validMask & (BATTERY_CAPACITY | BATTERY_REMAINING_CAPACITY)));
    assert((snapshot.validMask & BATTERY_VOLTAGE) && snapshot.voltageUv == 3890000);
    assert(snapshot.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_READY);
    gauge->registers.socPermille = 653;

    SetCable(charger, true);
    charger->registers.powerGood = false;
    assert(!Step("power not good").requested.enable && !charger->registers.enabled);
    snapshot = ReadService(service);
    assert((snapshot.validMask & BATTERY_PLUG) && snapshot.plugged == HDF_BATTERY_PLUG_USB);
    assert((snapshot.validMask & BATTERY_INPUT_LIMITS) && !snapshot.pluggedMaxCurrentUa &&
        !snapshot.pluggedMaxVoltageUv);
    charger->registers.powerGood = true;
    assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_INPUT_CHANGED) == HDF_SUCCESS);
    status = Step("USB attached");
    assert(status.requested.enable && status.requested.inputCurrentUa == 500000);
    assert(status.appliedKnown == control && charger->registers.enabled == control);
    uint32_t writesBefore = charger->writes;
    SubmitLimit(service, &limit);
    assert(charger->writes == writesBefore); /* Asynchronous request. */
    status = Step("limit 375mA");
    assert(status.requested.inputCurrentUa == 375000);
    if (control) {
        assert(status.applied.inputCurrentUa == 350000 && charger->registers.inputCurrentUa == 350000);
    }
    assert(BatteryManagementSetLimit(NULL) == HDF_SUCCESS);

    charger->registers.fault = true;
    assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_FAULT) == HDF_SUCCESS);
    assert(Step("fault").requested.reason == BATTERY_REASON_FAULT && !charger->registers.enabled);
    charger->registers.fault = false;
    assert(Step("fault cleared").requested.enable);
    gauge->registers.temperatureDeciC = 460;
    assert(Step("hot").requested.reason == BATTERY_REASON_HOT && !charger->registers.enabled);
    gauge->registers.temperatureDeciC = 440;
    assert(!Step("hysteresis").requested.enable);
    gauge->registers.temperatureDeciC = 250;
    assert(Step("cooled").requested.enable);

    charger->registers.sink = false;
    assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_INPUT_CHANGED) == HDF_SUCCESS);
    assert(!Step("source role").requested.enable);
    assert(!charger->registers.enabled);
    charger->registers.sink = true;
    assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_INPUT_CHANGED) == HDF_SUCCESS);
    assert(Step("sink role").requested.enable);

    gauge->ioError = true;
    assert(!Step("gauge I/O error").requested.enable && !charger->registers.enabled);
    snapshot = ReadService(service);
    assert(!(snapshot.validMask & BATTERY_VOLTAGE) && (snapshot.validMask & BATTERY_STATUS));
    assert(g_delayMs == 500);
    gauge->ioError = false;
    assert(Step("recovered").requested.enable);
    gauge->registers.present = false;
    assert(BatteryReportEvent(BATTERY_GAUGE, gauge, BATTERY_EVENT_PRESENT_CHANGED) == HDF_SUCCESS);
    assert(!Step("cell removed").requested.enable);
    snapshot = ReadService(service);
    assert((snapshot.validMask & BATTERY_PRESENT) && !snapshot.present && !(snapshot.validMask & BATTERY_CAPACITY));
    gauge->registers.present = true;
    gauge->registers.socPermille = 0;
    assert(BatteryReportEvent(BATTERY_GAUGE, gauge, BATTERY_EVENT_PRESENT_CHANGED) == HDF_SUCCESS);
    Step("real zero");
    snapshot = ReadService(service);
    assert((snapshot.validMask & BATTERY_CAPACITY) && snapshot.present && snapshot.capacityPercent == 0);

    gauge->registers.socPermille = 950;
    BatteryManagerSuspend();
    assert(gauge->suspended && charger->suspended && !BatteryManagerSample());
    BatteryManagerResume();
    assert(!gauge->suspended && !charger->suspended && !ReadService(service).validMask);
    assert(Step("resume").requested.enable);
    if (control) {
        TestReadbackFailure(service, charger);
    }
    charger->registers.done = true;
    gauge->registers.voltageMv = 4190;
    gauge->registers.dischargeMa = -50;
    assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_CHARGE_FULL) == HDF_SUCCESS);
    Step("full candidate");
    assert(!gauge->calibrations);
    /* Observe the input recheck if it falls inside the full-confirm window. */
    if (g_delayMs < 2000) {
        Step("recheck");
    }
    Step("full confirmation");
    assert(gauge->calibrations == (control ? 1U : 0U));
    assert(ReadService(service).capacityPercent == (control ? 100 : 95));
    assert(control || charger->writes == 0);
}

int main(int argc, char **argv)
{
    struct HdfDeviceObject manager = {0}, management = {0}, gauge = {0}, charger = {0}, duplicate = {0};
    char *blob;
    assert(argc == 3);
    bool control = strcmp(argv[2], "control") == 0;
    bool psy = strncmp(argv[2], "psy-", 4) == 0;
    uint32_t gaugeId = strcmp(argv[2], "psy-mixed") == 0 ? 104 : 102;
    struct DeviceResourceNode *root = LoadHcb(argv[1], &blob);
    g_root = root;
    DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetRootNode = Root;
    printf("Battery example (%s, virtual devices)\n", argv[2]);
    const struct HdfDriverEntry *service = LoadDevice("manager", &manager);
    const struct HdfDriverEntry *policy = LoadDevice("management", &management);
    struct BatteryRelationship binding;
    assert(BatteryGetRelationship(&binding) == HDF_SUCCESS && binding.batteryId == 101);
    assert(binding.expectedId[BATTERY_GAUGE] == gaugeId && binding.expectedId[BATTERY_CHARGER] == 103);
    assert(!BatteryManagerSample() && !ReadService(&manager).validMask);
    const struct HdfDriverEntry *fg = LoadDevice("gauge", &gauge);
    const struct HdfDriverEntry *chg = LoadDevice("charger", &charger);
    assert(BatteryGetDeviceCount(false) == 2 && BatteryGetDeviceCount(true) == 0);
    if (psy) {
        RunPsyExample(argv[2], &manager, gauge.priv, charger.priv);
    } else {
        duplicate.property = charger.property;
        assert(chg->Init(&duplicate) == HDF_ERR_DEVICE_BUSY && duplicate.priv == NULL);
        TestSamples(&manager, gauge.priv, charger.priv, control);
    }
    policy->Release(&management);
    if (chg == (const struct HdfDriverEntry *)g_exampleChargerEntryHdfEntry) {
        assert(!((struct ExampleCharger *)charger.priv)->registers.enabled);
    }
    chg->Release(&charger);
    assert(BatteryGetDeviceCount(false) == 1);
    Step("gauge only");
    struct BatterySnapshot partial = ReadService(&manager);
    assert((partial.validMask & BATTERY_CAPACITY) && !(partial.validMask & BATTERY_CHARGER_V2_FIELDS));
    assert(partial.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_EMPTY);
    fg->Release(&gauge);
    assert(!BatteryManagerSample() && !BatteryGetDeviceCount(false) && g_events > 0);
    service->Release(&manager);
    CheckPsyCleanup();
    g_root = NULL;
    free(root);
    free(blob);
    printf("PASS %s: HCS bindings, sampling, IPC and cleanup\n", argv[2]);
    return 0;
}
