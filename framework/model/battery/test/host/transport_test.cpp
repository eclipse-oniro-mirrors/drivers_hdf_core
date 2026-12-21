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

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include "hdf_battery_backend.h"
#include "hdf_base.h"
using namespace OHOS::HDI::Battery::Hdf;
using namespace std::chrono_literals;
namespace {
struct Connection { HdfIoService service = {}; uint32_t epoch; };
std::mutex lock;
std::condition_variable changed;
std::map<HdfIoService *, HdfDevEventlistener *> listeners;
bool available = false;
uint32_t snapshotVersion = HDF_BATTERY_VERSION;
uint32_t epoch = 1;
uint32_t managementVersion = HDF_BATTERY_VERSION;
uint32_t managementMode = BATTERY_MANAGEMENT_OBSERVE;
bool omitManagementMode = false;
bool failManagement = false;
size_t reads = 0;
size_t limitSubmissions = 0;
BatteryHdiLimits lastLimits {};
int limitResult = HDF_SUCCESS;
BatterySnapshot kernel = {};
int Dispatch(HdfObject *object, int cmd, HdfSBuf *request, HdfSBuf *reply)
{
    auto *service = reinterpret_cast<HdfIoService *>(object);
    auto *connection = static_cast<Connection *>(service->priv);
    std::lock_guard<std::mutex> guard(lock);
    ++reads; changed.notify_all();
    if (!available || connection->epoch != epoch) { return HDF_ERR_IO; }
    uint32_t version;
    if (!HdfSbufReadUint32(request, &version) ||
        version != HDF_BATTERY_VERSION) { return HDF_ERR_INVALID_PARAM; }
    if (cmd == HDF_BATTERY_UPDATE_HDI_LIMITS) {
        assert(!reply && HdfSbufGetDataSize(request) == 10 * sizeof(uint32_t));
        for (auto &limit : lastLimits.channel) {
            assert(HdfSbufReadUint32(request, &limit.fields));
            assert(HdfSbufReadUint32(request, &limit.chargeCurrentUa));
            assert(HdfSbufReadUint32(request, &limit.voltageUv));
        }
        ++limitSubmissions;
        return limitResult;
    }
    if (cmd == HDF_BATTERY_GET_MANAGEMENT) {
        return !failManagement && HdfSbufWriteUint32(reply, managementVersion) &&
            (omitManagementMode || HdfSbufWriteUint32(reply, managementMode)) ? HDF_SUCCESS : HDF_ERR_IO;
    }
    if (cmd != HDF_BATTERY_GET_SNAPSHOT) { return HDF_ERR_NOT_SUPPORT; }
    if (snapshotVersion >= HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION) {
        assert(HdfSbufReadUint32(request, &version) && version == HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION);
    }
    if (snapshotVersion >= HDF_BATTERY_REMAINING_SNAPSHOT_VERSION) {
        assert(HdfSbufReadUint32(request, &version) && version == HDF_BATTERY_REMAINING_SNAPSHOT_VERSION);
    }
    if (snapshotVersion >= HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION) {
        assert(HdfSbufReadUint32(request, &version) && version == HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION);
    }
    if (snapshotVersion >= HDF_BATTERY_DEVICE_SNAPSHOT_VERSION) {
        assert(HdfSbufReadUint32(request, &version) && version == HDF_BATTERY_DEVICE_SNAPSHOT_VERSION);
    }
    return BatteryWriteSnapshot(reply, &kernel, version) ? HDF_SUCCESS : HDF_ERR_IO;
}
HdfIoDispatcher dispatcher = {Dispatch};
void Emit(uint32_t version = HDF_BATTERY_VERSION)
{
    std::lock_guard<std::mutex> guard(lock);
    for (const auto &[service, listener] : listeners) {
        auto *event = HdfSbufObtainDefaultSize();
        assert(HdfSbufWriteUint32(event, version));
        int result = listener->onReceive(listener, service, HDF_BATTERY_EVENT_CHANGED, event);
        assert(result == (version == HDF_BATTERY_VERSION ? HDF_SUCCESS : HDF_ERR_INVALID_PARAM));
        HdfSbufRecycle(event);
    }
}
template<class Predicate> void Wait(Predicate predicate)
{
    std::unique_lock<std::mutex> guard(lock);
    assert(changed.wait_for(guard, 5s, predicate));
}
struct BlockingCallback {
    std::mutex mutex;
    std::condition_variable wake;
    bool entered = false;
    bool release = false;
};
void Block(void *context)
{
    auto *state = static_cast<BlockingCallback *>(context);
    std::unique_lock<std::mutex> guard(state->mutex);
    state->entered = true; state->wake.notify_all();
    state->wake.wait(guard, [&] { return state->release; });
}
} // namespace
extern "C" HdfIoService *HdfIoServiceBind(const char *name)
{
    assert(std::string(name) == HDF_BATTERY_SERVICE);
    std::lock_guard<std::mutex> guard(lock);
    if (!available) { return nullptr; }
    auto *connection = new Connection;
    connection->epoch = epoch;
    connection->service.dispatcher = &dispatcher;
    connection->service.priv = connection;
    return &connection->service;
}
extern "C" void HdfIoServiceRecycle(HdfIoService *service)
{
    std::lock_guard<std::mutex> guard(lock);
    assert(listeners.count(service) == 0);
    delete static_cast<Connection *>(service->priv);
}
extern "C" int32_t HdfDeviceRegisterEventListener(HdfIoService *service, HdfDevEventlistener *listener)
{
    std::lock_guard<std::mutex> guard(lock);
    assert(listeners.count(service) == 0);
    listeners[service] = listener;
    changed.notify_all();
    return HDF_SUCCESS;
}
extern "C" int32_t HdfDeviceUnregisterEventListener(HdfIoService *service, HdfDevEventlistener *listener)
{
    std::lock_guard<std::mutex> guard(lock);
    assert(listeners.at(service) == listener);
    listeners.erase(service);
    changed.notify_all();
    return HDF_SUCCESS;
}
static BatterySnapshot EmptySlots()
{
    BatterySnapshot empty {};
    empty.devices[BATTERY_GAUGE].state = BATTERY_DEVICE_EMPTY;
    empty.devices[BATTERY_CHARGER].state = BATTERY_DEVICE_EMPTY;
    return empty;
}

