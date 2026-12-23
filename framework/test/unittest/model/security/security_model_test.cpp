/*
 * Copyright (c) 2021-2024 Huawei Device Co., Ltd.
 *
 * HDF is dual licensed: you can use it either under the terms of
 * the GPL, or the BSD license, at your option.
 * See the LICENSE file in the root of this repository for complete details.
 */

#include <gtest/gtest.h>
#include <cstring>
#include <cstdint>
#include "securec.h"
#include "hdf_sbuf.h"
#include "hdf_base.h"
#include "osal_mem.h"
#include "osal_message.h"
#include "osal_msg_queue.h"

using namespace testing::ext;

#define HDF_LOG_TAG security_model_test

/* ============================================================
 * Security unit tests for framework/utils SBUF and message queue APIs.
 * Tests construct malformed inputs and feed them to real framework
 * functions to verify defensive behavior.
 * ============================================================ */

class SecurityModelTest : public testing::Test {
public:
    static void SetUpTestCase() {}
    static void TearDownTestCase() {}
    void SetUp() override {}
    void TearDown() override {}
};

/* ==================== SBUF Input Validation ==================== */

/**
 * @tc.name: SecuritySbufInsufficientData001
 * @tc.desc: Verify HdfSbufReadBuffer returns data smaller than uint32_t,
 *           confirming SBUF preserves exact write size for caller validation.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySbufInsufficientData001, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    /* Write only 1 byte — insufficient for uint32_t dereference */
    uint8_t smallData = 0x42;
    ASSERT_TRUE(HdfSbufWriteUint8(sbuf, smallData));

    /* WriteUint8 and ReadBuffer use different SBUF data types;
     * use WriteBuffer/ReadBuffer pair for consistent buffer semantics */
    struct HdfSBuf *sbuf2 = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf2, nullptr);
    ASSERT_TRUE(HdfSbufWriteBuffer(sbuf2, &smallData, sizeof(uint8_t)));

    const void *data = nullptr;
    uint32_t dataSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf2, &data, &dataSize));

    /* SBUF preserves the 1-byte write; caller must check dataSize before cast */
    EXPECT_EQ(dataSize, sizeof(uint8_t));
    EXPECT_LT(dataSize, sizeof(uint32_t));

    HdfSbufRecycle(sbuf);
    HdfSbufRecycle(sbuf2);
}

/**
 * @tc.name: SecuritySbufExactData001
 * @tc.desc: Verify HdfSbufReadBuffer returns exact uint32_t data for safe dereference.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySbufExactData001, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    uint32_t testData = 0x12345678;
    ASSERT_TRUE(HdfSbufWriteBuffer(sbuf, &testData, sizeof(uint32_t)));

    const void *data = nullptr;
    uint32_t dataSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf, &data, &dataSize));

    EXPECT_EQ(dataSize, sizeof(uint32_t));

    HdfSbufRecycle(sbuf);
}

/**
 * @tc.name: SecuritySbufEmptyRead001
 * @tc.desc: Verify HdfSbufReadBuffer on empty SBUF returns false.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySbufEmptyRead001, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    const void *data = nullptr;
    uint32_t dataSize = 0;
    EXPECT_FALSE(HdfSbufReadBuffer(sbuf, &data, &dataSize));

    HdfSbufRecycle(sbuf);
}

/**
 * @tc.name: SecuritySbufReadBeyondData001
 * @tc.desc: Verify HdfSbufReadUint32 fails after buffer exhausted.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecuritySbufReadBeyondData001, TestSize.Level1)
{
    struct HdfSBuf *sbuf = HdfSbufObtainDefaultSize();
    ASSERT_NE(sbuf, nullptr);

    uint8_t writeData[] = {0x01, 0x02, 0x03};
    ASSERT_TRUE(HdfSbufWriteBuffer(sbuf, writeData, sizeof(writeData)));

    const void *readData = nullptr;
    uint32_t readSize = 0;
    ASSERT_TRUE(HdfSbufReadBuffer(sbuf, &readData, &readSize));
    EXPECT_EQ(readSize, sizeof(writeData));

    /* Attempt to read uint32_t beyond available 3 bytes — must fail */
    uint32_t extra = 0;
    EXPECT_FALSE(HdfSbufReadUint32(sbuf, &extra));

    HdfSbufRecycle(sbuf);
}

