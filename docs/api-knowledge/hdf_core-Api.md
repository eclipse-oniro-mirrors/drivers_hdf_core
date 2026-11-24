# hdf_core API 实体知识

- 模块：hdf_core
- 基线提交：`876a1818a2aff227beca78af77318f102db110f5`
- 生成日期：2026-11-20
- 路径约定：代码路径相对模块根 `drivers/hdf_core/`
- 五维说明：每张表覆盖「接口定义 / 实现入口 / 调用者与消费者 / 约束与限制 / 错误码与兼容性」五维
- 交叉引用：机制原理见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)，术语见 [../knowledge/glossary.md](../knowledge/glossary.md)，编码约束见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md)，实体生命周期见 [../knowledge/hdf-Entity.md](../knowledge/hdf-Entity.md)

---

## 1. Core IO 服务

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/core/hdf_io_service_if.h`、`interfaces/inner_api/core/hdf_io_service.h`。核心符号：`HdfIoServiceBind(serviceName)`、`HdfIoServiceRecycle(service)`、`HdfIoServiceDispatch(ioService, cmdId, data, reply)`、`HdfIoServiceGroupObtain/Recycle/AddService/RemoveService/RegisterListener`、`HdfDeviceRegisterEventListener/UnregisterEventListener`、`HdfIoServicePublish/Remove`、`SvcMgrIoserviceGet/Release`。结构体：`HdfIoService`、`HdfIoDispatcher`、`HdfDevEventlistener`、`ServiceStatusListener`、`ServiceStatus`、`enum ServiceStatusType`。 |
| 实现入口 | `framework/core/shared/src/hdf_io_service.c`（绑定/分发/服务组/事件监听）、`framework/core/shared/src/svcmgr_ioservice.c`（服务状态监听 C++ 桥）、`framework/core/adapter/vnode/src/hdf_vnode_adapter.c`（`/dev/hdf/` 设备节点适配）。 |
| 调用者与消费者 | 平台设备用户态 API（`framework/support/platform/<设备>/if_u.c`，如 `xxx_if_u.c` 基于 `HdfIoServiceBind` + SBUF）、系统服务（SAMgr/SA）、`hdf_dbg` 工具、应用框架。驱动侧通过 `HdfIoServicePublish` 发布服务。 |
| 约束与限制 | `HdfIoServiceBind` 返回的 `HdfIoService*` 必须成对 `HdfIoServiceRecycle` 释放，避免 fd 泄漏；`Dispatch` 为同步阻塞调用，单次 payload ≤ 512KB（`HdfSbufWriteBuffer`）；监听器回调在 HDF 内部线程触发，禁止阻塞或调用 `HdfIoServiceBind/Recycle` 同步操作；服务名需与 HCS `deviceNode` 的 `serviceName` 一致。 |
| 错误码与兼容性 | 返回 `HDF_STATUS`（见 [第11节](#11-utils-错误码-hdf_status)）；`HdfIoServiceBind` 失败返回 `NULL`，`HdfIoServiceDispatch` 失败返回 `HDF_FAILURE`/`HDF_ERR_TIMEOUT`。属最高兼容性等级（`interfaces/inner_api/`），禁止改签名/参数语义；新增 cmdId 不得复用已占用值。 |

> 服务状态监听机制与 Manager-Host IPC 原理见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)，跨进程模型见 [../knowledge/hdf_devmgr.md](../knowledge/hdf_devmgr.md)。

## 2. HDI 设备管理

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/hdi/idevmgr_hdi.h`（C++）。`class IDeviceManager : public HdiBase`，`DECLARE_HDI_DESCRIPTOR(u"HDI.IDeviceManager.V1_0")`；接口：`static sptr<IDeviceManager> Get()`、`LoadDevice(serviceName)`、`UnloadDevice(serviceName)`、`ListAllDevice(deviceInfos)`、`ListAllHost(pidList)`。数据结构：`DevInfo{devId, servName, deviceName}`、`HdiDevHostInfo{hostName, hostId, devInfo[]}`。命令字：`interfaces/inner_api/hdi/hdf_device_manager_interface_code.h`。C 入口：`interfaces/inner_api/hdi/devmgr_hdi.h`。 |
| 实现入口 | `adapter/uhdf2/hdi/src/idevmgr_client.cpp`（client 实现，持 `IRemoteObject`）、`adapter/uhdf2/hdi/src/devmgr_client.c`（C 包装）；服务端在 `hdf_devmgr` 进程（见 [../knowledge/hdf_devmgr.md](../knowledge/hdf_devmgr.md)）。 |
| 调用者与消费者 | 系统服务（如 SAMgr 触发按需加载）、HDI 客户端、`drivers/interface/` 下生成的 HDI 调用方。 |
| 约束与限制 | `LoadDevice` 触发 `hdf_devmgr` 拉起对应 hostId 的 `DevHostService` 进程并加载 `deviceNode`；`UnloadDevice` 反向卸载，必须成对，泄漏会导致 devhost 进程残留。`serviceName` 须与 HCS 注册一致。`ListAllHost` 返回各 hostId 的 pid。调用方需具备 SELinux 访问权限（IPC 受 `.te` 约束）。 |
| 错误码与兼容性 | 成功 `HDF_SUCCESS`；失败返回 `HDF_ERR_INVALID_PARAM`/`HDF_ERR_TIMEOUT`/`HDF_ERR_DEVICE_BUSY`。`IDeviceManager` 接口签名属跨仓契约（`drivers/interface` IDL 生成），改 IDL 需升版本号并重跑 `hdi-gen`。 |

