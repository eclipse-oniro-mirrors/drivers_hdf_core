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

/* One real driver and manager per process. No persistent fixture state between tests. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "battery_platform.h"
#include "device_resource_if.h"
#include "hcs_blob_if.h"
#include "hcs_parser.h"
#include "native_test.h"

static struct DeviceResourceNode *root;
static struct HdfDeviceObject gauge;
static pthread_mutex_t locks[] = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
};
uint64_t nowMs = 1000;
static unsigned int queued;
static bool failNextCalloc;

/* The native test binary alone wraps OSAL allocations. Arm this only after
 * loading the HCB, immediately before the operation being tested. */
void *__real_OsalMemCalloc(size_t size);
void *__wrap_OsalMemCalloc(size_t size)
{
    if (failNextCalloc) {
        failNextCalloc = false;
        return NULL;
    }
    return __real_OsalMemCalloc(size);
}

void FailNextCalloc(void)
{
    assert(!failNextCalloc);
    failNextCalloc = true;
}

void BatteryPlatformLock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_lock(&locks[lock]) == 0);
}

void BatteryPlatformUnlock(enum BatteryPlatformLock lock)
{
    assert(pthread_mutex_unlock(&locks[lock]) == 0);
}

uint64_t BatteryPlatformNowMs(void)
{
    return nowMs;
}

void BatteryPlatformQueueSample(uint32_t delayMs)
{
    (void)delayMs; /* Tests explicitly advance the clock. */
    ++queued;
}

unsigned int PendingSampleRequests(void)
{
    return queued;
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
    assert(device && data && id == HDF_BATTERY_EVENT_CHANGED);
    return HDF_SUCCESS;
}

static const struct DeviceResourceNode *Root(void)
{
    return root;
}

const struct DeviceResourceNode *TestNode(const char *name)
{
    const struct DeviceResourceNode *node =
        DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetNodeByMatchAttr(root, name);
    assert(node);
    return node;
}

int32_t OpenGauge(struct HdfDeviceObject *device)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_ump9620FguEntryHdfEntry;
    const struct DeviceResourceIface *r = DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE);
    const struct DeviceResourceNode *host = r->GetChildNode(TestNode("hdf_manager"), "platform");
    assert(host);
    const struct DeviceResourceNode *fgu = r->GetChildNode(host, "device_ump9620_fgu");
    assert(fgu);
    const struct DeviceResourceNode *node = r->GetChildNode(fgu, "device0");
    const char *module, *name, *match;
    uint32_t policy, permission;
    assert(node && r->GetUint32(node, "policy", &policy, 0) == HDF_SUCCESS && policy == SERVICE_POLICY_CAPACITY);
    assert(r->GetUint32(node, "permission", &permission, 0) == HDF_SUCCESS && permission == 0600);
    assert(r->GetString(node, "moduleName", &module, NULL) == HDF_SUCCESS && !strcmp(module, entry->moduleName));
    assert(r->GetString(node, "serviceName", &name, NULL) == HDF_SUCCESS && !strcmp(name, "hdf_ump9620_fgu"));
    assert(r->GetString(node, "deviceMatchAttr", &match, NULL) == HDF_SUCCESS &&
        !strcmp(match, "wukong100_ump9620_fgu"));
    device->property = TestNode(match);
    assert(entry->Bind && entry->Bind(device) == HDF_SUCCESS && device->service && device->service->Dispatch);
    int32_t ret = entry->Init(device);
    if (ret != HDF_SUCCESS) {
        entry->Release(device);
        assert(!device->service && !device->priv);
    }
    return ret;
}

void StartGauge(void)
{
    assert(!gauge.priv && OpenGauge(&gauge) == HDF_SUCCESS && gauge.priv);
    assert(pmic.handles == 1);
}

void StopGauge(void)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_ump9620FguEntryHdfEntry;
    entry->Release(&gauge);
    assert(!gauge.priv && !gauge.service);
    MockPmicCheckReleased();
}

struct BatterySnapshot Advance(uint64_t elapsedMs)
{
    struct BatterySnapshot sample;
    nowMs += elapsedMs;
    BatteryManagerSampleAndPlan();
    assert(!pmic.locked);
    assert(BatteryGetDeviceSnapshot(&sample) == HDF_SUCCESS);
    assert(BatterySnapshotValid(&sample));
    return sample;
}

static char *LoadHcb(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    assert(size > 0 && size <= UINT32_MAX);
    rewind(file);
    char *blob = malloc((size_t)size);
    assert(blob && fread(blob, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    assert(HcsCheckBlobFormat(blob, (uint32_t)size));
    assert(HcsDecompile(blob, HBC_HEADER_LENGTH, &root));
    DeviceResourceGetIfaceInstance(HDF_CONFIG_SOURCE)->GetRootNode = Root;
    return blob;
}

int main(int argc, char **argv)
{
    const struct NativeTest *groups[] = {
        algorithmTests, gaugeTests, deviceTests, configTests, managerTests, mockTests, protocolTests, scApiTests,
    };
    bool list = argc == 2 && strcmp(argv[1], "--list") == 0;
    if (!list && argc != 3) {
        return 2;
    }
    for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); ++i) {
        for (const struct NativeTest *test = groups[i]; test->run; ++test) {
            if (list) {
                puts(test->name);
            } else if (strcmp(argv[2], test->name) == 0) {
                char *blob = LoadHcb(argv[1]);
                MockPmicInit();
                test->run();
                assert(!failNextCalloc);
                StopGauge();
                assert(BatteryGetDeviceCount(false) == 0);
                free(root);
                free(blob);
                return 0;
            }
        }
    }
    return list ? 0 : 2;
}