static void TestChargingLimits(HdfBatteryBackend &backend)
{
    using namespace OHOS::HDI::Battery::V2_0;
    const ChargingLimit valid {TYPE_CURRENT, "sc", 1000};
    assert(backend.SetChargingLimit({}) == HDF_ERR_INVALID_PARAM);
    assert(backend.SetChargingLimit({valid, {TYPE_CURRENT, "buck", -1}}) == HDF_ERR_INVALID_PARAM);
    assert(backend.SetChargingLimit({{TYPE_CURRENT, "sc", INT32_MAX}}) == HDF_ERR_INVALID_PARAM);
    assert(backend.SetChargingLimit({{TYPE_VOLTAGE, "", 4501}}) == HDF_ERR_INVALID_PARAM);
    assert(backend.SetChargingLimit({{static_cast<ChargingLimitType>(77), "sc", 1}}) == HDF_ERR_INVALID_PARAM);
    assert(backend.SetChargingLimit({valid, {TYPE_CURRENT, "other", 1}}) == HDF_ERR_NOT_SUPPORT);
    assert(limitSubmissions == 0);

    assert(backend.SetChargingLimit({valid, {TYPE_CURRENT, "buck", 1100}}) == HDF_SUCCESS);
    assert(limitSubmissions == 1 && lastLimits.channel[0].fields == 0);
    assert(lastLimits.channel[1].fields == HDF_BATTERY_LIMIT_CURRENT && lastLimits.channel[1].chargeCurrentUa == 1000000);
    assert(lastLimits.channel[2].fields == HDF_BATTERY_LIMIT_CURRENT && lastLimits.channel[2].chargeCurrentUa == 1100000);
    assert(backend.SetChargingLimit({{TYPE_VOLTAGE, "sc", 4000}, {TYPE_VOLTAGE, "buck", 3000}}) == HDF_SUCCESS);
    assert(limitSubmissions == 2 && lastLimits.channel[1].fields == HDF_BATTERY_LIMIT_VOLTAGE);
    assert(lastLimits.channel[1].voltageUv == 4000000 && lastLimits.channel[2].voltageUv == 3000000);
    assert(backend.SetChargingLimit({valid, {TYPE_CURRENT, "sc", 0}, {TYPE_CURRENT, "", 10000},
        {TYPE_VOLTAGE, "", 4500}}) == HDF_SUCCESS);
    assert(lastLimits.channel[1].fields == HDF_BATTERY_LIMIT_CURRENT && !lastLimits.channel[1].chargeCurrentUa);
    assert(lastLimits.channel[0].fields == (HDF_BATTERY_LIMIT_CURRENT | HDF_BATTERY_LIMIT_VOLTAGE));
    assert(lastLimits.channel[0].chargeCurrentUa == 10000000 && lastLimits.channel[0].voltageUv == 4500000);
    limitResult = HDF_ERR_NOT_SUPPORT;
    assert(backend.SetChargingLimit({valid}) == HDF_ERR_NOT_SUPPORT);
    limitResult = HDF_ERR_IO;
    assert(backend.SetChargingLimit({valid}) == HDF_ERR_IO);
    limitResult = HDF_SUCCESS;
    assert(limitSubmissions == 5);
    puts("PASS HDI charging limits: units, protocol selection, partial updates, validation and error propagation");
}

