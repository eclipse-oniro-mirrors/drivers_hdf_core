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

/* The host mock driver registers two roles from one HDF instance. */
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include "host_sync.h"
#include "battery_config_parser.h"
#include "hdf_battery_service.h"
#include "native_test.h"

extern const size_t g_batteryMockEntryHdfEntry;
static const struct HdfDriverEntry *Entry(void)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_batteryMockEntryHdfEntry;
    assert(!strcmp(entry->moduleName, "HDF_BATTERY_MOCK"));
    return entry;
}

static struct HdfDeviceObject LoadMock(void)
{
    struct HdfDeviceObject device = {.property = TestNode("mock")};
    assert(Entry()->Init(&device) == HDF_SUCCESS && device.priv);
    assert(BatteryGetDeviceCount(false) == 2 && !BatteryGetDeviceCount(true));
    return device;
}

static void ExpectEmpty(void)
{
    struct BatterySnapshot s;
    assert(!BatteryManagerSample());
    assert(!BatteryGetDeviceCount(false) && !BatteryGetDeviceCount(true));
    assert(BatteryGetDeviceSnapshot(&s) == HDF_SUCCESS && !s.validMask);
    for (int i = 0; i < BATTERY_ROLE_COUNT; ++i) {
        assert(s.devices[i].state == BATTERY_DEVICE_EMPTY && !s.devices[i].deviceId);
    }
}

static void RejectMock(const char *name, int32_t error)
{
    struct HdfDeviceObject device = {.property = TestNode(name)};
    assert(Entry()->Init(&device) == error && !device.priv);
    Entry()->Release(&device);
    ExpectEmpty();
    device = LoadMock();
    assert(Advance(0).capacityPercent == 50);
    Entry()->Release(&device);
    ExpectEmpty();
}

static void TestInvalidHdfObject(void)
{
    struct HdfDeviceObject device = {0};
    assert(Entry()->Init(NULL) == HDF_ERR_INVALID_PARAM);
    assert(Entry()->Init(&device) == HDF_ERR_INVALID_PARAM);
    Entry()->Release(NULL);
    Entry()->Release(&device);
    assert(!device.priv);
    ExpectEmpty();
}

static void TestAllocationFailure(void)
{
    struct HdfDeviceObject device = {.property = TestNode("mock")};
    FailNextCalloc();
    assert(Entry()->Init(&device) == HDF_ERR_MALLOC_FAIL);
    assert(!device.priv && !BatteryGetDeviceCount(false));
    assert(Entry()->Init(&device) == HDF_SUCCESS);
    Entry()->Release(&device);
    ExpectEmpty();
}

static void TestMissingGauge(void)
{
    RejectMock("mock_no_gauge", HDF_ERR_INVALID_PARAM);
}

static void TestMissingCharger(void)
{
    RejectMock("mock_no_charger", HDF_ERR_INVALID_PARAM);
}

static void TestWrongChargerRole(void)
{
    RejectMock("mock_wrong_role", HDF_ERR_INVALID_PARAM);
}

static void TestDuplicateIds(void)
{
    RejectMock("mock_duplicate_id", HDF_ERR_INVALID_OBJECT);
}

static void TestBoundToWrongCharger(void)
{
    struct BatteryRelationship relationship;
    assert(BatteryParseRelationship(TestNode("cell"), &relationship) == HDF_SUCCESS);
    assert(BatteryDeviceManagerBind(&relationship) == HDF_SUCCESS);
    RejectMock("mock_mismatch", HDF_ERR_INVALID_OBJECT);
    assert(BatteryGetRelationship(&relationship) == HDF_SUCCESS && relationship.batteryId == 10);
    BatteryDeviceManagerUnbind();
}

static void TestFields(void)
{
    struct HdfDeviceObject device = LoadMock();
    struct BatterySnapshot s = Advance(0);
    assert(s.validMask == BATTERY_V2_FIELDS);
    assert(s.devices[BATTERY_GAUGE].deviceId == 11 && s.devices[BATTERY_CHARGER].deviceId == 12);
    assert(BatteryGetDeviceCount(true) == 2 && !BatteryDeviceManagerHasChargerOps());
    assert(s.present == 1 && s.capacityPercent == 50 && s.health == HDF_BATTERY_HEALTH_GOOD);
    assert(s.voltageUv == 3800000 && s.currentUa == -100000 && s.temperatureDeciC == 250);
    assert(s.plugged == HDF_BATTERY_PLUG_NONE && s.status == HDF_BATTERY_STATUS_DISCHARGING);
    int32_t missing = -1;
    assert(BatteryGetFullCapacityUah(&missing) == HDF_ERR_NOT_SUPPORT && missing == -1);
    assert(BatteryGetPluggedMaxVoltageUv(&missing) == HDF_ERR_NOT_SUPPORT && missing == -1);
    Entry()->Release(&device);
    assert(!device.priv);
    ExpectEmpty();
}

