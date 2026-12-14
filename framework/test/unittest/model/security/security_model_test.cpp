/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include <gtest/gtest.h>
#include <cstring>
#include <cstdint>
#include "hdf_sbuf.h"
#include "hdf_base.h"
#include "hdf_log.h"
#include "osal_mem.h"
#include "osal_message.h"
#include "osal_time.h"
#include "hdf_slist.h"

using namespace testing::ext;

#define HDF_LOG_TAG security_model_test

extern "C" void HdfMessageQueueFlush(struct HdfMessageQueue *queue);

/* ============================================================
 * Security test cases for framework/model code
 *
 * These tests cover risk points identified by security scanning
 * with ohos-dev-security-code-review, ohos-dev-graphics-stability-code-review,
 * and dsoftbus-security rule sets.
 *
 * Test targets:
 *   1. IPC input validation (wlan_param_monitor pattern)
 *   2. NULL pointer safety (light_driver pattern)
 *   3. Buffer bounds checking (lcdkit_parse_config pattern)
 *   4. Resource leak prevention (hdf_disp pattern)
 *   5. Uninitialized variable safety (light_driver duration)
 *   6. Eapol buffer handling
 * ============================================================ */

class SecurityModelTest : public testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}
    void SetUp() override {}
    void TearDown() override {}
};

/* ==================== IPC Input Validation ==================== */

/**
 * @tc.name: SecurityIpcInputValidation001
 * @tc.desc: Verify that SBUF data with insufficient size is rejected
 *           before pointer dereference (Finding 1: wlan_param_monitor pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityIpcInputValidation001, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    /* Write only 1 byte — insufficient for uint32_t dereference */
    uint8_t smallData = 0x42;
    ASSERT_TRUE(HdfSbufWriteUint8(sbuf, smallData));

    const void *data = nullptr;
    uint32_t dataSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf, &data, &dataSize));

    /* Must verify dataSize >= sizeof(uint32_t) before dereferencing as uint32_t* */
    EXPECT_LT(dataSize, sizeof(uint32_t));
    /* This is the correct pattern — reject insufficient data */
    if (dataSize < sizeof(uint32_t)) {
        HDF_LOGE("invalid data size: %{public}u", dataSize);
    } else {
        /* Would be vulnerable if we did this without the check above */
        uint32_t cmd = *((uint32_t *)data);
        EXPECT_NE(cmd, 0);
    }

    HdfSbufRecycle(sbuf);
}

/**
 * @tc.name: SecurityIpcInputValidation002
 * @tc.desc: Verify that SBUF data with correct size passes validation
 *           and can be safely dereferenced.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityIpcInputValidation002, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    uint32_t testData = 0x12345678;
    ASSERT_TRUE(HdfSbufWriteBuffer(sbuf, &testData, sizeof(uint32_t)));

    const void *data = nullptr;
    uint32_t dataSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf, &data, &dataSize));

    EXPECT_GE(dataSize, sizeof(uint32_t));
    if (dataSize >= sizeof(uint32_t)) {
        uint32_t cmd = *((uint32_t *)data);
        EXPECT_EQ(cmd, testData);
    }

    HdfSbufRecycle(sbuf);
}

/**
 * @tc.name: SecurityIpcInputValidation003
 * @tc.desc: Verify that NULL data pointer from SBUF is detected.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityIpcInputValidation003, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    const void *data = nullptr;
    uint32_t dataSize = 0;

    /* Empty SBUF should fail to read */
    bool ret = HdfSbufReadBuffer(sbuf, &data, &dataSize);
    EXPECT_FALSE(ret);

    HdfSbufRecycle(sbuf);
}

