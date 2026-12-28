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

/* Exercise the real HDF dispatcher and raw SBuf codecs, including legacy peers. */
#include <string.h>
#include "battery_config_parser.h"
#include "hdf_battery_management_protocol.h"
#include "native_test.h"

extern const size_t g_batteryEntryHdfEntry;
extern const size_t g_batteryMockEntryHdfEntry;
static struct HdfDeviceObject service;
static struct HdfDeviceObject mock;
static const uint32_t versions[] = {2, 3, 4, 5, 6};

static struct HdfSBuf *Buffer(void)
{
    struct HdfSBuf *buf = HdfSbufObtainDefaultSize();
    assert(buf);
    return buf;
}

static struct HdfSBuf *Words(const uint32_t *values, size_t count)
{
    struct HdfSBuf *buf = Buffer();
    for (size_t i = 0; i < count; ++i) {
        assert(HdfSbufWriteUint32(buf, values[i]));
    }
    return buf;
}

static void StartService(bool withDevices)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_batteryEntryHdfEntry;
    assert(entry->Bind(&service) == HDF_SUCCESS && entry->Init(&service) == HDF_SUCCESS);
    if (withDevices) {
        const struct HdfDriverEntry *driver = (const struct HdfDriverEntry *)g_batteryMockEntryHdfEntry;
        mock.property = TestNode("mock");
        assert(driver->Init(&mock) == HDF_SUCCESS);
    }
    Advance(0);
}

static void StopService(void)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_batteryEntryHdfEntry;
    const struct HdfDriverEntry *driver = (const struct HdfDriverEntry *)g_batteryMockEntryHdfEntry;
    driver->Release(&mock);
    entry->Release(&service);
    assert(!service.service && !mock.priv);
}

static int32_t Dispatch(int command, struct HdfSBuf *request, struct HdfSBuf *reply)
{
    struct HdfDeviceIoClient client = {.device = &service};
    return service.service->Dispatch(&client, command, request, reply);
}

static struct BatterySnapshot Complete(void)
{
    return (struct BatterySnapshot){
        .validMask = BATTERY_ALL_FIELDS,
        .capacityPercent = 50, .voltageUv = 3880000, .currentUa = -230000, .temperatureDeciC = -10,
        .present = 1, .health = HDF_BATTERY_HEALTH_GOOD, .status = HDF_BATTERY_STATUS_DISCHARGING,
        .plugged = HDF_BATTERY_PLUG_USB, .sequence = 0x123456789abcdef0ULL, .sampledAtMs = 0x1100000088ULL,
        .currentAverageUa = -250000, .fullCapacityUah = 5108000, .technology = "Li-ion",
        .remainingCapacityUah = 2554000, .pluggedMaxCurrentUa = 500000, .pluggedMaxVoltageUv = 5000000,
        .devices = {{11, BATTERY_DEVICE_READY, BATTERY_CAP_SAMPLE}, {12, BATTERY_DEVICE_READY, BATTERY_CAP_SAMPLE}},
    };
}

static void ExpectDecodeError(struct HdfSBuf *data)
{
    struct BatterySnapshot out;
    unsigned char before[sizeof(out)];
    memset(&out, 0xa5, sizeof(out));
    memcpy(before, &out, sizeof(out));
    assert(!BatteryReadSnapshot(data, &out));
    assert(memcmp(&out, before, sizeof(out)) == 0);
}

static void TestDispatchArguments(void)
{
    StartService(false);
    struct HdfSBuf *request = Words(versions, 1);
    struct HdfSBuf *reply = Buffer();
    assert(Dispatch(-1, request, reply) == HDF_ERR_NOT_SUPPORT);
    assert(Dispatch(HDF_BATTERY_UPDATE_HDI_LIMITS + 1, request, reply) == HDF_ERR_NOT_SUPPORT);
    assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, NULL, reply) == HDF_ERR_INVALID_PARAM);
    assert(Dispatch(HDF_BATTERY_GET_MANAGEMENT, request, NULL) == HDF_ERR_INVALID_PARAM);
    HdfSbufFlush(request);
    assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_ERR_INVALID_PARAM);
    assert(!HdfSbufGetDataSize(reply));
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    StopService();
}