static void TestControlMode()
{
    HdfBatteryProvider provider;
    assert(provider.Open() == HDF_SUCCESS);
    bool control = true;
    assert(provider.ReadControlMode(control) == HDF_SUCCESS && !control);
    managementMode = BATTERY_MANAGEMENT_CONTROL;
    assert(provider.ReadControlMode(control) == HDF_SUCCESS && control);

    // An invalid response must never be interpreted as permission to use mock data.
    managementMode = 2;
    assert(provider.ReadControlMode(control) == HDF_ERR_IO && control);
    managementMode = BATTERY_MANAGEMENT_OBSERVE;
    managementVersion = HDF_BATTERY_VERSION + 1;
    assert(provider.ReadControlMode(control) == HDF_ERR_IO && control);
    managementVersion = HDF_BATTERY_VERSION;
    omitManagementMode = true;
    assert(provider.ReadControlMode(control) == HDF_ERR_IO && control);
    omitManagementMode = false;
    puts("PASS management protocol: observe, control, invalid mode, version and truncated reply");
}

static void TestMockEligibility()
{
    using Adapter = HdfBatteryDataAdapter;
    using Source = Adapter::Source;
    const auto start = Adapter::Clock::now();
    HdfBatteryProvider provider;
    assert(provider.Open() == HDF_SUCCESS);
    auto readControl = [&provider](bool &control) { return provider.ReadControlMode(control); };
    Adapter adapter(readControl);
    auto data = EmptySlots();
    assert(adapter.Adapt(data, start) == Source::WAITING);
    assert(adapter.Adapt(data, start + 4999ms) == Source::WAITING && !data.validMask);
    adapter.Disconnect();
    assert(adapter.Adapt(data, start + 5s) == Source::WAITING);
    failManagement = true;
    assert(adapter.Adapt(data, start + 10s) == Source::UNAVAILABLE && !data.validMask);
    failManagement = false;
    assert(adapter.Adapt(data, start + 11s) == Source::WAITING);
    assert(adapter.Adapt(data, start + 16s) == Source::MOCK && data.capacityPercent == 11);

    Adapter controlled(readControl);
    data = EmptySlots();
    managementMode = BATTERY_MANAGEMENT_CONTROL;
    assert(controlled.Adapt(data, start) == Source::WAITING);
    assert(controlled.Adapt(data, start + 5s) == Source::UNAVAILABLE && !data.validMask);
    managementMode = BATTERY_MANAGEMENT_OBSERVE;
    assert(controlled.Adapt(data, start + 20s) == Source::UNAVAILABLE);

    Adapter physical(readControl);
    data.devices[BATTERY_CHARGER] = {31, BATTERY_DEVICE_READY, BATTERY_CAP_SAMPLE};
    data.validMask = BATTERY_PLUG | BATTERY_STATUS;
    data.plugged = HDF_BATTERY_PLUG_USB;
    assert(physical.Adapt(data, start) == Source::HARDWARE);
    assert(data.validMask == (BATTERY_PLUG | BATTERY_STATUS) && data.plugged == HDF_BATTERY_PLUG_USB);
    data = EmptySlots();
    physical.Disconnect();
    assert(physical.Adapt(data, start + 20s) == Source::UNAVAILABLE && !data.validMask);
    puts("PASS mock eligibility: startup deadline, disconnect, control mode and charger-only protection");
}