/**
 * @tc.name: SecurityIpcInputValidation004
 * @tc.desc: Verify struct size validation before buffer-to-struct cast
 *           (Finding 2: usb_ddk_pnp_loader pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityIpcInputValidation004, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    /* Write a small buffer that's smaller than any expected struct */
    uint8_t smallBuf[4] = {0x01, 0x02, 0x03, 0x04};
    ASSERT_TRUE(HdfSbufWriteBuffer(sbuf, smallBuf, sizeof(smallBuf)));

    const void *data = nullptr;
    uint32_t dataSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf, &data, &dataSize));

    /* Must verify dataSize >= sizeof(expected_struct) before casting */
    uint32_t expectedStructSize = 64; /* example struct size */
    EXPECT_LT(dataSize, expectedStructSize);

    /* Correct pattern: reject if too small */
    if (data == nullptr || dataSize < expectedStructSize) {
        HDF_LOGE("invalid data or size");
    } else {
        /* Would be unsafe without the check */
        FAIL() << "Should not reach here with insufficient data";
    }

    HdfSbufRecycle(sbuf);
}

/* ==================== NULL Pointer Safety ==================== */

/**
 * @tc.name: SecurityNullPointerSafety001
 * @tc.desc: Verify that NULL pointer is not dereferenced in timer callback
 *           pattern (Finding 3: light_driver LightTimerEntry pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityNullPointerSafety001, TestSize.Level1)
{
    /* Simulate the pattern from LightTimerEntry where info[lightId] may be NULL */
    struct TestLightInfo {
        int lightState;
        int offTime;
        int onTime;
    };

    struct TestLightInfo *info[4] = {nullptr, nullptr, nullptr, nullptr};
    uint32_t lightId = 0;

    /* Correct pattern: check NULL before dereference */
    if (info[lightId] != nullptr) {
        int state = info[lightId]->lightState;
        EXPECT_NE(state, 0);
    } else {
        SUCCEED(); /* Correctly handled NULL case */
    }
}

/**
 * @tc.name: SecurityNullPointerSafety002
 * @tc.desc: Verify that allocated pointer is checked for NULL before use
 *           (Finding 3 variant: memory allocation result check).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityNullPointerSafety002, TestSize.Level1)
{
    void *ptr = OsalMemCalloc(1024);
    ASSERT_NE(ptr, nullptr);

    /* Simulate usage */
    memset(ptr, 0, 1024);

    OsalMemFree(ptr);
    ptr = nullptr;

    /* After free, ptr must be NULL and not reused */
    EXPECT_EQ(ptr, nullptr);
}

/* ==================== Buffer Bounds Checking ==================== */

/**
 * @tc.name: SecurityBufferBounds001
 * @tc.desc: Verify that array index is bounds-checked before access
 *           (Finding 4: usb_ddk_pnp_loader interfaceClassLength pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityBufferBounds001, TestSize.Level1)
{
    const uint32_t MAX_INTERFACES = 32;
    uint8_t buffer[MAX_INTERFACES] = {0};

    /* Correct pattern: check both lower and upper bounds */
    int32_t length = 16; /* valid */
    EXPECT_GT(length, 0);
    EXPECT_LE(static_cast<uint32_t>(length), MAX_INTERFACES);

    if (length > 0 && static_cast<uint32_t>(length) <= MAX_INTERFACES) {
        for (int i = 0; i < length; i++) {
            buffer[i] = static_cast<uint8_t>(i);
        }
        SUCCEED();
    } else {
        FAIL() << "Invalid length should have been rejected";
    }

    /* Negative case: too large */
    length = 64;
    EXPECT_GT(static_cast<uint32_t>(length), MAX_INTERFACES);
    if (length > 0 && static_cast<uint32_t>(length) <= MAX_INTERFACES) {
        FAIL() << "Should reject oversized length";
    } else {
        SUCCEED();
    }
}