static void TestDuplicateInstances(void)
{
    struct HdfDeviceObject original = LoadMock();
    struct HdfDeviceObject duplicate = {.property = original.property};
    struct BatterySnapshot before = Advance(0), after;
    assert(Entry()->Init(&duplicate) == HDF_ERR_DEVICE_BUSY && !duplicate.priv);
    Entry()->Release(&duplicate);
    assert(BatteryGetSnapshot(&after) == HDF_SUCCESS && after.sequence == before.sequence);
    assert(BatteryGetDeviceCount(true) == 2 && Advance(2000).validMask == BATTERY_V2_FIELDS);
    Entry()->Release(&original);
    ExpectEmpty();
}

struct Peer {
    enum BatteryRole role;
    unsigned int reads;
};

static int32_t PeerRead(void *context, struct BatteryDeviceSample *sample)
{
    struct Peer *peer = context;
    ++peer->reads;
    if (peer->role == BATTERY_GAUGE) {
        sample->snapshot.validMask = BATTERY_CAPACITY;
        sample->snapshot.capacityPercent = 87;
    } else {
        sample->snapshot.validMask = BATTERY_PLUG;
        sample->snapshot.plugged = HDF_BATTERY_PLUG_AC;
    }
    return HDF_SUCCESS;
}

static void CheckOccupiedSlot(enum BatteryRole role)
{
    static const struct BatteryOps ops = {.read = PeerRead};
    struct Peer peer = {.role = role};
    struct HdfDeviceObject mock = {.property = TestNode("mock")};
    const char *name = role == BATTERY_GAUGE ? "gauge" : "charger";
    assert(BatteryRegister(role, TestNode(name), &ops, &peer) == HDF_SUCCESS);
    assert(BatteryDeviceReady(role, &peer) == HDF_SUCCESS);
    struct BatterySnapshot before = Advance(0);
    assert(Entry()->Init(&mock) == HDF_ERR_DEVICE_BUSY && !mock.priv);
    assert(BatteryGetDeviceCount(false) == 1);
    struct BatterySnapshot after = Advance(1000);
    assert(after.validMask == before.validMask && after.devices[role].state == BATTERY_DEVICE_READY);
    assert(peer.reads == 2);
    if (role == BATTERY_GAUGE) {
        assert(after.capacityPercent == 87 && after.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_EMPTY);
    } else {
        assert(after.plugged == HDF_BATTERY_PLUG_AC && after.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_EMPTY);
    }
    BatteryUnregister(role, &peer);
    ExpectEmpty();
}

static void TestOccupiedGauge(void)
{
    CheckOccupiedSlot(BATTERY_GAUGE);
}

static void TestOccupiedCharger(void)
{
    CheckOccupiedSlot(BATTERY_CHARGER);
}

static void TestSleepAndWake(void)
{
    struct HdfDeviceObject device = LoadMock();
    assert(Advance(0).validMask == BATTERY_V2_FIELDS);
    BatteryManagerSuspend();
    struct BatterySnapshot s = Advance(5000);
    assert(!s.validMask && !BatteryGetDeviceCount(true));
    assert(s.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_SUSPENDED);
    assert(s.devices[BATTERY_CHARGER].state == BATTERY_DEVICE_SUSPENDED);
    BatteryManagerResume();
    assert(BatteryGetDeviceSnapshot(&s) == HDF_SUCCESS && !s.validMask);
    s = Advance(0);
    assert(s.validMask == BATTERY_V2_FIELDS && s.sampledAtMs == nowMs);
    Entry()->Release(&device);
    ExpectEmpty();
}

static void TestReleaseSuspended(void)
{
    struct HdfDeviceObject device = LoadMock();
    Advance(0);
    BatteryManagerSuspend();
    Entry()->Release(&device);
    BatteryManagerResume();
    ExpectEmpty();
    device = LoadMock();
    assert(Advance(0).validMask == BATTERY_V2_FIELDS);
    Entry()->Release(&device);
}

static void TestRepeatedRelease(void)
{
    for (int cycle = 0; cycle < 50; ++cycle) {
        struct HdfDeviceObject device = LoadMock();
        assert(Advance(1000).validMask == BATTERY_V2_FIELDS);
        Entry()->Release(&device);
        assert(!device.priv);
        Entry()->Release(&device);
        ExpectEmpty();
    }
}