static void TestEmptyDeviceDefaults()
{
    BatterySnapshot delivered = {};
    HdfBatteryBackend backend([&](const BatterySnapshot &snapshot) {
        std::lock_guard<std::mutex> guard(lock);
        delivered = snapshot;
        changed.notify_all();
        return true;
    });
    BatterySnapshot direct = {};
    assert(backend.GetSnapshot(direct) == HDF_ERR_INVALID_OBJECT && !direct.validMask);
    snapshotVersion = HDF_BATTERY_DEVICE_SNAPSHOT_VERSION;
    kernel = EmptySlots();
    kernel.sequence = 30;
    auto beforeReads = reads;
    backend.Start();
    Wait([&] { return reads > beforeReads; });
    assert(backend.GetSnapshot(direct) == HDF_ERR_DEVICE_BUSY && !direct.validMask);
    {
        std::unique_lock<std::mutex> guard(lock);
        assert(!delivered.validMask);
        assert(changed.wait_for(guard, 8s, [&] { return delivered.sequence == 30; }));
    }
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && direct.sequence == 30);
    for (const auto *sample : {&direct, &delivered}) {
        assert(sample->validMask == BATTERY_V4_FIELDS && BatterySnapshotValid(sample));
        assert(sample->devices[BATTERY_GAUGE].state == BATTERY_DEVICE_EMPTY);
        assert(sample->capacityPercent == 11 && sample->present == 0 && sample->voltageUv == 4123456);
        assert(sample->currentUa == 0 && sample->currentAverageUa == 0 && sample->temperatureDeciC == 222);
        assert(sample->health == HDF_BATTERY_HEALTH_GOOD && sample->status == HDF_BATTERY_STATUS_NOT_CHARGING);
        assert(sample->plugged == HDF_BATTERY_PLUG_NONE && std::string(sample->technology) == "Li-ion");
        assert(sample->fullCapacityUah == 4000000 && sample->remainingCapacityUah == 440000);
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.devices[BATTERY_GAUGE] = {27, BATTERY_DEVICE_REGISTERED, BATTERY_CAP_SAMPLE};
    }
    Emit();
    Wait([&] { return delivered.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_REGISTERED; });
    assert(!delivered.validMask && backend.GetSnapshot(direct) == HDF_SUCCESS && !direct.validMask);
    for (auto state : {BATTERY_DEVICE_OFFLINE, BATTERY_DEVICE_ERROR, BATTERY_DEVICE_STALE, BATTERY_DEVICE_SUSPENDED}) {
        {
            std::lock_guard<std::mutex> guard(lock);
            kernel.devices[BATTERY_GAUGE].state = state;
        }
        assert(backend.GetSnapshot(direct) == HDF_SUCCESS && !direct.validMask);
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.devices[BATTERY_GAUGE].state = BATTERY_DEVICE_READY;
        kernel.validMask = BATTERY_PRESENT;
        kernel.sequence = 32;
    }
    Emit();
    Wait([&] { return delivered.sequence == 32; });
    assert(delivered.validMask == BATTERY_PRESENT && !delivered.present);
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && direct.validMask == BATTERY_PRESENT && !direct.present);
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.present = 1;
        kernel.validMask |= BATTERY_CAPACITY;
        kernel.capacityPercent = 0;
        ++kernel.sequence;
    }
    Emit();
    Wait([&] { return delivered.sequence == 33; });
    assert(delivered.present && delivered.capacityPercent == 0);
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && direct.present && direct.capacityPercent == 0);
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.validMask |= BATTERY_VOLTAGE | BATTERY_TEMPERATURE | BATTERY_CURRENT;
        kernel.voltageUv = 3800000;
        kernel.temperatureDeciC = 200;
        kernel.currentUa = -100000;
        ++kernel.sequence;
    }
    Emit();
    Wait([&] { return delivered.sequence == 34; });
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && direct.validMask == delivered.validMask);
    for (const auto *sample : {&direct, &delivered}) {
        assert((sample->validMask & BATTERY_CHARGER_V2_FIELDS) == BATTERY_CHARGER_V2_FIELDS);
        assert(sample->capacityPercent == 0 && sample->present && sample->currentUa == -100000);
        assert(sample->status == HDF_BATTERY_STATUS_UNKNOWN && sample->plugged == HDF_BATTERY_PLUG_NONE);
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.devices[BATTERY_CHARGER] = {31, BATTERY_DEVICE_ERROR, BATTERY_CAP_SAMPLE};
        ++kernel.sequence;
    }
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && !(direct.validMask & BATTERY_CHARGER_V2_FIELDS));
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PLUG) == HDF_ERR_IO);
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel.devices[BATTERY_CHARGER] = {0, BATTERY_DEVICE_EMPTY, 0};
        ++kernel.sequence;
    }
    assert(backend.GetSnapshot(direct) == HDF_SUCCESS && !(direct.validMask & BATTERY_CHARGER_V2_FIELDS));
    {
        std::lock_guard<std::mutex> guard(lock);
        kernel = EmptySlots();
    }
    assert(backend.GetSnapshot(direct) == HDF_DEV_ERR_NODATA);
    backend.Stop();
    puts("PASS HDF mock: empty slots only, query/callback consistency, no masking failures or real zero");
}