static void TestVersionPrefixes(void)
{
    StartService(true);
    for (size_t count = 1; count <= 5; ++count) {
        struct HdfSBuf *request = Words(versions, count);
        struct HdfSBuf *reply = Buffer();
        struct BatterySnapshot s;
        assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
        struct HdfSBuf *copy = HdfSbufCopy(reply);
        uint32_t negotiated;
        assert(copy && HdfSbufReadUint32(copy, &negotiated) && negotiated == versions[count - 1]);
        assert(BatteryReadSnapshot(reply, &s) && s.validMask == BATTERY_V2_FIELDS);
        assert(s.capacityPercent == 50 && s.currentUa == -100000);
        assert(s.devices[BATTERY_GAUGE].deviceId == (count == 5 ? 11U : 0U));
        HdfSbufRecycle(copy);
        HdfSbufRecycle(request);
        HdfSbufRecycle(reply);
    }
    StopService();
}

static void TestPrefixCompatibility(void)
{
    struct HdfSBuf *buf = Buffer();
    /* Independent wire constants catch accidental renumbering in both peers. */
    assert(!BatteryWriteSnapshotRequest(NULL));
    assert(BatteryWriteSnapshotRequest(buf));
    assert(HdfSbufGetDataSize(buf) == sizeof(versions));
    for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        uint32_t version;
        assert(HdfSbufReadUint32(buf, &version) && version == versions[i]);
    }
    HdfSbufFlush(buf);
    StartService(true);
    assert(BatteryWriteSnapshotRequest(buf) && HdfSbufWriteUint32(buf, 7));
    struct HdfSBuf *reply = Buffer();
    assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, buf, reply) == HDF_SUCCESS);
    uint32_t version;
    assert(HdfSbufReadUint32(reply, &version) && version == 6);
    HdfSbufRecycle(reply);
    HdfSbufRecycle(buf);
    StopService();
}

static void TestInvalidPrefixWord(void)
{
    StartService(true);
    for (size_t i = 0; i < 5; ++i) {
        uint32_t prefix[5];
        memcpy(prefix, versions, sizeof(prefix));
        prefix[i] = (i == 0) ? 0 : prefix[i - 1];
        struct HdfSBuf *request = Words(prefix, 5);
        struct HdfSBuf *reply = Buffer();
        assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_ERR_INVALID_PARAM);
        assert(!HdfSbufGetDataSize(reply));
        HdfSbufRecycle(request);
        HdfSbufRecycle(reply);
    }
    StopService();
}

static void TestShortPrefixWord(void)
{
    StartService(true);
    struct HdfSBuf *full = Words(versions, 5);
    struct HdfSBuf *reply = Buffer();
    for (size_t length = 1; length < sizeof(versions); ++length) {
        if (length % sizeof(uint32_t) == 0) {
            continue; /* A complete shorter prefix is a supported version. */
        }
        struct HdfSBuf *request = HdfSbufBind((uintptr_t)HdfSbufGetData(full), length);
        assert(request && Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_ERR_INVALID_PARAM);
        assert(!HdfSbufGetDataSize(reply));
        HdfSbufRecycle(request);
    }
    HdfSbufRecycle(full);
    HdfSbufRecycle(reply);
    StopService();
}

static void TestEmptyVersionFallback(void)
{
    StartService(false);
    for (size_t count = 1; count <= 5; ++count) {
        struct HdfSBuf *request = Words(versions, count);
        struct HdfSBuf *reply = Buffer();
        int32_t ret = Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply);
        if (count == 5) {
            struct BatterySnapshot s;
            assert(ret == HDF_SUCCESS && BatteryReadSnapshot(reply, &s) && !s.validMask);
            assert(s.devices[0].state == BATTERY_DEVICE_EMPTY && s.devices[1].state == BATTERY_DEVICE_EMPTY);
        } else {
            assert(ret == HDF_ERR_NOT_SUPPORT && !HdfSbufGetDataSize(reply));
        }
        HdfSbufRecycle(request);
        HdfSbufRecycle(reply);
    }
    StopService();
}

