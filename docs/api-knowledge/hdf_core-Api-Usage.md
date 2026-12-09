# hdf_core API 使用场景

- 模块：hdf_core
- 基线提交：`876a1818a2aff227beca78af77318f102db110f5`
- 生成日期：2026-11-20
- 路径约定：代码路径相对模块根 `drivers/hdf_core/`
- 交叉引用：机制原理见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)，实体生命周期见 [../knowledge/hdf-Entity.md](../knowledge/hdf-Entity.md)，编码约束见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md)

本文给出 5 个典型端到端使用场景，覆盖核心 API 的调用链与注意事项。代码为示意骨架，编译/类型以真实头文件为准。

---

## 场景 1：用户态绑定 HDF 服务并发送调用

**目标**：用户态进程通过服务名绑定一个已发布的 HDF 驱动服务，构造请求 SBUF 并同步 `Dispatch`，读取回复。

**涉及 API**：`HdfIoServiceBind`、`HdfIoServiceDispatch`、`HdfSbufTypedObtain`、`HdfSbufWriteUint32`、`HdfSbufReadUint32`、`HdfSbufRecycle`、`HdfIoServiceRecycle`（见 `interfaces/inner_api/core/hdf_io_service_if.h`、`interfaces/inner_api/utils/hdf_sbuf.h`）。

```c
#include "hdf_io_service_if.h"
#include "hdf_sbuf.h"
#include "hdf_base.h"

#define SAMPLE_SERVICE_NAME "sample_service"
#define CMD_SAMPLE_GET_INFO 1

int32_t QuerySampleInfo(uint32_t input, uint32_t *outInfo)
{
    struct HdfIoService *svc = HdfIoServiceBind(SAMPLE_SERVICE_NAME);
    if (svc == NULL) {
        return HDF_FAILURE; /* 服务未发布或 SELinux 拦截 */
    }
    struct HdfSBuf *data = HdfSbufTypedObtain(SBUF_IPC);
    struct HdfSBuf *reply = HdfSbufTypedObtain(SBUF_IPC);
    int32_t ret = HDF_ERR_MALLOC_FAIL;
    if (data == NULL || reply == NULL) {
        goto END;
    }
    if (!HdfSbufWriteUint32(data, input)) {
        ret = HDF_ERR_INVALID_PARAM;
        goto END;
    }
    ret = HdfIoServiceDispatch(svc, CMD_SAMPLE_GET_INFO, data, reply);
    if (ret != HDF_SUCCESS) {
        goto END;
    }
    if (!HdfSbufReadUint32(reply, outInfo)) {
        ret = HDF_ERR_NODATA;
        goto END;
    }
END:
    HdfSbufRecycle(data);
    HdfSbufRecycle(reply);
    HdfIoServiceRecycle(svc); /* 与 Bind 配对，释放 fd */
    return ret;
}
```

**注意事项**：
- `HdfIoServiceBind` 走 `/dev/hdf/<serviceName>` 节点（见 `interfaces/inner_api/core/hdf_io_service.h:18` 的 `DEV_NODE_PATH`），失败返回 `NULL`，常见原因是服务未发布、`serviceName` 与 HCS 不符或 SELinux `.te` 未放行。
- `HdfIoServiceDispatch` 为同步阻塞；用户态间 IPC 用 `SBUF_IPC`，用户↔内核用 `SBUF_RAW`（见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md) SBUF 序列化段）。
- `data`/`reply` 必须成对 `HdfSbufRecycle`；`HdfIoServiceBind` 的 `svc` 必须成对 `HdfIoServiceRecycle`，否则 fd 泄漏。

---

## 场景 2：驱动注册与设备节点发布

**目标**：驱动开发者实现 `HdfDriverEntry`，在 `Bind` 绑定服务接口、`Init` 完成硬件初始化并读取 HCS 属性，框架通过 `HDF_INIT` 收集并在 devhost 进程加载时调用。

**涉及 API**：`HdfDriverEntry`、`HDF_INIT`、`IDeviceIoService`、`HdfDeviceObject`、`DeviceResourceIface`（见 `interfaces/inner_api/host/shared/hdf_device_desc.h`、`interfaces/inner_api/utils/device_resource_if.h`）。