static void CountEvent(void *context)
{
    ++*(unsigned int *)context;
}

static void TestObserverOwnership(void)
{
    unsigned int first = 0, second = 0;
    assert(BatterySetObserver(NULL, &first) == HDF_ERR_INVALID_PARAM);
    assert(BatterySetObserver(CountEvent, NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatterySetObserver(CountEvent, &first) == HDF_SUCCESS);
    assert(BatterySetObserver(CountEvent, &second) == HDF_ERR_DEVICE_BUSY);
    BatteryClearObserver(&second);
    struct HdfDeviceObject device = LoadMock();
    Advance(0);
    assert(first && !second);
    BatteryClearObserver(&first);
    unsigned int before = first;
    assert(BatterySetObserver(CountEvent, &second) == HDF_SUCCESS);
    Entry()->Release(&device);
    assert(first == before && second);
    BatteryClearObserver(&second);
    assert(!BatteryPublishChanged());
}

struct ObserverRace {
    pthread_barrier_t entered;
    pthread_barrier_t release;
    atomic_uint returned;
};

static void BlockingObserver(void *context)
{
    struct ObserverRace *race = context;
    pthread_barrier_wait(&race->entered);
    pthread_barrier_wait(&race->release);
}

static void *PublishThread(void *context)
{
    (void)context;
    assert(BatteryPublishChanged());
    return NULL;
}

static void *ClearThread(void *context)
{
    struct ObserverRace *race = context;
    BatteryClearObserver(context);
    atomic_fetch_add(&race->returned, 1);
    return NULL;
}

static void TestObserverDrain(void)
{
    struct ObserverRace race;
    pthread_t publishers[2], clearers[2];
    unsigned int next = 0;
    atomic_init(&race.returned, 0);
    assert(pthread_barrier_init(&race.entered, NULL, 3) == 0);
    assert(pthread_barrier_init(&race.release, NULL, 3) == 0);
    assert(BatterySetObserver(BlockingObserver, &race) == HDF_SUCCESS);
    for (int i = 0; i < 2; ++i) {
        assert(pthread_create(&publishers[i], NULL, PublishThread, NULL) == 0);
    }
    pthread_barrier_wait(&race.entered);
    /* Both callbacks are in flight. SERVICE is available to other callers. */
    assert(BatterySetObserver(CountEvent, &next) == HDF_ERR_DEVICE_BUSY);
    for (int i = 0; i < 2; ++i) {
        assert(pthread_create(&clearers[i], NULL, ClearThread, &race) == 0);
    }
    HostWaitForObserverDrains(2);
    assert(!BatteryPublishChanged());
    assert(BatterySetObserver(CountEvent, &next) == HDF_ERR_DEVICE_BUSY);
    assert(!atomic_load(&race.returned));
    pthread_barrier_wait(&race.release);
    for (int i = 0; i < 2; ++i) {
        assert(pthread_join(publishers[i], NULL) == 0);
        assert(pthread_join(clearers[i], NULL) == 0);
    }
    assert(atomic_load(&race.returned) == 2);
    assert(pthread_barrier_destroy(&race.entered) == 0);
    assert(pthread_barrier_destroy(&race.release) == 0);
    assert(BatterySetObserver(CountEvent, &next) == HDF_SUCCESS);
    assert(BatteryPublishChanged() && next == 1);
    BatteryClearObserver(&next);
}

const struct NativeTest mockTests[] = {
    {"mock.ObserverDrain", TestObserverDrain},
    {"mock.InvalidHdfObject", TestInvalidHdfObject},
    {"mock.AllocationFailure", TestAllocationFailure},
    {"mock.MissingGauge", TestMissingGauge},
    {"mock.MissingCharger", TestMissingCharger},
    {"mock.WrongChargerRole", TestWrongChargerRole},
    {"mock.DuplicateIds", TestDuplicateIds},
    {"mock.BoundToWrongCharger", TestBoundToWrongCharger},
    {"mock.Fields", TestFields},
    {"mock.DuplicateInstances", TestDuplicateInstances},
    {"mock.OccupiedGauge", TestOccupiedGauge},
    {"mock.OccupiedCharger", TestOccupiedCharger},
    {"mock.SleepAndWake", TestSleepAndWake},
    {"mock.ReleaseSuspended", TestReleaseSuspended},
    {"mock.RepeatedRelease", TestRepeatedRelease},
    {"mock.ObserverOwnership", TestObserverOwnership},
    {NULL, NULL},
};