## 3. HDI 服务管理

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/hdi/iservmgr_hdi.h`（C++）。`class IServiceManager : public HdiBase`，`DECLARE_HDI_DESCRIPTOR(u"HDI.IServiceManager.V1_0")`；接口：`static sptr<IServiceManager> Get()`、`GetService(serviceName) -> sptr<IRemoteObject>`、`ListAllService(serviceInfos)`、`RegisterServiceStatusListener(listener, deviceClass)`、`UnregisterServiceStatusListener(listener)`、`ListServiceByInterfaceDesc(serviceNames, interfaceDesc)`。数据结构：`HdiServiceInfo{serviceName, devClass, devId}`。C 入口：`interfaces/inner_api/hdi/servmgr_hdi.h`。 |
| 实现入口 | `adapter/uhdf2/hdi/src/iservmgr_client.cpp`（client）、`adapter/uhdf2/hdi/src/servmgr_client.c`（C 包装）、`adapter/uhdf2/hdi/src/servstat_listener.c` + `servstat_listener_stub.cpp`（监听 stub）。对象收集器：`adapter/uhdf2/hdi/src/object_collector.cpp`、`stub_collector.cpp`。 |
| 调用者与消费者 | HDI 客户端 SDK（`libhdi`）、系统服务获取 HDI 句柄、`ListServiceByInterfaceDesc` 用于按接口描述符发现实现（多实现选择）。 |
| 约束与限制 | `GetService` 返回的 `IRemoteObject*` 引用计数由 `sptr` 管理；`RegisterServiceStatusListener` 的 `deviceClass` 决定监听范围，监听器须 `Unregister` 配对。`ListServiceByInterfaceDesc` 的 `interfaceDesc` 须与 `DECLARE_HDI_DESCRIPTOR` 值一致。 |
| 错误码与兼容性 | 成功 `HDF_SUCCESS`；`GetService` 失败返回 `nullptr`（服务未发布/未加载）。接口签名稳定，改 IDL 需升版本并联动下游仓（`drivers/interface`、`drivers/peripheral`）。 |

> HDI 框架基类 `HdiBase` 与 `DECLARE_HDI_DESCRIPTOR` 见 `interfaces/inner_api/hdi/hdi_base.h`（[术语表](../knowledge/glossary.md)）。

## 4. Host 驱动生命周期

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/host/shared/hdf_device_desc.h`。`struct HdfDriverEntry{moduleVersion, moduleName, Bind, Init, Release}`，`HDF_INIT(module)` 宏注册；`struct HdfDeviceObject{service, property, deviceClass, priv}`；`struct IDeviceIoService{object, Open, Dispatch, Release}`；`struct HdfDeviceIoClient{device, priv}`；`struct SubscriberCallback{deviceObject, OnServiceConnected}`。函数：`HdfDeviceSubscribeService`、`HdfDeviceSendEvent`、`HdfDeviceSendEventToClient`、`HdfDeviceGetServiceName`、`HdfDeviceSetClass`、`DevSvcManagerClntGetService`。枚举：`ServicePolicy`、`DevicePreload`。 |
| 实现入口 | `framework/core/host/src/hdf_device_object.c`（设备对象/订阅/事件）、`framework/core/host/src/hdf_device_node.c`（节点生命周期）、`adapter/uhdf2/host/src/devhost_service_full.c`（devhost 服务）、`adapter/uhdf2/host/src/driver_loader_full.c`（驱动加载）、`adapter/uhdf2/host/src/hdf_devsvc_manager_clnt.c`（服务管理客户端）。 |
| 调用者与消费者 | 驱动开发者（实现 `HdfDriverEntry`）、`drivers/peripheral` 实现、vendor 驱动；框架通过 `hdf_device_section.h` 链接段收集 `HDF_INIT` 注册项。 |
| 约束与限制 | `Bind` 仅绑定 `deviceObject->service`，不做硬件初始化；硬件初始化放 `Init`；`Release` 必须幂等且可重入（异常加载也触发）。`Init` 失败框架仍调 `Release`。`HdfDeviceSubscribeService` 仅同 host 内可用。`HdfDeviceSendEvent` 广播给所有注册监听者，`HdfDeviceSendEventToClient` 定向单 client。`ServicePolicy` 决定服务可见性（`SERVICE_POLICY_NONE/PUBLIC/CAPACITY/FRIENDLY/PRIVATE`）。 |
| 错误码与兼容性 | `Bind/Init` 返回 `HDF_SUCCESS`（0）成功，非 0 失败；`Release` 无返回值。`HdfDriverEntry` 结构体布局稳定（ABI 依赖），改字段会破坏已编译驱动。生命周期阶段定义见 [../knowledge/hdf-Entity.md](../knowledge/hdf-Entity.md)。 |