```c
#include "hdf_device_desc.h"
#include "device_resource_if.h"
#include "hdf_base.h"
#include "hdf_log.h"

#define SAMPLE_MODULE_NAME "sample_driver"

static int32_t SampleDispatch(struct HdfDeviceIoClient *client, int cmdId,
                              struct HdfSBuf *data, struct HdfSBuf *reply)
{
    if (client == NULL || client->device == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    /* 按 cmdId 处理，写 reply */
    return HDF_SUCCESS;
}

static struct IDeviceIoService g_sampleService = {
    .Open = NULL,
    .Dispatch = SampleDispatch,
    .Release = NULL,
};

static int32_t SampleBind(struct HdfDeviceObject *deviceObject)
{
    if (deviceObject == NULL) {
        return HDF_ERR_INVALID_OBJECT;
    }
    deviceObject->service = &g_sampleService; /* 仅绑定，不初始化硬件 */
    return HDF_SUCCESS;
}

static int32_t SampleInit(struct HdfDeviceObject *deviceObject)
{
    const struct DeviceResourceNode *node = deviceObject->property;
    const struct DeviceResourceIface *iface = DeviceResourceGetIface(HDF_CONFIG_SOURCE);
    uint32_t regBase = 0;
    if (iface == NULL || node == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (iface->GetUint32(node, "regBase", &regBase, 0) != HDF_SUCCESS) {
        HDF_LOGE("SampleInit: missing regBase");
        return HDF_ERR_INVALID_PARAM;
    }
    /* 用 regBase 做硬件初始化 */
    return HDF_SUCCESS;
}

static void SampleRelease(struct HdfDeviceObject *deviceObject)
{
    /* 幂等释放，Init 失败时框架也会调用 */
}

struct HdfDriverEntry g_sampleEntry = {
    .moduleVersion = 1,
    .moduleName = SAMPLE_MODULE_NAME,
    .Bind = SampleBind,
    .Init = SampleInit,
    .Release = SampleRelease,
};

HDF_INIT(g_sampleEntry); /* 经链接段收集，由 devhost 加载时调用 */
```

**配套 HCS（示意）**：

```
root {
    device_info {
        match_attr = "hdf_manager";
        template host {
            hostName = "";
            priority = 100;
        }
        sample_host :: host {
            hostName = "sample_host";
            sample_device :: device {
                device0 :: deviceNode {
                    policy = 1;              /* SERVICE_POLICY_PUBLIC */
                    priority = 100;
                    preload = 0;             /* DEVICE_PRELOAD_ENABLE */
                    moduleName = "sample_driver"; /* 与 HdfDriverEntry.moduleName 匹配 */
                    serviceName = "sample_service";
                    deviceMatchAttr = "sample_config";
                }
            }
        }
    }
}
```

**注意事项**：
- `Bind` 只绑定 `deviceObject->service`，禁止做硬件 IO；硬件初始化放 `Init`。`Init` 失败框架仍会调 `Release`，故 `Release` 须幂等（见 [../knowledge/hdf-Entity.md](../knowledge/hdf-Entity.md) 生命周期段）。
- `moduleName` 必须与 HCS `deviceNode.moduleName` 完全一致，框架据此匹配驱动（见 [../knowledge/hdf_devhost.md](../knowledge/hdf_devhost.md) 驱动加载机制）。
- `policy`（`ServicePolicy`）决定服务可见性；用户态需 `SERVICE_POLICY_PUBLIC`/`SERVICE_POLICY_CAPACITY`。
- `DeviceResourceGetIface(HDF_CONFIG_SOURCE)` 获取的 `DeviceResourceIface*` 为单例，无需释放；`GetUint32` 等返回 `HDF_STATUS`，属性缺失不崩溃。

---

## 场景 3：设备电源管理（休眠唤醒）

**目标**：驱动注册 `IPowerEventListener`，在系统休眠/唤醒或按需 acquire/release 时被回调；通过 `HDF_POWER_DYNAMIC_CTRL` 模式阻止设备进入低功耗。

**涉及 API**：`PowerManagementMode`、`IPowerEventListener`、`HdfPmRegisterPowerListener`、`HdfPmUnregisterPowerListener`、`HdfPmAcquireDevice`、`HdfPmReleaseDevice`、`HdfPmSetMode`（见 `interfaces/inner_api/host/shared/hdf_pm.h`）。