static void TestStaleServiceSnapshot(void)
{
    StartService(true);
    nowMs += BATTERY_MAX_SAMPLE_AGE_MS + 1;
    struct HdfSBuf *request = Words(versions, 4);
    struct HdfSBuf *reply = Buffer();
    assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_ERR_TIMEOUT);
    assert(!HdfSbufGetDataSize(reply));
    HdfSbufRecycle(request);
    request = Words(versions, 5);
    assert(Dispatch(HDF_BATTERY_GET_SNAPSHOT, request, reply) == HDF_SUCCESS);
    struct BatterySnapshot s;
    assert(BatteryReadSnapshot(reply, &s) && !s.validMask);
    assert(s.devices[0].state == BATTERY_DEVICE_STALE && s.devices[1].state == BATTERY_DEVICE_STALE);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    StopService();
}

static void TestSmallReply(void)
{
    StartService(true);
    uint32_t storage[2] = {0, 0x11223344};
    struct HdfSBuf *reply = HdfSbufBind((uintptr_t)storage, sizeof(storage[0]));
    assert(reply);
    const int commands[] = {HDF_BATTERY_GET_SNAPSHOT, HDF_BATTERY_GET_MANAGEMENT,
        HDF_BATTERY_GET_CAPACITY_PERCENT, HDF_BATTERY_GET_SEQUENCE};
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        struct HdfSBuf *request = Words(versions, 1);
        HdfSbufFlush(reply);
        assert(Dispatch(commands[i], request, reply) == HDF_ERR_IO);
        assert(storage[1] == 0x11223344 && HdfSbufGetDataSize(reply) <= sizeof(storage[0]));
        HdfSbufRecycle(request);
    }
    HdfSbufRecycle(reply);
    StopService();
}

static void TestManagementHeader(void)
{
    StartService(true);
    struct HdfSBuf *request = Words(versions, 1);
    struct HdfSBuf *reply = Buffer();
    assert(Dispatch(HDF_BATTERY_GET_MANAGEMENT, request, reply) == HDF_SUCCESS);
    bool control = true;
    assert(BatteryReadControlMode(reply, &control) && !control);
    HdfSbufRecycle(request);
    HdfSbufRecycle(reply);
    StopService();
}

static void TestManagementHeaderErrors(void)
{
    const uint32_t invalid[][2] = {{1, 0}, {3, 1}, {2, 2}, {2, UINT32_MAX}};
    bool control = true;
    assert(!BatteryReadControlMode(NULL, &control) && control);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        struct HdfSBuf *reply = Words(invalid[i], 2);
        assert(!BatteryReadControlMode(reply, NULL));
        assert(!BatteryReadControlMode(reply, &control) && control);
        HdfSbufRecycle(reply);
    }
    struct HdfSBuf *reply = Words(versions, 1);
    assert(!BatteryReadControlMode(reply, &control) && control);
    HdfSbufRecycle(reply);
}

static void TestLimitRequestSize(void)
{
    StartService(false);
    uint32_t fields[] = {2, 0, 250000, 500000, 4200000, 123};
    unsigned int before = PendingSampleRequests();
    for (size_t n = 0; n <= 6; ++n) {
        struct HdfSBuf *request = Words(fields, n);
        int32_t expected = n == 5 ? HDF_ERR_NOT_SUPPORT : HDF_ERR_INVALID_PARAM;
        assert(Dispatch(HDF_BATTERY_SET_CHARGE_LIMITS, request, NULL) == expected);
        HdfSbufRecycle(request);
    }
    assert(PendingSampleRequests() == before);
    StopService();
}

static void CheckHdiLimitFields(void)
{
    uint32_t words[] = {2, HDF_BATTERY_LIMIT_CURRENT, 600000, 0, 0, 0, 0, 0, 0, 0, 0};
    const struct { size_t length; uint32_t fields; uint32_t currentUa; uint32_t voltageUv; } invalid[] = {
        {9, 0, 0, 0}, {11, 0, 0, 0}, {10, 4, 0, 0},
        {10, HDF_BATTERY_LIMIT_CURRENT, 10000001, 0},
        {10, HDF_BATTERY_LIMIT_VOLTAGE, 0, 4500001},
        {10, HDF_BATTERY_LIMIT_CURRENT, 0, 4100000},
        {10, HDF_BATTERY_LIMIT_VOLTAGE, 500000, 0},
    };
    unsigned int before = PendingSampleRequests();
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        /* The first channel is valid. An error in the last one must reject the batch. */
        words[7] = invalid[i].fields;
        words[8] = invalid[i].currentUa;
        words[9] = invalid[i].voltageUv;
        struct HdfSBuf *request = Words(words, invalid[i].length);
        assert(Dispatch(HDF_BATTERY_UPDATE_HDI_LIMITS, request, NULL) == HDF_ERR_INVALID_PARAM);
        HdfSbufRecycle(request);
    }
    struct BatteryHdiLimits empty = {0};
    assert(BatteryManagementUpdateHdiLimits(NULL) == HDF_ERR_INVALID_PARAM);
    assert(BatteryManagementUpdateHdiLimits(&empty) == HDF_ERR_INVALID_PARAM);
    assert(PendingSampleRequests() == before);
}