## 5. Host 电源管理

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/host/shared/hdf_pm.h`。`enum PowerManagementMode{HDF_POWER_SYS_CTRL, HDF_POWER_DYNAMIC_CTRL, HDF_POWER_MODE_MAX}`；`struct IPowerEventListener{DozeResume, DozeSuspend, Resume, Suspend}`（函数指针，参数 `HdfDeviceObject*`）。函数：`HdfPmRegisterPowerListener(deviceObject, listener)`、`HdfPmUnregisterPowerListener(deviceObject, listener)`、`HdfPmAcquireDevice(deviceObject)`、`HdfPmReleaseDevice(deviceObject)`、`HdfPmAcquireDeviceAsync`、`HdfPmReleaseDeviceAsync`、`HdfPmSetMode(deviceObject, mode)`。 |
| 实现入口 | `adapter/uhdf2/host/src/hdf_pm_reg.c`（注册/唤醒逻辑）、`framework/core/host/src/`（节点状态机联动）。依赖 `interfaces/inner_api/utils/osal_sysevent.h`。 |
| 调用者与消费者 | 实现电源感知的驱动（display/audio/sensor 等 model 层）、系统电源管理服务。 |
| 约束与限制 | `HDF_POWER_SYS_CTRL`：系统统一休眠唤醒（由系统电源管理驱动）；`HDF_POWER_DYNAMIC_CTRL`：驱动按需 acquire/release 设备。`HdfPmAcquireDevice/ReleaseDevice` 必须配对，用于阻止设备进入低功耗；`Async` 变体在 HDF 工作线程执行，避免在 `Dispatch` 上下文阻塞。`Suspend/Resume` 回调禁止睡眠锁之外的长时间阻塞。`OsalSysEventHandler` 注册见 `osal_sysevent.h`。 |
| 错误码与兼容性 | `HdfPmRegisterPowerListener` 返回 `HDF_STATUS`；`HdfPmAcquireDevice/ReleaseDevice` 无返回值。`HDF_POWER_MODE_MAX` 为哨兵不可用。模式切换需在驱动 `Init` 后、`Release` 前。电源状态机细节见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)。 |

## 6. OSAL 互斥锁

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/osal/shared/osal_mutex.h`。`struct OsalMutex{void *realMutex}`；`OSAL_DECLARE_MUTEX(mutex)` 宏；函数：`OsalMutexInit(mutex)`、`OsalMutexDestroy(mutex)`、`OsalMutexLock(mutex)`、`OsalMutexTimedLock(mutex, ms)`、`OsalMutexUnlock(mutex)`。 |
| 实现入口 | 用户态 POSIX：`framework/support/posix/src/osal_mutex.c`；内核态：`adapter/khdf/<内核>/osal/osal_mutex.c`（Linux/LiteOS-A/LiteOS-M/UniProton/HongMeng 各一份）；小型系统：`adapter/uhdf/posix/`。 |
| 调用者与消费者 | 所有驱动与框架内部并发保护（`framework/core/`、`framework/support/platform/`、`adapter/uhdf2/`）。 |
| 约束与限制 | `OsalMutexLock` 不可在中断上下文/持有自旋锁时调用；`OsalMutexTimedLock` 的 `ms` 用 `HDF_WAIT_FOREVER(0xFFFFFFFF)` 表示永久等待；`Init/Destroy` 必须配对，重复 `Destroy` 行为未定义；同一线程不可递归 `Lock`（POSIX 实现为 `pthread_mutex_t`，默认非递归）。 |
| 错误码与兼容性 | 返回 `HDF_SUCCESS`/`HDF_FAILURE`/`HDF_ERR_INVALID_PARAM`/`HDF_ERR_TIMEOUT`。`OsalMutex` 结构体 ABI 稳定（`realMutex` 指针实现），改字段破坏跨内核兼容；OSAL 接口签名属最高兼容性等级。OSAL 实现归属见 [../knowledge/module-map.md](../knowledge/module-map.md)。 |