/* ==================== Memory Allocation Safety ==================== */

/**
 * @tc.name: SecurityMemAllocFree001
 * @tc.desc: Verify OsalMemCalloc/OsalMemFree lifecycle: alloc, use, free, NULL.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMemAllocFree001, TestSize.Level1)
{
    void *ptr = OsalMemCalloc(1024);
    ASSERT_NE(ptr, nullptr);

    (void)memset_s(ptr, 1024, 0, 1024);

    OsalMemFree(ptr);
    ptr = nullptr;

    EXPECT_EQ(ptr, nullptr);
}

/**
 * @tc.name: SecurityMemAllocFree002
 * @tc.desc: Verify OsalMemFree(NULL) is safe (no crash, per API contract).
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMemAllocFree002, TestSize.Level1)
{
    /* OsalMemFree is documented to accept NULL per osal_mem.h */
    OsalMemFree(nullptr);
    SUCCEED();
}

/* ==================== Safe Function Return Value ==================== */

/**
 * @tc.name: SecurityMemcpySCheck001
 * @tc.desc: Verify memcpy_s returns non-EOK when dest smaller than src.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMemcpySCheck001, TestSize.Level1)
{
    uint8_t dst[32] = {0};
    uint8_t src[64] = {0};

    errno_t err = memcpy_s(dst, sizeof(dst), src, sizeof(src));
    EXPECT_NE(err, EOK);
}

/**
 * @tc.name: SecurityStrcpySCheck001
 * @tc.desc: Verify strcpy_s returns EOK for valid copy and non-EOK for overflow.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityStrcpySCheck001, TestSize.Level1)
{
    char dst[16] = {0};
    const char *src = "Hello World";

    errno_t err = strcpy_s(dst, sizeof(dst), src);
    EXPECT_EQ(err, EOK);
    EXPECT_STREQ(dst, "Hello World");

    const char *longSrc = "This string is way too long for the destination buffer";
    err = strcpy_s(dst, sizeof(dst), longSrc);
    EXPECT_NE(err, EOK);
}

/* ==================== Message Queue Lifecycle ==================== */

/**
 * @tc.name: SecurityMsgObtainRecycle001
 * @tc.desc: Verify HdfMessageObtain(0) allocates and HdfMessageRecycle frees.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMsgObtainRecycle001, TestSize.Level1)
{
    struct HdfMessage *msg = HdfMessageObtain(0);
    ASSERT_NE(msg, nullptr);
    HdfMessageRecycle(msg);

    msg = HdfMessageObtain(sizeof(int32_t) * 4);
    ASSERT_NE(msg, nullptr);
    HdfMessageRecycle(msg);
}

/**
 * @tc.name: SecurityMsgQueueLifecycle001
 * @tc.desc: Verify HdfMessageQueue init/enqueue/destroy lifecycle with proper cleanup.
 * @tc.type: FUNC
 * @tc.require: SR000HDFSEC
 */
HWTEST_F(SecurityModelTest, SecurityMsgQueueLifecycle001, TestSize.Level1)
{
    struct HdfMessageQueue queue;
    /* OsalMessageQueueInit returns void per osal_msg_queue.h API */
    OsalMessageQueueInit(&queue);

    struct HdfMessage *msg = HdfMessageObtain(0);
    if (msg == nullptr) {
        OsalMessageQueueDestroy(&queue);
        FAIL() << "HdfMessageObtain failed";
        return;
    }

    /* HdfMessageQueueEnqueue returns void per osal_msg_queue.h API;
     * it always succeeds (list insert under lock) and transfers ownership */
    HdfMessageQueueEnqueue(&queue, msg, 0);

    /* Destroy flushes and frees all enqueued messages */
    OsalMessageQueueDestroy(&queue);

    SUCCEED();
}