static void TestLimitFields(void)
{
    StartService(false);
    struct BatteryManagementConfig config;
    assert(BatteryManagementParseConfig(TestNode("cell"), &config) == HDF_SUCCESS);
    assert(BatteryManagementStart(&config, &config) == HDF_SUCCESS);
    CheckHdiLimitFields();
    const uint32_t bad[][5] = {
        {1, 0, 0, 0, 0}, {2, 2, 0, 0, 0}, {2, UINT32_MAX, 0, 0, 0}, {2, 1, 10000001, 0, 0},
        {2, 0, 0, 10000001, 0}, {2, 0, 0, 0, 4500001}, {2, 0, 0, 0, 1999999},
    };
    unsigned int before = PendingSampleRequests();
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        struct HdfSBuf *request = Words(bad[i], 5);
        assert(Dispatch(HDF_BATTERY_SET_CHARGE_LIMITS, request, NULL) == HDF_ERR_INVALID_PARAM);
        HdfSbufRecycle(request);
    }
    assert(PendingSampleRequests() == before);
    struct BatteryLimitRequest stop = {.disable = true};
    struct HdfSBuf *request = Buffer();
    assert(!BatteryWriteLimitRequest(request, NULL) && !HdfSbufGetDataSize(request));
    assert(BatteryWriteLimitRequest(request, &stop));
    assert(Dispatch(HDF_BATTERY_SET_CHARGE_LIMITS, request, NULL) == HDF_SUCCESS);
    assert(PendingSampleRequests() == before + 1);
    HdfSbufRecycle(request);
    assert(BatteryManagementStop(&config) == HDF_SUCCESS);
    StopService();
}

static void TestSnapshotRoundTrip(void)
{
    struct BatterySnapshot from = Complete();
    const uint32_t masks[] = {BATTERY_V2_FIELDS, BATTERY_V3_FIELDS, BATTERY_V4_FIELDS,
        BATTERY_ALL_FIELDS, BATTERY_ALL_FIELDS};
    for (size_t i = 0; i < 5; ++i) {
        struct HdfSBuf *buf = Buffer();
        struct BatterySnapshot to;
        assert(BatteryWriteSnapshot(buf, &from, versions[i]));
        assert(BatteryReadSnapshot(buf, &to));
        assert(to.validMask == masks[i] && to.sequence == from.sequence && to.sampledAtMs == from.sampledAtMs);
        assert(to.temperatureDeciC == -10 && to.currentUa == -230000);
        assert(to.currentAverageUa == (i >= 1 ? from.currentAverageUa : 0));
        assert(!strcmp(to.technology, i >= 1 ? "Li-ion" : ""));
        assert(to.remainingCapacityUah == (i >= 2 ? from.remainingCapacityUah : 0));
        assert(to.pluggedMaxCurrentUa == (i >= 3 ? from.pluggedMaxCurrentUa : 0));
        assert(to.devices[BATTERY_CHARGER].deviceId == (i >= 4 ? 12U : 0U));
        HdfSbufRecycle(buf);
    }
}

static void TestTruncatedSnapshots(void)
{
    struct BatterySnapshot from = Complete();
    for (uint32_t version = 2; version <= 6; ++version) {
        struct HdfSBuf *full = Buffer();
        assert(BatteryWriteSnapshot(full, &from, version));
        size_t size = HdfSbufGetDataSize(full);
        for (size_t length = 1; length < size; ++length) {
            struct HdfSBuf *partial = HdfSbufBind((uintptr_t)HdfSbufGetData(full), length);
            assert(partial);
            ExpectDecodeError(partial);
            HdfSbufRecycle(partial);
        }
        struct BatterySnapshot decoded;
        assert(BatteryReadSnapshot(full, &decoded));
        HdfSbufRecycle(full);
    }
}