## 7. OSAL 自旋锁

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/osal/shared/osal_spinlock.h`。`typedef struct{void *realSpinlock} OsalSpinlock`；`OSAL_DECLARE_SPINLOCK(spinlock)` 宏；函数：`OsalSpinInit/Destroy/Lock/Unlock`、`OsalSpinLockIrq/UnlockIrq`（关/开 IRQ）、`OsalSpinLockIrqSave/UnlockIrqRestore`（保存/恢复 IRQ 状态 via `flags`）。 |
| 实现入口 | 用户态 POSIX：`framework/support/posix/src/osal_spinlock.c`（POSIX 下退化为 mutex）；内核态：`adapter/khdf/<内核>/osal/osal_spinlock.c`。 |
| 调用者与消费者 | 中断上下文或 ISR 关联的驱动（platform 设备 core 层、`adapter/khdf/` 内核驱动）、`framework/core/host/` 节点状态保护。 |
| 约束与限制 | 持锁期间禁止睡眠/调度/调用可能睡眠的 API（`OsalMutexLock`/`OsalMemAlloc`/`OsalSleep`）；`LockIrqSave` 返回的 `flags` 必须原样传给 `UnlockIrqRestore`；用户态 POSIX 实现不真正关 IRQ，仅保证互斥，不可依赖其 IRQ 语义。 |
| 错误码与兼容性 | 返回 `HDF_SUCCESS`/`HDF_FAILURE`/`HDF_ERR_INVALID_PARAM`/`HDF_ERR_MALLOC_FAIL`。内核态与用户态语义存在天然差异（POSIX 无 IRQ），跨态代码不可假设 IRQ 行为。 |

## 8. OSAL 线程

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/osal/shared/osal_thread.h`。`enum OSAL_THREAD_PRIORITY{OSAL_THREAD_PRI_LOW, _DEFAULT, _HIGH, _HIGHEST}`；`struct OsalThreadParam{name, stackSize, priority, policy}`；`struct OsalThread{void *realThread}`；`OSAL_DECLARE_THREAD(thread)` 宏；`typedef int (*OsalThreadEntry)(void*)`；函数：`OsalThreadCreate(thread, entry, para)`、`OsalThreadBind(thread, cpuID)`、`OsalThreadStart(thread, param)`、`OsalThreadDestroy(thread)`、`OsalThreadSuspend(thread)`、`OsalThreadResume(thread)`。 |
| 实现入口 | 用户态 POSIX：`framework/support/posix/src/osal_thread.c`（`pthread_create`/`pthread_setaffinity_np`）；内核态：`adapter/khdf/<内核>/osal/osal_thread.c`（kthread/tasklet）。 |
| 调用者与消费者 | 框架工作线程（`framework/core/host/` 的 `hdf_device_thread.c` 处理 `Dispatch` 异步任务）、驱动自建工作线程、平台设备轮询。 |
| 约束与限制 | 线程创建即 detached 态，`Destroy` 仅释放框架资源、不 join；调用方须先让线程退出循环再 `Destroy`。`OsalThreadBind` 必须在 `Start` 前、`Create` 后调用。`stackSize` 过小会栈溢出。用户态线程退出靠 `entry` 返回；内核态依赖 kthread 机制。 |
| 错误码与兼容性 | 返回 `HDF_SUCCESS`/`HDF_FAILURE`/`HDF_ERR_INVALID_PARAM`/`HDF_ERR_MALLOC_FAIL`/`HDF_ERR_THREAD_CREATE_FAIL`(-10)。`OsalThreadParam` 结构体字段稳定，新增字段需放尾部并保持兼容。 |