```c
#include "hdf_device_desc.h"
#include "hdf_pm.h"
#include "hdf_base.h"

static int SampleSuspend(struct HdfDeviceObject *deviceObject)
{
    /* 关时钟/总线/寄存器保持，禁止长时间阻塞 */
    return HDF_SUCCESS;
}

static int SampleResume(struct HdfDeviceObject *deviceObject)
{
    /* 恢复时钟/总线，禁止长时间阻塞 */
    return HDF_SUCCESS;
}

static const struct IPowerEventListener g_pmListener = {
    .Suspend = SampleSuspend,
    .Resume = SampleResume,
    .DozeSuspend = NULL,
    .DozeResume = NULL,
};

static int32_t SampleInit(struct HdfDeviceObject *deviceObject)
{
    HdfPmSetMode(deviceObject, HDF_POWER_DYNAMIC_CTRL);
    return HdfPmRegisterPowerListener(deviceObject, &g_pmListener);
}

static void SampleRelease(struct HdfDeviceObject *deviceObject)
{
    HdfPmUnregisterPowerListener(deviceObject, &g_pmListener);
}

/* 业务活跃期阻止休眠 */
void SampleBeginActive(struct HdfDeviceObject *deviceObject)
{
    HdfPmAcquireDevice(deviceObject); /* 与 ReleaseDevice 配对，引用计数 */
}

void SampleEndActive(struct HdfDeviceObject *deviceObject)
{
    HdfPmReleaseDevice(deviceObject);
}
```

**注意事项**：
- `HDF_POWER_SYS_CTRL`：系统统一休眠唤醒，由系统电源管理驱动触发 `Suspend/Resume`；`HDF_POWER_DYNAMIC_CTRL`：驱动按需 `AcquireDevice/ReleaseDevice` 阻止设备休眠（见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md) 电源管理段）。
- `HdfPmAcquireDevice/ReleaseDevice` 必须配对（内部引用计数），不配对会导致设备无法休眠。
- `Suspend/Resume` 回调在电源管理线程，禁止长时间阻塞或调用可能睡眠的路径外 API；`Async` 变体在 HDF 工作线程执行，避免在 `Dispatch` 上下文阻塞。
- `HdfPmUnregisterPowerListener` 须在 `Release` 阶段调用，避免悬空回调。

---

## 场景 4：HCS 配置读取

**目标**：驱动 `Init` 阶段从配置树读取节点属性（标量/数组/字符串/子节点），用于参数化驱动行为。

**涉及 API**：`DeviceResourceIface`（`GetRootNode`、`GetUint32`、`GetString`、`GetUint32Array`、`GetChildNode`、`GetNodeByMatchAttr`）（见 `interfaces/inner_api/utils/device_resource_if.h`）。

```c
#include "device_resource_if.h"
#include "hdf_base.h"

static int32_t ParseSampleConfig(const struct DeviceResourceNode *node)
{
    const struct DeviceResourceIface *iface = DeviceResourceGetIface(HDF_CONFIG_SOURCE);
    if (iface == NULL || node == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    uint32_t irq = 0;
    const char *name = NULL;
    uint32_t pins[4] = {0};
    uint32_t pinNum = 0;
    if (iface->GetUint32(node, "irq", &irq, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (iface->GetString(node, "name", &name, NULL) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    /* 读数组：先取元素数，再取数组 */
    if (iface->GetElemNum(node, "pins", &pinNum) != HDF_SUCCESS || pinNum > 4) {
        return HDF_ERR_OUT_OF_RANGE;
    }
    if (iface->GetUint32Array(node, "pins", pins, pinNum, 0) != HDF_SUCCESS) {
        return HDF_ERR_INVALID_PARAM;
    }
    /* 遍历子节点 */
    const struct DeviceResourceNode *child = iface->GetChildNode(node, "sub");
    if (child != NULL) {
        /* 递归解析 */
    }
    return HDF_SUCCESS;
}
```

**配套 HCS（示意）**：

```
root {
    platform {
        sample_config :: deviceNode {
            match_attr = "sample_config";
            irq = 42;
            name = "sample0";
            pins = [10, 11, 12, 13];
            sub {
                reg = 0x2000_0000;
            }
        }
    }
}
```

**注意事项**：
- 配置树在框架启动时由 `.hcb`（`hc-gen` 编译产物）一次性构建，运行期只读；`GetRootNode`/`GetChildNode` 返回静态指针，无需释放。
- `deviceObject->property` 在 `LOSCFG_DRIVERS_HDF_CONFIG_MACRO` 宏配置模式下退化为 `deviceMatchAttr` 字符串，需用 `DeviceResourceGetIface` 适配（见 `interfaces/inner_api/host/shared/hdf_device_desc.h:100-104` 条件编译）。
- `GetUint32Array` 的 `length` 须 ≤ 调用方缓冲区大小，溢出返回失败；属性类型与配置不符（如配置是字符串却调 `GetUint32`）会失败但不崩溃。
- `.hcs` 改动后须用 `hc-gen`（`framework/tools/hc-gen/`）重编译并回归历史 `.hcs`（见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md)）。