static void TestEmptyAndNullCodec(void)
{
    struct HdfSBuf *buf = Buffer();
    struct BatterySnapshot s = Complete();
    ExpectDecodeError(buf);
    ExpectDecodeError(NULL);
    assert(!BatteryReadSnapshot(buf, NULL));
    assert(!BatteryWriteSnapshot(NULL, &s, 6));
    assert(!BatteryWriteSnapshot(buf, NULL, 6));
    assert(!BatteryWriteSnapshot(buf, &s, 1));
    assert(!BatteryWriteSnapshot(buf, &s, 7));
    assert(!HdfSbufGetDataSize(buf));
    HdfSbufRecycle(buf);
}

static void TestMalformedMeasurements(void)
{
    const struct BatterySnapshot invalid[] = {
        {.validMask = 1U << 31},
        {.validMask = BATTERY_CAPACITY, .capacityPercent = -1},
        {.validMask = BATTERY_CAPACITY, .capacityPercent = 101},
        {.validMask = BATTERY_PRESENT, .present = 2},
        {.validMask = BATTERY_HEALTH, .health = HDF_BATTERY_HEALTH_DEAD + 1},
        {.validMask = BATTERY_STATUS, .status = -1},
        {.validMask = BATTERY_PLUG, .plugged = HDF_BATTERY_PLUG_WIRELESS + 1},
        {.validMask = BATTERY_FULL_CAPACITY, .fullCapacityUah = 0},
        {.validMask = BATTERY_REMAINING_CAPACITY, .remainingCapacityUah = 1},
        {.validMask = BATTERY_FULL_CAPACITY | BATTERY_REMAINING_CAPACITY,
            .fullCapacityUah = 500, .remainingCapacityUah = 501},
        {.validMask = BATTERY_INPUT_LIMITS, .pluggedMaxCurrentUa = -1},
        {.validMask = BATTERY_INPUT_LIMITS, .pluggedMaxVoltageUv = -1},
        {.validMask = BATTERY_TECHNOLOGY},
    };
    struct HdfSBuf *buf = Buffer();
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        assert(!BatteryWriteSnapshot(buf, &invalid[i], 6));
        assert(!HdfSbufGetDataSize(buf));
    }
    struct BatterySnapshot unterminated = Complete();
    memset(unterminated.technology, 'X', sizeof(unterminated.technology));
    assert(!BatteryWriteSnapshot(buf, &unterminated, 6));
    assert(!HdfSbufGetDataSize(buf));
    HdfSbufRecycle(buf);
}

static void TestInvalidWireFields(void)
{
    /* Replace individual words in an otherwise valid V2 reply. */
    const uint32_t invalid[][2] = {
        {0, 1}, {0, 7}, {1, BATTERY_TECHNOLOGY}, {1, 1U << 31}, {2, 101},
        {2, UINT32_MAX}, {6, 2}, {7, HDF_BATTERY_HEALTH_DEAD + 1}, {8, 5}, {9, 4},
    };
    struct BatterySnapshot s = Complete();
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        struct HdfSBuf *buf = Buffer();
        assert(BatteryWriteSnapshot(buf, &s, 2));
        size_t offset = invalid[i][0] * sizeof(uint32_t);
        assert(offset + sizeof(uint32_t) <= HdfSbufGetDataSize(buf));
        memcpy(HdfSbufGetData(buf) + offset, &invalid[i][1], sizeof(uint32_t));
        ExpectDecodeError(buf);
        HdfSbufRecycle(buf);
    }
}

static void TestInvalidWireTechnology(void)
{
    /* V3 places the string after the V2 body and two additional int32s. */
    const size_t lengthOffset = 16 * sizeof(uint32_t);
    const int32_t invalid[] = {-1, 0, 1000, INT32_MAX};
    struct BatterySnapshot s = Complete();
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        struct HdfSBuf *buf = Buffer();
        assert(BatteryWriteSnapshot(buf, &s, 3));
        assert(HdfSbufGetDataSize(buf) > lengthOffset + sizeof(int32_t));
        memcpy(HdfSbufGetData(buf) + lengthOffset, &invalid[i], sizeof(int32_t));
        ExpectDecodeError(buf);
        HdfSbufRecycle(buf);
    }
}