## 9. Utils SBUF

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/utils/hdf_sbuf.h`。`enum HdfSbufType{SBUF_RAW=0, SBUF_IPC, SBUF_IPC_HW, SBUF_TYPE_MAX}`；创建：`HdfSbufObtain(capacity)`、`HdfSbufObtainDefaultSize()`、`HdfSbufTypedObtain(type)`、`HdfSbufTypedObtainCapacity(type, capacity)`、`HdfSbufBind(base, size)`、`HdfSbufTypedBind(type, base, size)`、`HdfSbufTypedObtainInplace(type, impl)`；读写：`HdfSbufWrite/Read{Buffer, UnpadBuffer, Uint8/16/32/64, Int8/16/32/64, String, String16, Float, Double, FileDescriptor, RemoteService}`；管理：`HdfSbufRecycle`、`HdfSbufFlush`、`HdfSbufMove`、`HdfSbufCopy`、`HdfSbufGetData/GetDataSize/SetDataSize/GetCapacity`、`HdfSbufGetImpl`、`HdfSbufTransDataOwnership`。 |
| 实现入口 | `framework/utils/src/hdf_sbuf.c`（基础 RAW 实现）、`adapter/uhdf2/ipc/src/`（`SBUF_IPC` 基于 OHOS C++ IPC 的实现，产物 `libhdf_ipc_adapter.z.so`）。 |
| 调用者与消费者 | 所有跨边界数据传递：用户态↔内核态（`SBUF_RAW`）、进程间（`SBUF_IPC`）。平台设备 `xxx_if_u.c`、HDI proxy/stub 序列化、`HdfIoServiceDispatch` 的 data/reply。 |
| 约束与限制 | `SBUF_RAW` 不支持 `String16/Float/Double/FileDescriptor/RemoteService`（仅基础标量 + buffer/string）；`SBUF_IPC_HW` 为保留位，启用前须架构评审（见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md) Ask before 第 4 条）。`HdfSbufWriteBuffer` 单次 ≤ 512KB。`HdfSbufReadBuffer` 返回的内存归 SBuf 管理，SBuf `Recycle` 后失效。`HdfSbufBind` 的 base 内存默认由调用方释放，`TransDataOwnership` 后转交 SBuf。 |
| 错误码与兼容性 | Write/Read 系列返回 `bool`；`HdfSbufWriteRemoteService` 返回 `int32_t`（0 成功）。SBUF wire-format 跨版本兼容，改格式需给迁移方案；`HdfSbufType` 枚举值稳定不可重排。序列化机制见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)。 |

## 10. Utils 配置解析

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/utils/device_resource_if.h`。`struct DeviceResourceAttr{name, value, next}`；`struct DeviceResourceNode{name, hashValue, attrData, parent, child, sibling}`；`struct DeviceResourceIface`（函数指针表）：`GetRootNode()`、`GetBool/Uint8/Uint16/Uint32/Uint64/String(node, attrName, &value)` + `GetUint8Array/Uint16Array/Uint32Array/Uint64Array`、`GetChildNode(node, childName)`、`GetNodeByMatchAttr(node, attrName, &value)` 等。`enum DeviceResourceType{HDF_CONFIG_SOURCE, INVALID}`。辅助：`interfaces/inner_api/utils/hcs_tree_if.h`（`HcsTreeIf`）、`hcs_dm_parser.h`。 |
| 实现入口 | `framework/utils/src/hcs_parser/device_resource_if.c`（`DeviceResourceIface` 实现）、`framework/utils/src/hcs_parser/hcs_tree_if.c`（树操作）、`framework/utils/src/hcs_parser/hcs_blob_if.c`（`.hcb` 二进制加载）。 |
| 调用者与消费者 | 驱动 `Init` 阶段读取 HCS 属性（`deviceObject->property` → `DeviceResourceNode*`）；`framework/support/platform/`、`framework/model/`、vendor 驱动。 |
| 约束与限制 | 配置树在框架启动时由 `.hcb` 一次性构建，运行期只读；`GetRootNode` 返回静态指针，无需释放；`property` 在 `LOSCFG_DRIVERS_HDF_CONFIG_MACRO` 下退化为 `deviceMatchAttr` 字符串（宏配置模式）。属性缺失返回 `HDF_ERR_INVALID_PARAM`/`HDF_FAILURE`，不崩溃。`hc-gen` 编译期保证类型匹配，运行期 `GetUintXX` 与配置类型不符会失败。 |
| 错误码与兼容性 | 返回 `HDF_STATUS`。`.hcb` 二进制格式变更需跨版本兼容；HCS 语法变更须先扩 `hc-gen`（`framework/tools/hc-gen/`）并回归历史 `.hcs`。HCS 解析原理见 [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md)。 |