---

## 场景 5：HDI 服务按需加载

**目标**：系统服务初次访问某 HDI 接口时，通过 `IDeviceManager` 按需加载驱动，获取 `IServiceManager` 查询服务句柄，并在空闲时卸载。

**涉及 API**：`IDeviceManager::Get/LoadDevice/UnloadDevice`、`IServiceManager::Get/GetService/ListServiceByInterfaceDesc`、`RegisterServiceStatusListener`、`LoadHdiImpl/UnloadHdiImpl`（见 `interfaces/inner_api/hdi/idevmgr_hdi.h`、`interfaces/inner_api/hdi/iservmgr_hdi.h`、`interfaces/inner_api/hdi/hdi_support.h`）。

```cpp
#include "idevmgr_hdi.h"
#include "iservmgr_hdi.h"
#include "hdi_base.h"
#include "hdf_base.h"

using namespace OHOS::HDI::DeviceManager::V1_0;
using namespace OHOS::HDI::ServiceManager::V1_0;

int32_t AcquireHdiService(const std::string &serviceName, sptr<IRemoteObject> &out)
{
    auto devMgr = IDeviceManager::Get();
    if (devMgr == nullptr) {
        return HDF_FAILURE;
    }
    int32_t ret = devMgr->LoadDevice(serviceName); /* 拉起 hostId 对应 devhost 并加载 deviceNode */
    if (ret != HDF_SUCCESS && ret != HDF_ERR_DEVICE_BUSY) {
        return ret; /* 已加载会返回 BUSY，可继续 */
    }
    auto svcMgr = IServiceManager::Get();
    if (svcMgr == nullptr) {
        return HDF_FAILURE;
    }
    out = svcMgr->GetService(serviceName.c_str()); /* 返回 IRemoteObject */
    if (out == nullptr) {
        return HDF_ERR_NO_DEVICE_SERVICE;
    }
    /* out 由 sptr 引用计数管理，使用期保持强引用 */
    return HDF_SUCCESS;
}

void ReleaseHdiService(const std::string &serviceName)
{
    auto devMgr = IDeviceManager::Get();
    if (devMgr != nullptr) {
        devMgr->UnloadDevice(serviceName); /* 与 LoadDevice 配对 */
    }
}
```

**C 语言按需加载变体**（`hdi_support.h`，适用于按接口描述符加载实现库）：

```c
#include "hdi_support.h"

void *impl = LoadHdiImpl("HDI.Sample.V1_0", "sample_service_impl");
/* ... 使用 impl ... */
UnloadHdiImpl("HDI.Sample.V1_0", "sample_service_impl", impl);
```

**注意事项**：
- `LoadDevice` 触发 `hdf_devmgr` 拉起对应 hostId 的 `DevHostService` 进程并加载 HCS `deviceNode`（`preload=DEVICE_PRELOAD_DISABLE` 的驱动走按需加载，见 [../knowledge/hdf_devmgr.md](../knowledge/hdf_devmgr.md) 设备生命周期段）。
- `LoadDevice`/`UnloadDevice` 必须配对，泄漏会导致 devhost 进程残留。重复 `LoadDevice` 返回 `HDF_ERR_DEVICE_BUSY` 但服务已可用。
- `GetService` 返回的 `IRemoteObject*` 由 `sptr` 管理引用计数，使用期保持强引用即可，无需手动释放。
- `ListServiceByInterfaceDesc` 用于按接口描述符发现多实现（如多个 sensor 实现），`interfaceDesc` 须与 `DECLARE_HDI_DESCRIPTOR` 值一致。
- `LoadHdiImpl/UnloadHdiImpl` 是进程内实现库的动态加载（`dlopen` `HDF_LIBRARY_FULL_PATH`），与 `IDeviceManager::LoadDevice`（跨进程拉起 devhost）是两种不同机制，不可混用。
- HDI 接口签名由 `drivers/interface/` 的 IDL 经 `hdi-gen` 生成，生成物不可手改（见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md) Do not）；改 IDL 需升版本号并联动下游仓 PR。