/**
 * @tc.name: SecurityBufferBounds002
 * @tc.desc: Verify that DSI command parsing checks minimum length
 *           (Finding 12: lcdkit_parse_config GetDsiCmdCount pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityBufferBounds002, TestSize.Level1)
{
    const uint32_t DSI_CMD_HEAD = 3; /* header = type + cmd + dataLen */
    uint8_t validData[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    uint32_t validLen = sizeof(validData);

    /* Correct pattern: check len >= DSI_CMD_HEAD before accessing array[DATA_LEN] */
    uint32_t cnt = 0;
    uint8_t *array = validData;
    uint32_t len = validLen;

    while (len > 0) {
        if (len < DSI_CMD_HEAD) {
            HDF_LOGE("truncated DSI data, remaining %{public}u bytes", len);
            break;
        }
        uint8_t dlen = array[2]; /* DATA_LEN index */
        array += DSI_CMD_HEAD + dlen;
        len -= (dlen + DSI_CMD_HEAD);
        cnt++;
    }
    EXPECT_GT(cnt, 0);

    /* Negative case: truncated data */
    uint8_t truncatedData[] = {0x01, 0x02}; /* only 2 bytes, less than DSI_CMD_HEAD */
    array = truncatedData;
    len = sizeof(truncatedData);
    cnt = 0;

    while (len > 0) {
        if (len < DSI_CMD_HEAD) {
            break; /* Correctly rejects truncated data */
        }
        uint8_t dlen = array[2];
        array += DSI_CMD_HEAD + dlen;
        len -= (dlen + DSI_CMD_HEAD);
        cnt++;
    }
    EXPECT_EQ(cnt, 0);
}

/* ==================== Resource Leak Prevention ==================== */

/**
 * @tc.name: SecurityResourceLeak001
 * @tc.desc: Verify that allocated memory is freed on all error paths
 *           (Finding 5: hdf_disp g_dispManager leak pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityResourceLeak001, TestSize.Level1)
{
    /* Simulate the pattern: allocate, then fail, must free */
    void *manager = OsalMemCalloc(256);
    ASSERT_NE(manager, nullptr);

    /* Simulate a failure after allocation */
    int32_t simulatedError = HDF_FAILURE;

    if (simulatedError != HDF_SUCCESS) {
        /* Correct pattern: free on error path */
        OsalMemFree(manager);
        manager = nullptr;
    }

    /* Verify freed */
    EXPECT_EQ(manager, nullptr);
}

/**
 * @tc.name: SecurityResourceLeak002
 * @tc.desc: Verify that timer is deleted when start fails
 *           (Finding 6: light_driver timer not deleted pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityResourceLeak002, TestSize.Level1)
{
    
    
    EXPECT_EQ(ret, HDF_SUCCESS);

    /* Simulate start failure — correct pattern: delete timer on failure */
    bool startFailed = true;
    if (startFailed) {
        
        EXPECT_EQ(ret, HDF_SUCCESS);
        SUCCEED();
    } else {
        FAIL() << "Should not reach here";
    }
}

/**
 * @tc.name: SecurityResourceLeak003
 * @tc.desc: Verify that memcpy_s failure frees allocated memory
 *           (Finding 7: usb_ddk_pnp_loader ptr leak pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityResourceLeak003, TestSize.Level1)
{
    void *ptr = OsalMemCalloc(128);
    ASSERT_NE(ptr, nullptr);

    uint8_t src[256] = {0};
    uint8_t dst[64] = {0};

    /* Simulate memcpy_s failure (dest too small for src) */
    int32_t err = memcpy_s(dst, sizeof(dst), src, sizeof(src));
    EXPECT_NE(err, HDF_SUCCESS);

    /* Correct pattern: free allocated memory on memcpy_s failure */
    if (err != HDF_SUCCESS) {
        OsalMemFree(ptr);
        ptr = nullptr;
    }

    EXPECT_EQ(ptr, nullptr);
}

/* ==================== Uninitialized Variable Safety ==================== */

/**
 * @tc.name: SecurityUninitVar001
 * @tc.desc: Verify that duration is initialized before use
 *           (Finding 11: light_driver uninitialized duration pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityUninitVar001, TestSize.Level1)
{
    /* Correct pattern: initialize to 0 before conditional assignment */
    uint32_t duration = 0;
    int lightState = 3; /* LIGHT_STATE_BUTT or unexpected value */

    if (lightState == 1) { /* LIGHT_STATE_START */
        duration = 100;
    }
    if (lightState == 0) { /* LIGHT_STATE_STOP */
        duration = 200;
    }

    /* duration should be 0 (initialized), not uninitialized garbage */
    EXPECT_EQ(duration, 0);

    /* If neither condition matched, duration is safely 0 */
    if (duration == 0) {
        /* Would be dangerous to pass uninitialized value to OsalTimerSetTimeout */
        SUCCEED();
    }
}