## 11. Utils 错误码 (HDF_STATUS)

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/utils/hdf_base.h`。`typedef enum{...} HDF_STATUS`。通用段：`HDF_SUCCESS=0`、`HDF_FAILURE=-1`、`HDF_ERR_NOT_SUPPORT=-2`、`HDF_ERR_INVALID_PARAM=-3`、`HDF_ERR_INVALID_OBJECT=-4`、`HDF_ERR_MALLOC_FAIL=-6`、`HDF_ERR_TIMEOUT=-7`、`HDF_ERR_THREAD_CREATE_FAIL=-10`、`HDF_ERR_QUEUE_FULL=-15`、`HDF_ERR_DEVICE_BUSY=-16`、`HDF_ERR_IO=-17`、`HDF_ERR_BAD_FD=-18`、`HDF_ERR_NOPERM=-19`、`HDF_ERR_OUT_OF_RANGE=-20`。BSP 段：`HDF_BSP_ERR_START=-100`，`HDF_BSP_ERR_NUM(v)` 宏，`HDF_BSP_ERR_OP=-101`、`HDF_ERR_BSP_PLT_API_ERR=-102`、`HDF_PAL_ERR_DEV_CREATE=-103`、`HDF_PAL_ERR_INNER=-104`。Device 段：`HDF_DEV_ERR_START=-200`，`HDF_DEV_ERR_NUM(v)`，`HDF_DEV_ERR_NO_MEMORY=-201`、`HDF_DEV_ERR_NO_DEVICE=-202`、`HDF_DEV_ERR_NO_DEVICE_SERVICE=-203`、`HDF_DEV_ERR_DEV_INIT_FAIL=-204`、`HDF_DEV_ERR_PUBLISH_FAIL=-205`、`HDF_DEV_ERR_ATTACHDEV_FAIL=-206`、`HDF_DEV_ERR_NODATA=-207`、`HDF_DEV_ERR_NORANGE=-208`、`HDF_DEV_ERR_OP=-210`、`HDF_DEV_ERR_NETDOWN=-211`。配套宏：`HDF_WAIT_FOREVER`、`HDF_ARRAY_SIZE`、`HDF_KILO_UNIT`、`HDF_LIBRARY_FULL_PATH` 等。 |
| 实现入口 | （仅枚举与宏定义，无实现）。 |
| 调用者与消费者 | HDF 全栈所有函数返回值统一用 `HDF_STATUS`；平台设备、HDI、OSAL、IPC、model 层均消费。 |
| 约束与限制 | **错误码只能新增，不得复用/改值/删除**（见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md) Do not）；新增必须落在已划定段（通用/BSP/Device）内，不得越段；`HDF_FAILURE=-1` 为 OS 底层调用失败的兜底，业务场景应使用更具体的码值。 |
| 错误码与兼容性 | 枚举值即 ABI，改值会破坏调用方 `switch` 判定。改错误码定义需 SIG-Driver Maintainer + 兼容性评审（高风险）。调用方判错应优先判 `== HDF_SUCCESS` 或 `< 0`，避免依赖具体负值。 |

## 12. IPC 远程服务

| 维度 | 内容 |
|---|---|
| 接口定义 | `interfaces/inner_api/ipc/hdf_remote_service.h`（C）。`struct HdfRemoteDispatcher{Dispatch, DispatchAsync}`；`struct HdfDeathRecipient{OnRemoteDied}`；`struct HdfRemoteService{object, target, dispatcher, index}`；函数：`HdfRemoteServiceObtain(object, dispatcher)`、`HdfRemoteServiceRecycle(service)`、`HdfRemoteServiceAddDeathRecipient(service, recipient)`、`HdfRemoteServiceRemoveDeathRecipient`、`HdfRemoteServiceRegister(serviceId, service)`、`HdfRemoteServiceGet(serviceId)`、`HdfRemoteServiceSetInterfaceDesc`、`HdfRemoteServiceWriteInterfaceToken`、`HdfRemoteServiceCheckInterfaceToken`、`HdfRemoteGetCallingPid/Uid/Sid`、`HdfRemoteServiceDefaultDispatch`。C++ 基类：`interfaces/inner_api/ipc/iproxy_broker.h`（`template<typename INTERFACE> class IProxyBroker`、`hdi_facecast`、`hdi_objcast`）。SBUF-IPC 桥：`interfaces/inner_api/ipc/hdf_sbuf_ipc.h`。 |
| 实现入口 | `adapter/uhdf2/ipc/src/hdf_remote_service.c`（C 实现，桥接 OHOS C++ IPC）、`adapter/uhdf2/ipc/src/`（IPC 适配，产物 `libhdf_ipc_adapter.z.so`）。`iproxy_broker.h` 为模板头文件，实例化于各 HDI proxy。 |
| 调用者与消费者 | HDI proxy/stub（`drivers/interface` 生成物）、用户态驱动服务发布、`adapter/uhdf2/ipc/` 桥接层、`HdfIoService` 在 `SBUF_IPC` 场景下的底层实现。 |
| 约束与限制 | `HdfRemoteServiceObtain` 与 `Recycle` 配对；`Dispatch` 同步、`DispatchAsync` 不同步等待回复。`DeathRecipient` 的 `OnRemoteDied` 在 IPC binder 线程回调，禁止阻塞。`HdfRemoteGetCallingPid/Uid/Sid` 用于权限校验，必须在 `Dispatch` 上下文调用（非该上下文返回值未定义）。`adapter/uhdf2/ipc/` 仅做桥接，不承载业务逻辑（见 [../knowledge/coding-standards.md](../knowledge/coding-standards.md) Do not）。 |
| 错误码与兼容性 | `Dispatch` 返回 `int`（0 成功，负值失败）；`Obtain` 返回 `NULL` 表示失败。接口令牌校验失败返回 `false`。C 接口签名稳定；`IProxyBroker` 模板接口稳定。新增 IPC 接口需同步 SELinux `.te`（`security_selinux_adapter` 仓）。IPC 机制见 [../knowledge/hdf_devmgr.md](../knowledge/hdf_devmgr.md)。 |
