# hdf_core API 清单（API Inventory）

- 模块名：hdf_core
- 基线提交：`876a1818a2aff227beca78af77318f102db110f5`
- 生成日期：2026-11-20
- 路径约定：本文代码路径均相对模块根 `drivers/hdf_core/`
- 知识交叉引用：背景机制与术语见 [../knowledge/](../knowledge/)（[architecture.md](../knowledge/architecture.md)、[glossary.md](../knowledge/glossary.md)、[hdf-Technology.md](../knowledge/hdf-Technology.md)、[coding-standards.md](../knowledge/coding-standards.md)）

## 概览

hdf_core 对外暴露 4 类 API 面，合计 14 组：

- A1 Inner API：6 组，位于 `interfaces/inner_api/`（core / hdi / host / ipc / osal / utils），是跨模块稳定内部 API，最高兼容性等级。
- A3 HDI：HDI 框架基础类与按需加载入口（本仓 `interfaces/inner_api/hdi/`）+ 跨仓 IDL 接口定义（`drivers/interface/`，本仓不承载业务 IDL）。
- A7 CLI/Tools：6 个工具（`framework/tools/`），不属运行时 API，但属于开发态契约。
- A8 Config：HCS 文本（`.hcs`）→ 二进制（`.hcb`，由 `hc-gen` 编译）+ `bundle.json` 中 7 个 `header_base` 声明。

## API 类别总表