static void TestInvalidDeviceDescriptors(void)
{
    struct BatteryDeviceInfo invalid[] = {
        {11, BATTERY_DEVICE_UNKNOWN, 0}, {11, BATTERY_DEVICE_EMPTY, 0},
        {0, BATTERY_DEVICE_READY, 0}, {11, BATTERY_DEVICE_STALE + 1, 0},
    };
    for (int role = 0; role < BATTERY_ROLE_COUNT; ++role) {
        for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
            struct BatterySnapshot s = Complete();
            s.devices[role] = invalid[i];
            struct HdfSBuf *buf = Buffer();
            assert(BatteryWriteSnapshot(buf, &s, 6));
            ExpectDecodeError(buf);
            HdfSbufRecycle(buf);
        }
    }
}

static void TestServiceBindFailure(void)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_batteryEntryHdfEntry;
    assert(entry->Bind(NULL) == HDF_ERR_INVALID_PARAM);
    assert(entry->Init(NULL) == HDF_ERR_INVALID_PARAM);
    assert(entry->Init(&service) == HDF_ERR_INVALID_PARAM);
    FailNextCalloc();
    assert(entry->Bind(&service) == HDF_ERR_MALLOC_FAIL && !service.service);
    StartService(false);
    StopService();
}

static void TestServiceInvalidPolicy(void)
{
    const struct HdfDriverEntry *entry = (const struct HdfDriverEntry *)g_batteryEntryHdfEntry;
    service.property = TestNode("bad_policy");
    assert(entry->Bind(&service) == HDF_SUCCESS);
    assert(entry->Init(&service) == HDF_ERR_INVALID_PARAM);
    entry->Release(&service);
    service.property = TestNode("fixed");
    StartService(true);
    StopService();
}

static void TestOversizeTechnology(void)
{
    /* Valid raw SBuf string, but one character too long for BatterySnapshot. */
    struct BatterySnapshot s = Complete();
    struct HdfSBuf *full = Buffer();
    assert(BatteryWriteSnapshot(full, &s, 3));
    struct HdfSBuf *packet = Buffer();
    assert(HdfSbufGetDataSize(full) >= 16 * sizeof(uint32_t));
    for (int i = 0; i < 16; ++i) {
        uint32_t word;
        assert(HdfSbufReadUint32(full, &word) && HdfSbufWriteUint32(packet, word));
    }
    char technology[BATTERY_TECHNOLOGY_SIZE + 1];
    memset(technology, 'T', sizeof(technology) - 1);
    technology[sizeof(technology) - 1] = '\0';
    assert(HdfSbufWriteString(packet, technology));
    ExpectDecodeError(packet);
    HdfSbufRecycle(packet);
    HdfSbufRecycle(full);
}

const struct NativeTest protocolTests[] = {
    {"protocol.PrefixCompatibility", TestPrefixCompatibility},
    {"protocol.OversizeTechnology", TestOversizeTechnology},
    {"protocol.DispatchArguments", TestDispatchArguments},
    {"protocol.VersionPrefixes", TestVersionPrefixes},
    {"protocol.InvalidPrefixWord", TestInvalidPrefixWord},
    {"protocol.ShortPrefixWord", TestShortPrefixWord},
    {"protocol.EmptyVersionFallback", TestEmptyVersionFallback},
    {"protocol.StaleServiceSnapshot", TestStaleServiceSnapshot},
    {"protocol.SmallReply", TestSmallReply},
    {"protocol.ManagementHeader", TestManagementHeader},
    {"protocol.ManagementHeaderErrors", TestManagementHeaderErrors},
    {"protocol.LimitRequestSize", TestLimitRequestSize},
    {"protocol.LimitFields", TestLimitFields},
    {"protocol.SnapshotRoundTrip", TestSnapshotRoundTrip},
    {"protocol.TruncatedSnapshots", TestTruncatedSnapshots},
    {"protocol.EmptyAndNullCodec", TestEmptyAndNullCodec},
    {"protocol.MalformedMeasurements", TestMalformedMeasurements},
    {"protocol.InvalidWireFields", TestInvalidWireFields},
    {"protocol.InvalidWireTechnology", TestInvalidWireTechnology},
    {"protocol.InvalidDeviceDescriptors", TestInvalidDeviceDescriptors},
    {"protocol.ServiceBindFailure", TestServiceBindFailure},
    {"protocol.ServiceInvalidPolicy", TestServiceInvalidPolicy},
    {NULL, NULL},
};