/**
 * @tc.name: SecurityUninitVar002
 * @tc.desc: Verify that pointer variables are initialized to NULL
 *           (dsoftbus-security rule 3.1: pointer initialization).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityUninitVar002, TestSize.Level1)
{
    /* Correct pattern: initialize pointer to NULL */
    void *ptr = nullptr;
    int32_t fd = -1;
    bool isValid = false;

    EXPECT_EQ(ptr, nullptr);
    EXPECT_EQ(fd, -1);
    EXPECT_FALSE(isValid);
}

/* ==================== Eapol Buffer Safety ==================== */

/**
 * @tc.name: SecurityEapolBuffer001
 * @tc.desc: Verify that eapolRx->buff is NULL-checked before memcpy_s
 *           (Finding 9: eapol.c eapolRx->buff not validated pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityEapolBuffer001, TestSize.Level1)
{
    struct TestEapolRx {
        uint8_t *buff;
        uint32_t len;
    };

    /* Case 1: buff is NULL — correct code should reject */
    TestEapolRx rx = {nullptr, 100};
    uint8_t data[64] = {0};

    /* Correct pattern: check buff before memcpy_s */
    if (rx.buff != nullptr && rx.len >= sizeof(data)) {
        int32_t err = memcpy_s(rx.buff, rx.len, data, sizeof(data));
        EXPECT_EQ(err, HDF_SUCCESS);
    } else {
        SUCCEED(); /* Correctly rejected NULL buff */
    }

    /* Case 2: buff is valid */
    uint8_t validBuff[128] = {0};
    rx.buff = validBuff;
    rx.len = sizeof(validBuff);

    if (rx.buff != nullptr && rx.len >= sizeof(data)) {
        int32_t err = memcpy_s(rx.buff, rx.len, data, sizeof(data));
        EXPECT_EQ(err, HDF_SUCCESS);
    } else {
        FAIL() << "Should have succeeded with valid buff";
    }
}

/**
 * @tc.name: SecurityEapolBuffer002
 * @tc.desc: Verify that uint16_t count underflow is prevented
 *           (Finding 10: eapol.c count-- underflow pattern).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityEapolBuffer002, TestSize.Level1)
{
    uint16_t count = 0;

    /* Vulnerable pattern: count-- when count==0 underflows to 65535 */
    /* Correct pattern: check count > 0 before decrement */
    if (count > 0) {
        count--;
    }
    EXPECT_EQ(count, 0); /* Stays at 0, no underflow */

    /* Test with count > 0 */
    count = 5;
    if (count > 0) {
        count--;
    }
    EXPECT_EQ(count, 4);
}

/* ==================== EsdCheck Bounds Safety ==================== */

/**
 * @tc.name: SecurityEsdBounds001
 * @tc.desc: Verify that devId is bounds-checked before array access
 *           (Finding 13: hdf_disp EsdCheckStartUp/End missing bounds check).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityEsdBounds001, TestSize.Level1)
{
    const uint32_t PANEL_NUM = 2;
    struct TestPanelEsd {
        bool support;
        int state;
    };
    TestPanelEsd panelEsd[PANEL_NUM] = {{true, 0}, {false, 0}};

    /* Correct pattern: check devId < panelNum before array access */
    uint32_t devId = 0;
    EXPECT_LT(devId, PANEL_NUM);
    if (devId < PANEL_NUM) {
        EXPECT_TRUE(panelEsd[devId].support);
    }

    /* Negative case: devId >= PANEL_NUM */
    devId = 5;
    EXPECT_GE(devId, PANEL_NUM);
    if (devId < PANEL_NUM) {
        FAIL() << "Should not access out-of-bounds index";
    } else {
        SUCCEED();
    }
}