| API 类别 | 覆盖内容 | 主要消费者 | 稳定性 | 详细条目 |
|---|---|---|---|---|
| A1 Inner API / core | 用户态绑定/分发 HDF 服务、服务状态监听、设备类枚举 | 系统服务、平台设备用户态 API、应用框架 | 稳定（跨模块） | [core 组](#core-组-inner_apicore) |
| A1 Inner API / hdi | HDI 设备管理、服务管理、服务状态监听、按需加载、HDI 基类与对象收集器 | 系统服务、HDI 客户端、`drivers/interface` IDL 生成物 | 稳定（跨模块） | [hdi 组](#hdi-组-inner_apihdi) |
| A1 Inner API / host | `HdfDriverEntry` 生命周期、设备对象、服务订阅、事件上报、电源管理 | 驱动开发者、`drivers/peripheral`、vendor 驱动 | 稳定（跨模块） | [host 组](#host-组-inner_apihost) |
| A1 Inner API / ipc | C 语言 IPC 远程服务、死亡通知、调用方身份、C++ proxy 基类 | HDI proxy/stub、用户态驱动 IPC 桥接 | 稳定（跨模块） | [ipc 组](#ipc-组-inner_apiipc) |
| A1 Inner API / osal | OS 抽象层：mutex/spinlock/sem/thread/timer/atomic/mem/file/time | 所有驱动与框架代码（跨内核可移植） | 稳定（跨内核） | [osal 组](#osal-组-inner_apiosal) |
| A1 Inner API / utils | SBUF 序列化、HCS 配置树解析、错误码 `HDF_STATUS`、链表/Map/引用计数/日志 | 所有驱动、框架、HDI、IPC | 稳定（跨模块） | [utils 组](#utils-组-inner_apiutils) |
| A3 HDI | HDI 基类（`HdiBase`）、`DECLARE_HDI_DESCRIPTOR`、`LoadHdiImpl/UnloadHdiImpl`、`IDeviceManager`、`IServiceManager`、SMQ、buffer_handle | `drivers/interface/` IDL、`drivers/peripheral` HDI 实现、系统服务 | 稳定（跨仓契约） | [HDI 框架组](#hdi-框架组-a3) |
| A7 CLI/Tools | `hdf_dbg`、`hc-gen`、`hdi-gen`、`idl-gen`、`hcs-view`、`hdf_dev_eco_tool` | 驱动开发者、构建流水线、IDE | 工具契约（改 IDL/HCS 后须重跑） | [CLI/Tools 组](#clitools-组-a7) |
| A8 Config | `.hcs` 文本语法、`.hcb` 二进制格式、`bundle.json` 的 7 个 `header_base` | 驱动配置、构建系统、下游仓 include 解析 | 配置契约（HCS 语法变更需先扩 `hc-gen`） | [Config 组](#config-组-a8) |

---

## core 组 (inner_api/core/)

头文件目录：`interfaces/inner_api/core/`

| 接口集合 | 关键符号 | 接口定义 | 实现入口 |
|---|---|---|---|
| IO 服务绑定/分发 | `HdfIoServiceBind`、`HdfIoServiceRecycle`、`HdfIoServiceDispatch` | `interfaces/inner_api/core/hdf_io_service_if.h` | `framework/core/shared/src/hdf_io_service.c` |
| IO 服务组 | `HdfIoServiceGroupObtain`、`HdfIoServiceGroupRecycle`、`HdfIoServiceGroupAddService`、`HdfIoServiceGroupRemoveService`、`HdfIoServiceGroupRegisterListener` | `interfaces/inner_api/core/hdf_io_service_if.h` | `framework/core/shared/src/hdf_io_service.c` |
| 设备事件监听 | `HdfDeviceRegisterEventListener`、`HdfDeviceUnregisterEventListener` | `interfaces/inner_api/core/hdf_io_service_if.h` | `framework/core/shared/src/hdf_io_service.c` |
| 服务发布/移除（驱动侧） | `HdfIoServicePublish`、`HdfIoServiceRemove` | `interfaces/inner_api/core/hdf_io_service.h` | `framework/core/shared/src/hdf_io_service.c` |
| 适配器发布（弱符号） | `HdfIoServiceAdapterObtain`、`HdfIoServiceAdapterPublish`、`HdfIoServiceAdapterRemove` | `interfaces/inner_api/core/hdf_io_service.h` | `framework/core/adapter/vnode/src/hdf_vnode_adapter.c` |
| 服务状态监听（C++） | `SvcMgrIoserviceGet`、`SvcMgrIoserviceRelease`、`ISvcMgrIoservice` | `interfaces/inner_api/core/svcmgr_ioservice.h` | `framework/core/shared/src/svcmgr_ioservice.c` |
| 服务状态数据结构 | `ServiceStatus`、`ServiceStatusListener`、`ServiceStatusType` | `interfaces/inner_api/core/hdf_service_status.h` | `framework/core/shared/src/svcmgr_ioservice.c` |
| 设备类枚举 | `DeviceClass` | `interfaces/inner_api/core/hdf_device_class.h` | （仅枚举） |
| 对象基类 | `HdfObject` | `interfaces/inner_api/core/hdf_object.h` | （结构体定义） |

## hdi 组 (inner_api/hdi/)

头文件目录：`interfaces/inner_api/hdi/`（含子目录 `base/`）

| 接口集合 | 关键符号 | 接口定义 | 实现入口 |
|---|---|---|---|
| HDI 基类 | `HdiBase`、`DECLARE_HDI_DESCRIPTOR` | `interfaces/inner_api/hdi/hdi_base.h` | （基类，无独立实现） |
| HDI 按需加载 | `LoadHdiImpl`、`UnloadHdiImpl` | `interfaces/inner_api/hdi/hdi_support.h` | `adapter/uhdf2/hdi/src/hdi_support.cpp` |
| 设备管理（C++） | `IDeviceManager::Get/LoadDevice/UnloadDevice/ListAllDevice/ListAllHost`、`HdiDevHostInfo`、`DevInfo` | `interfaces/inner_api/hdi/idevmgr_hdi.h` | `adapter/uhdf2/hdi/src/idevmgr_client.cpp` |
| 服务管理（C++） | `IServiceManager::Get/GetService/ListAllService/RegisterServiceStatusListener/UnregisterServiceStatusListener/ListServiceByInterfaceDesc`、`HdiServiceInfo` | `interfaces/inner_api/hdi/iservmgr_hdi.h` | `adapter/uhdf2/hdi/src/iservmgr_client.cpp` |
| 服务状态监听（HDI） | `IServStatListener`、`ServStatListenerHolder` | `interfaces/inner_api/hdi/iservstat_listener_hdi.h` | `adapter/uhdf2/hdi/src/servstat_listener.c` |
| 设备/服务管理 C 入口 | `DevMgrHdiLoadDevice`、`ServMgrHdiGetService` 等 | `interfaces/inner_api/hdi/devmgr_hdi.h`、`interfaces/inner_api/hdi/servmgr_hdi.h` | `adapter/uhdf2/hdi/src/devmgr_client.cpp`、`adapter/uhdf2/hdi/src/servmgr_client.c` |
| 命令字 | `DeviceManagerInterfaceCode` | `interfaces/inner_api/hdi/hdf_device_manager_interface_code.h` | （枚举） |
| 对象收集器 | `HdfObjectCollector`、`HdfStubCollector` | `interfaces/inner_api/hdi/object_collector.h`、`interfaces/inner_api/hdi/stub_collector.h` | `adapter/uhdf2/hdi/src/object_collector.cpp`、`adapter/uhdf2/hdi/src/stub_collector.cpp` |
| SMQ（共享内存队列） | `HdiSmq`、`HdiSmqMeta`、`HdiSmqSyncer` | `interfaces/inner_api/hdi/base/hdi_smq.h` 等 | `adapter/uhdf2/hdi/src/hdi_smq_syncer.cpp` |
| Buffer 句柄 | `BufferHandle`、`NativeBuffer` | `interfaces/inner_api/hdi/base/buffer_handle.h`、`interfaces/inner_api/hdi/base/native_buffer.h` | `adapter/uhdf2/hdi/src/buffer_util.c`、`adapter/uhdf2/hdi/src/native_buffer.cpp` |

> 跨仓引用：业务 HDI 接口的 IDL 定义位于 `drivers/interface/`（本仓不含业务 IDL），由 `hdi-gen` 生成 proxy/stub/service/driver，生成物不可手改（见 [coding-standards.md](../knowledge/coding-standards.md)）。

## host 组 (inner_api/host/)

头文件目录：`interfaces/inner_api/host/shared/`、`interfaces/inner_api/host/uhdf/`

| 接口集合 | 关键符号 | 接口定义 | 实现入口 |
|---|---|---|---|
| 驱动入口 | `HdfDriverEntry`（`Bind/Init/Release`）、`HDF_INIT` 宏 | `interfaces/inner_api/host/shared/hdf_device_desc.h` | 由 `HDF_DRIVER_INIT` 段收集（`hdf_device_section.h`） |
| 设备对象 | `HdfDeviceObject`、`IDeviceIoService`、`HdfDeviceIoClient`、`SubscriberCallback` | `interfaces/inner_api/host/shared/hdf_device_desc.h` | `framework/core/host/src/hdf_device_object.c` |
| 服务订阅/事件 | `HdfDeviceSubscribeService`、`HdfDeviceSendEvent`、`HdfDeviceSendEventToClient`、`HdfDeviceGetServiceName`、`HdfDeviceSetClass`、`DevSvcManagerClntGetService` | `interfaces/inner_api/host/shared/hdf_device_desc.h` | `framework/core/host/src/hdf_device_object.c` |
| 设备节点 | `HdfDeviceNode` | `interfaces/inner_api/host/shared/hdf_device_node.h` | `framework/core/host/src/hdf_device_node.c` |
| 设备信息 | `HdfDeviceInfo`、`ServicePolicy`、`DevicePreload` | `interfaces/inner_api/host/shared/hdf_device_info.h` | `framework/core/host/src/hdf_device_node.c` |
| 电源管理 | `IPowerEventListener`、`PowerManagementMode`（`HDF_POWER_SYS_CTRL`/`HDF_POWER_DYNAMIC_CTRL`）、`HdfPmRegisterPowerListener`、`HdfPmUnregisterPowerListener`、`HdfPmAcquireDevice`、`HdfPmReleaseDevice`、`HdfPmAcquireDeviceAsync`、`HdfPmReleaseDeviceAsync`、`HdfPmSetMode` | `interfaces/inner_api/host/shared/hdf_pm.h` | `adapter/uhdf2/host/src/hdf_pm_reg.c` |
| VDI 动态加载 | `HdfLoadVdi` | `interfaces/inner_api/host/uhdf/hdf_load_vdi.h` | `adapter/uhdf2/host/src/`（驱动加载链） |
| 驱动段宏 | `HDF_DRIVER_INIT` | `interfaces/inner_api/host/uhdf/hdf_device_section.h` | （链接段宏，内核相关） |

## ipc 组 (inner_api/ipc/)

头文件目录：`interfaces/inner_api/ipc/`

| 接口集合 | 关键符号 | 接口定义 | 实现入口 |
|---|---|---|---|
| C 远程服务 | `HdfRemoteServiceObtain`、`HdfRemoteServiceRecycle`、`HdfRemoteDispatcher`（`Dispatch`/`DispatchAsync`） | `interfaces/inner_api/ipc/hdf_remote_service.h` | `adapter/uhdf2/ipc/src/hdf_remote_service.c` |
| 死亡通知 | `HdfDeathRecipient`、`HdfRemoteServiceAddDeathRecipient`、`HdfRemoteServiceRemoveDeathRecipient` | `interfaces/inner_api/ipc/hdf_remote_service.h` | `adapter/uhdf2/ipc/src/hdf_remote_service.c` |
| 接口令牌 | `HdfRemoteServiceSetInterfaceDesc`、`HdfRemoteServiceWriteInterfaceToken`、`HdfRemoteServiceCheckInterfaceToken` | `interfaces/inner_api/ipc/hdf_remote_service.h` | `adapter/uhdf2/ipc/src/hdf_remote_service.c` |
| 调用方身份 | `HdfRemoteGetCallingPid`、`HdfRemoteGetCallingUid`、`HdfRemoteGetCallingSid` | `interfaces/inner_api/ipc/hdf_remote_service.h` | `adapter/uhdf2/ipc/src/hdf_remote_service.c` |
| 服务注册/查询 | `HdfRemoteServiceRegister`、`HdfRemoteServiceGet`、`HdfRemoteServiceDefaultDispatch` | `interfaces/inner_api/ipc/hdf_remote_service.h` | `adapter/uhdf2/ipc/src/hdf_remote_service.c` |
| SBUF-IPC 适配 | `HdfSbufIpc` | `interfaces/inner_api/ipc/hdf_sbuf_ipc.h` | `adapter/uhdf2/ipc/src/`（IPC 适配） |
| C++ proxy 基类 | `IProxyBroker`、`hdi_facecast`、`hdi_objcast` | `interfaces/inner_api/ipc/iproxy_broker.h` | （模板，头文件内实现） |
| Dump 注册 | `HdfDumpReg` | `interfaces/inner_api/ipc/hdf_dump_reg.h` | `adapter/uhdf2/ipc/src/` |

## osal 组 (inner_api/osal/)

头文件目录：`interfaces/inner_api/osal/shared/`（+ `interfaces/inner_api/osal/uhdf/` 适配头）

实现按内核分散：Linux → `adapter/khdf/linux/osal/`，LiteOS-A → `adapter/khdf/liteos/osal/`，LiteOS-M → `adapter/khdf/liteos_m/osal/`，UniProton → `adapter/khdf/uniproton/osal/`，HongMeng → `adapter/khdf/hongmeng/osal/`；用户态 POSIX → `framework/support/posix/src/` 与 `adapter/uhdf/posix/`。

| 接口集合 | 关键符号 | 接口定义 | POSIX 实现（用户态） |
|---|---|---|---|
| 互斥锁 | `OsalMutexInit/Destroy/Lock/TimedLock/Unlock` | `interfaces/inner_api/osal/shared/osal_mutex.h` | `framework/support/posix/src/osal_mutex.c` |
| 自旋锁 | `OsalSpinInit/Destroy/Lock/Unlock/LockIrq/UnlockIrq/LockIrqSave/UnlockIrqRestore` | `interfaces/inner_api/osal/shared/osal_spinlock.h` | `framework/support/posix/src/osal_spinlock.c` |
| 信号量 | `OsalSemInit/Wait/WaitTimeout/Post/Destroy` | `interfaces/inner_api/osal/shared/osal_sem.h` | `framework/support/posix/src/osal_sem.c` |
| 线程 | `OsalThreadCreate/Bind/Start/Destroy/Suspend/Resume`、`OsalThreadParam`、`OSAL_THREAD_PRIORITY` | `interfaces/inner_api/osal/shared/osal_thread.h` | `framework/support/posix/src/osal_thread.c` |
| 定时器 | `OsalTimerCreate/Delete/Start/Stop/SetTimeout` | `interfaces/inner_api/osal/shared/osal_timer.h` | `framework/support/posix/src/` |
| 原子量 | `OsalAtomicSet/Read/Inc/Dec/Add/Sub` | `interfaces/inner_api/osal/shared/osal_atomic.h` | `framework/support/posix/src/` |
| 内存 | `OsalMemAlloc/Calloc/AllocAlign/Free` | `interfaces/inner_api/osal/shared/osal_mem.h` | `framework/support/posix/src/osal_mem.c` |
| 文件 | `OsalFileOpen/Close/Read/Write/Lseek/Tell` | `interfaces/inner_api/osal/shared/osal_file.h` | `framework/support/posix/src/` |
| 时间 | `OsalGetSysTimeMs`、`OsalSleep`、`OsalMSleep` | `interfaces/inner_api/osal/shared/osal_time.h` | `framework/support/posix/src/osal_time.c` |
| 系统事件 | `OsalSystemEvent` | `interfaces/inner_api/utils/osal_sysevent.h` | `adapter/uhdf2/osal/src/osal_sysevent.c` |

## utils 组 (inner_api/utils/)

头文件目录：`interfaces/inner_api/utils/`

| 接口集合 | 关键符号 | 接口定义 | 实现入口 |
|---|---|---|---|
| 错误码 | `HDF_STATUS`（`HDF_SUCCESS=0`、`HDF_FAILURE=-1`、`HDF_ERR_NOT_SUPPORT=-2`、`HDF_ERR_INVALID_PARAM=-3`、`HDF_ERR_INVALID_OBJECT=-4`、`HDF_ERR_MALLOC_FAIL=-6`、`HDF_ERR_TIMEOUT=-7` 等；BSP 段 `-100`、Device 段 `-200`） | `interfaces/inner_api/utils/hdf_base.h` | （枚举，无实现） |
| SBUF | `HdfSbufObtain`、`HdfSbufTypedObtain`、`HdfSbufBind`、`HdfSbufRecycle`、`HdfSbufFlush`、`HdfSbufMove`、`HdfSbufCopy`、`HdfSbufWrite*/Read*`、`enum HdfSbufType`（`SBUF_RAW`/`SBUF_IPC`/`SBUF_IPC_HW`/`SBUF_TYPE_MAX`） | `interfaces/inner_api/utils/hdf_sbuf.h` | `framework/utils/src/hdf_sbuf.c` |
| HCS 配置解析 | `DeviceResourceIface`（`GetRootNode`、`GetBool/Uint8/Uint16/Uint32/Uint64/String` + 数组变体、`GetChildNode`、`GetNodeByMatchAttr`） | `interfaces/inner_api/utils/device_resource_if.h` | `framework/utils/src/hcs_parser/device_resource_if.c` |
| HCS 树接口 | `HcsTreeIf` | `interfaces/inner_api/utils/hcs_tree_if.h` | `framework/utils/src/hcs_parser/hcs_tree_if.c` |
| HCS DM 解析 | `HcsDmParser` | `interfaces/inner_api/utils/hcs_dm_parser.h` | `framework/utils/src/hcs_parser/` |
| 双向链表 | `DListHead`、`HdfDListInsert/Remove` | `interfaces/inner_api/utils/hdf_dlist.h` | （头文件内联） |
| 单向链表 | `HdfSList` | `interfaces/inner_api/utils/hdf_slist.h` | `framework/utils/src/` |
| 引用计数 | `HdfSRef`、`HdfRefCnt` | `interfaces/inner_api/utils/hdf_sref.h` | `framework/utils/src/` |
| Map | `HdfMap` | `interfaces/inner_api/utils/hdf_map.h` | `framework/utils/src/` |
| CString | `HdfCString` | `interfaces/inner_api/utils/hdf_cstring.h` | `framework/utils/src/` |
| 日志 | `HDF_LOG*` | `interfaces/inner_api/utils/hdf_log.h`、`interfaces/inner_api/utils/hdf_core_log.h` | （宏） |
| Trace | `HdfTrace` | `interfaces/inner_api/utils/hdf_trace.h` | （宏） |
| 共享内存 | `SharedMem` | `interfaces/inner_api/utils/shared_mem.h` | `framework/utils/src/` |

---

## HDI 框架组 (A3)

HDI 框架基础类与按需加载入口见 [hdi 组](#hdi-组-inner_apihdi)。跨仓 IDL 接口定义：

- 业务 IDL 位置：`drivers/interface/`（不在本仓），由 `hdi-gen`（`framework/tools/hdi-gen/`）生成 proxy/stub/service/driver 代码。
- 生成的 `IRemoteBroker` 子类通过 `IProxyBroker`（`interfaces/inner_api/ipc/iproxy_broker.h`）桥接。
- `DECLARE_HDI_DESCRIPTOR` 宏（`interfaces/inner_api/hdi/hdi_base.h`）定义接口描述符，用于权限校验与 `ListServiceByInterfaceDesc` 查询。
- SMQ（`interfaces/inner_api/hdi/base/hdi_smq.h`）提供 HDI 高吞吐共享内存队列。

## CLI/Tools 组 (A7)

工具目录：`framework/tools/`

| 工具 | 用途 | 入口 | 接口/契约 |
|---|---|---|---|
| `hdf_dbg` | C++ 命令行 HDF 服务调试工具 | `framework/tools/hdf_dbg/` | 消费 core 组 IO 服务 API |
| `hc-gen` | HCS 配置编译器（`.hcs` → `.hcb`） | `framework/tools/hc-gen/` | 定义 HCS 语法契约；新增语法必须先扩 hc-gen |
| `hdi-gen` | HDI 代码生成器（IDL → proxy/stub/service/driver） | `framework/tools/hdi-gen/` | 消费 IDL；生成物不可手改 |
| `idl-gen` | IDL 生成器 | `framework/tools/idl-gen/` | 辅助 IDL 维护 |
| `hcs-view` | HCS 可视化工具（VSCode 插件 + WebView） | `framework/tools/hcs-view/` | 独立子工程，不影响 hc-gen |
| `hdf_dev_eco_tool` | 驱动生态工具 | `framework/tools/hdf_dev_eco_tool/` | 驱动模板/脚手架 |

## Config 组 (A8)

| 配置面 | 形式 | 编译/解析 | 契约约束 |
|---|---|---|---|
| HCS 文本 | `.hcs`（`framework/sample/config/`、vendor `hcs`） | `hc-gen` 编译为 `.hcb` 二进制 | 语法变更需先扩 `framework/tools/hc-gen/` 并回归历史 `.hcs` |
| HCB 二进制 | `.hcb`（运行时加载） | `DeviceResourceIface`（`interfaces/inner_api/utils/device_resource_if.h`）解析为配置树 | 二进制格式变更需跨版本兼容 |
| header_base 声明 | `bundle.json` 中 7 个 `inner_kits` 条目，`header_base` 均为 `//drivers/hdf_core/interfaces/inner_api` | 构建系统据此解析下游 include 路径 | 下游仓 `drivers/interface`、`drivers/peripheral`、`vendor/**` 依赖该路径，改动需联动 PR |

`bundle.json` 中 7 个 `header_base` 声明对应组件产物：

1. `adapter/uhdf2/host:libhdf_host` → host/shared + host/uhdf 头
2. `adapter/uhdf2/ipc:libhdf_ipc_adapter` → ipc/ + core/hdf_object.h
3. `adapter/uhdf2/hdi:libhdi` → hdi/ + hdi/base/ + 部分 core/ 头
4. `adapter/uhdf2/pub_utils:libpub_utils` → osal/shared + utils/ + 部分 core/ 头
5. `adapter/uhdf2/utils:libhdf_utils` → osal/shared + utils/ + 部分 core/ 头
6. `adapter/uhdf/posix:hdf_posix_osal` → osal/shared/osal_mem.h、osal_time.h
7. `adapter/uhdf2/hdi:libhdi_base` → hdi/hdi_support.h