int main()
{
    size_t firstCount = 0, secondCount = 0;
    uint64_t lastFirst = 0;
    bool retryFirstDelivery = true;
    HdfBatteryBackend first([&](const auto &snapshot) {
        std::lock_guard<std::mutex> guard(lock);
        if (retryFirstDelivery) {
            retryFirstDelivery = false;
            return false;
        }
        ++firstCount; lastFirst = snapshot.sequence; changed.notify_all();
        return true;
    });
    first.Start();
    {
        std::lock_guard<std::mutex> guard(lock);
        available = true;
        kernel.validMask = BATTERY_CAPACITY;
        kernel.capacityPercent = 60;
        kernel.sequence = 1;
        kernel.sampledAtMs = 1000;
    }
    first.Refresh(); Wait([&] { return firstCount == 1; });
    BatterySnapshot direct = {};
    assert(first.GetSnapshot(direct) == HDF_SUCCESS && direct.validMask == BATTERY_CAPACITY);
    TestChargingLimits(first);
    Emit(1); // Wrong protocol event is rejected without changing data.
    size_t previousReads;
    { std::lock_guard<std::mutex> guard(lock); previousReads = reads; }
    Emit(); Emit();
    Wait([&] { return reads > previousReads; });
    {
        std::unique_lock<std::mutex> guard(lock);
        assert(!changed.wait_for(guard, 100ms, [&] { return firstCount > 1; }));
    }
    // A lost event is recovered by periodic reconciliation.
    {
        std::lock_guard<std::mutex> guard(lock);
        snapshotVersion = HDF_BATTERY_EXTENDED_SNAPSHOT_VERSION;
        kernel.capacityPercent = 59;
        kernel.sequence = 2;
        kernel.validMask |= BATTERY_CURRENT_AVERAGE | BATTERY_FULL_CAPACITY | BATTERY_TECHNOLOGY;
        kernel.currentAverageUa = -235000;
        kernel.fullCapacityUah = 5108000;
        std::memcpy(kernel.technology, "Li-poly", sizeof("Li-poly"));
    }
    {
        std::unique_lock<std::mutex> guard(lock);
        assert(!changed.wait_for(guard, 2500ms, [&] { return firstCount > 1; }));
        assert(changed.wait_for(guard, 10s, [&] { return firstCount == 2 && lastFirst == 2; }));
    }
    assert(first.GetSnapshot(direct) == HDF_SUCCESS && direct.capacityPercent == 59 && direct.sequence == 2);
    assert(direct.currentAverageUa == -235000 && direct.fullCapacityUah == 5108000 &&
        std::string(direct.technology) == "Li-poly");
    HdfBatteryBackend second([&](const auto &) {
        std::lock_guard<std::mutex> guard(lock); ++secondCount; changed.notify_all();
        return true;
    });
    second.Start(); Wait([&] { return secondCount == 1 && listeners.size() == 2; });
    {
        std::lock_guard<std::mutex> guard(lock);
        snapshotVersion = HDF_BATTERY_REMAINING_SNAPSHOT_VERSION;
        kernel.sequence = 3;
        kernel.capacityPercent = 0;
        kernel.validMask |= BATTERY_REMAINING_CAPACITY | BATTERY_INPUT_LIMITS;
        kernel.pluggedMaxCurrentUa = 2000000;
        kernel.pluggedMaxVoltageUv = 5000000;
    }
    Emit(); Wait([&] { return firstCount == 3 && secondCount == 2; });
    assert(first.GetSnapshot(direct) == HDF_SUCCESS && (direct.validMask & BATTERY_REMAINING_CAPACITY) &&
        direct.remainingCapacityUah == 0 && !(direct.validMask & BATTERY_INPUT_LIMITS));
    // Replacing the kernel service resets its revision; each connection must rebind and redeliver.
    {
        std::lock_guard<std::mutex> guard(lock);
        ++epoch;
        snapshotVersion = HDF_BATTERY_INPUT_LIMITS_SNAPSHOT_VERSION;
        kernel.sequence = 1;
        kernel.capacityPercent = 57;
        kernel.remainingCapacityUah = 2910787;
    }
    Emit(); Wait([&] { return firstCount == 4 && secondCount == 3 && lastFirst == 1; });
    assert(first.GetSnapshot(direct) == HDF_SUCCESS && direct.remainingCapacityUah == 2910787 &&
        (direct.validMask & BATTERY_INPUT_LIMITS) && direct.pluggedMaxCurrentUa == 2000000 &&
        direct.pluggedMaxVoltageUv == 5000000);
    first.Refresh(); Wait([&] { return firstCount == 5; }); // A newly registered business callback needs initial data.
    second.Stop();
    { std::lock_guard<std::mutex> guard(lock); assert(listeners.size() == 1); }
    first.Stop();
    { std::lock_guard<std::mutex> guard(lock); assert(listeners.empty()); }
    TestControlMode();
    TestMockEligibility();
    TestEmptyDeviceDefaults();
    // Close must wait for a running event callback, without holding the provider I/O mutex.
    HdfBatteryProvider provider;
    BlockingCallback blocking;
    assert(provider.Open(Block, &blocking) == HDF_SUCCESS);
    std::thread emitter([] { Emit(); });
    {
        std::unique_lock<std::mutex> guard(blocking.mutex);
        assert(blocking.wake.wait_for(guard, 2s, [&] { return blocking.entered; }));
    }
    auto closing = std::async(std::launch::async, [&] { provider.Close(); });
    assert(closing.wait_for(50ms) == std::future_status::timeout);
    { std::lock_guard<std::mutex> guard(blocking.mutex); blocking.release = true; blocking.wake.notify_all(); }
    emitter.join(); assert(closing.wait_for(2s) == std::future_status::ready); closing.get();
    Emit();
    assert(provider.Open() == HDF_SUCCESS);
    snapshotVersion = HDF_BATTERY_DEVICE_SNAPSHOT_VERSION;
    kernel = {};
    kernel.devices[BATTERY_GAUGE].state = BATTERY_DEVICE_EMPTY;
    kernel.devices[BATTERY_CHARGER].state = BATTERY_DEVICE_EMPTY;
    assert(provider.ReadSnapshot(direct) == HDF_SUCCESS && direct.validMask == 0);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PRESENT) == HDF_ERR_NOT_SUPPORT);
    kernel.devices[BATTERY_GAUGE] = {27, BATTERY_DEVICE_REGISTERED, BATTERY_CAP_SAMPLE};
    assert(provider.ReadSnapshot(direct) == HDF_SUCCESS && direct.devices[BATTERY_GAUGE].deviceId == 27);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PRESENT) == HDF_ERR_DEVICE_BUSY);
    kernel.devices[BATTERY_GAUGE].state = BATTERY_DEVICE_OFFLINE;
    kernel.devices[BATTERY_CHARGER] = {31, BATTERY_DEVICE_READY, BATTERY_CAP_SAMPLE};
    kernel.validMask = BATTERY_PLUG;
    kernel.plugged = HDF_BATTERY_PLUG_USB;
    assert(provider.ReadSnapshot(direct) == HDF_SUCCESS);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PRESENT) == HDF_DEV_ERR_NODATA);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PLUG) == HDF_SUCCESS);
    kernel.devices[BATTERY_GAUGE].state = BATTERY_DEVICE_READY;
    kernel.validMask |= BATTERY_PRESENT;
    assert(provider.ReadSnapshot(direct) == HDF_SUCCESS && !direct.present);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_PRESENT) == HDF_SUCCESS);
    assert(HdfBatteryBackend::FieldStatus(direct, BATTERY_CAPACITY) == HDF_DEV_ERR_NODATA);
    kernel.devices[BATTERY_GAUGE].state = 999;
    assert(provider.ReadSnapshot(direct) == HDF_ERR_IO && direct.devices[BATTERY_GAUGE].state == BATTERY_DEVICE_READY);
    puts("PASS V6 HDI: empty, initializing, offline, charger-only, confirmed absent and invalid state");
    { std::lock_guard<std::mutex> guard(lock); available = false; }
    auto before = direct;
    assert(provider.ReadSnapshot(direct) == HDF_ERR_IO && direct.sequence == before.sequence);
    provider.Close(); provider.Close();
    puts("PASS transport: provider/backend + SBuf; initial read, duplicate/lost events, multi-consumer, rebind, Close");
}