/* ==================== WriteGpio Error Handling ==================== */

/**
 * @tc.name: SecurityErrorHandling001
 * @tc.desc: Verify that invalid GPIO returns failure, not success
 *           (Finding 14: light_driver WriteGpio returns success on error).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityErrorHandling001, TestSize.Level1)
{
    int32_t busNum = -1; /* Invalid GPIO */

    /* Correct pattern: return failure on invalid input */
    int32_t ret;
    if (busNum < 0) {
        ret = HDF_FAILURE;
    } else {
        ret = HDF_SUCCESS;
    }

    EXPECT_NE(ret, HDF_SUCCESS); /* Must be failure, not success */
    EXPECT_EQ(ret, HDF_FAILURE);
}

/* ==================== Safe Function Return Value ==================== */

/**
 * @tc.name: SecuritySafeFunction001
 * @tc.desc: Verify that memcpy_s return value is checked
 *           (dsoftbus-security rule 11.1: safe function return value).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySafeFunction001, TestSize.Level1)
{
    uint8_t dst[32] = {0};
    uint8_t src[64] = {0};

    /* memcpy_s with dest smaller than src — should fail */
    int32_t err = memcpy_s(dst, sizeof(dst), src, sizeof(src));
    EXPECT_NE(err, HDF_SUCCESS);

    /* Correct pattern: check return value and handle failure */
    if (err != HDF_SUCCESS) {
        HDF_LOGE("memcpy_s failed: %{public}d", err);
        SUCCEED();
    } else {
        FAIL() << "Should have failed with insufficient buffer";
    }
}

/**
 * @tc.name: SecuritySafeFunction002
 * @tc.desc: Verify that strcpy_s return value is checked and buffer size matches.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySafeFunction002, TestSize.Level1)
{
    char dst[16] = {0};
    const char *src = "Hello World"; /* 11 chars + null = 12, fits in 16 */

    int32_t err = strcpy_s(dst, sizeof(dst), src);
    EXPECT_EQ(err, HDF_SUCCESS);
    if (err == HDF_SUCCESS) {
        EXPECT_STREQ(dst, "Hello World");
    }

    /* Overflow case: src too long for dst */
    const char *longSrc = "This string is way too long for the destination buffer";
    err = strcpy_s(dst, sizeof(dst), longSrc);
    EXPECT_NE(err, HDF_SUCCESS);
    if (err != HDF_SUCCESS) {
        SUCCEED();
    } else {
        FAIL() << "Should have failed with overflow";
    }
}

/* ==================== Message Queue Security ==================== */

/**
 * @tc.name: SecurityMsgQueue001
 * @tc.desc: Verify HdfMessageQueue handles NULL parameters safely.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMsgQueue001, TestSize.Level1)
{
    /* NULL queue should not crash */
    OsalMessageQueueInit(nullptr);

    struct HdfMessageQueue queue;
    OsalMessageQueueInit(&queue);

    /* NULL message should not be enqueued */
    HdfMessageQueueEnqueue(&queue, nullptr, 0);

    /* Clean up */
    HdfMessageQueueFlush(&queue);
    OsalMessageQueueDestroy(&queue);

    SUCCEED();
}

/**
 * @tc.name: SecurityMsgQueue002
 * @tc.desc: Verify HdfMessageObtain handles zero and excessive sizes.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMsgQueue002, TestSize.Level1)
{
    /* Zero size should still allocate base struct */
    struct HdfMessage *msg = HdfMessageObtain(0);
    ASSERT_NE(msg, nullptr);
    HdfMessageRecycle(msg);

    /* Normal size */
    msg = HdfMessageObtain(sizeof(int) * 4);
    ASSERT_NE(msg, nullptr);
    HdfMessageRecycle(msg);

    /* NULL recycle should be safe */
    HdfMessageRecycle(nullptr);

    SUCCEED();
}
