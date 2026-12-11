# hdf_core API 设计与变更约束

- 模块：hdf_core
- 基线提交：`876a1818a2aff227beca78af77318f102db110f5`
- 生成日期：2026-11-20
- 路径约定：代码路径相对模块根 `drivers/hdf_core/`
- 约束来源：本仓 `AGENTS.md`《核心规则》《Do not》《Ask before》《风险等级与审批链》、`docs/knowledge/coding-standards.md`
- 交叉引用：术语见 [../knowledge/glossary.md](../knowledge/glossary.md)，架构约束见 [../knowledge/architecture.md](../knowledge/architecture.md)

本文规定 hdf_core 对外 API（`interfaces/inner_api/**`、`framework/include/**`、HDI IDL 契约、HCS 配置、CLI 工具）的设计与变更铁律。任何不满足以下约束的改动须按《风险等级与审批链》走评审。

---

## 1. 命名约定

| 类别 | 约定 | 示例 |
|---|---|---|
| C 函数（对外） | `Hdf` 大驼峰前缀 + 动词；`HdfIoServiceBind`、`HdfDeviceSendEvent`、`HdfPmRegisterPowerListener` | `interfaces/inner_api/core/hdf_io_service_if.h` |
| C 函数（OSAL） | `Osal` 前缀 + 类型 + 动词：`OsalMutexLock`、`OsalSpinLockIrqSave`、`OsalThreadCreate` | `interfaces/inner_api/osal/shared/osal_mutex.h` |
| C 函数（utils） | `HdfSbuf` 前缀 + 动词/类型：`HdfSbufWriteUint32`、`HdfSbufReadBuffer`、`HdfSbufTypedObtain` | `interfaces/inner_api/utils/hdf_sbuf.h` |
| C 结构体 | `Hdf`/`Osal`/`IDevice` 前缀大驼峰：`HdfDriverEntry`、`HdfDeviceObject`、`OsalMutex`、`IDeviceIoService` | `interfaces/inner_api/host/shared/hdf_device_desc.h` |
| C 枚举 | 全大写下划线；通用段无前缀，分域段带 `HDF_BSP_`/`HDF_DEV_`/`HDF_PAL_` 前缀 | `HDF_SUCCESS`、`HDF_ERR_INVALID_PARAM`、`HDF_DEV_ERR_NO_DEVICE` |
| C++ HDI 接口类 | `IDeviceManager`/`IServiceManager`/`IServStatListener`，`OHOS::HDI::<Domain>::V<N>_<M>` 命名空间 | `interfaces/inner_api/hdi/idevmgr_hdi.h` |
| HDI 描述符 | `DECLARE_HDI_DESCRIPTOR(u"HDI.<Interface>.V<N>_<M>")`，全限定 | `interfaces/inner_api/hdi/hdi_base.h` |
| 宏 | 全大写下划线：`HDF_INIT`、`HDF_WAIT_FOREVER`、`OSAL_DECLARE_MUTEX`、`HDF_BSP_ERR_NUM(v)` | `interfaces/inner_api/utils/hdf_base.h` |
| 头文件守卫 | `<MODULE>_<FILE>_H` 全大写：`HDF_IO_SERVICE_IF_H`、`OSAL_MUTEX_H` | 全部头文件 |
| extern "C" | 所有 C 头文件必须包 `extern "C"` 块，保证 C++ 可包含 | `interfaces/inner_api/utils/hdf_base.h` |

**变更约束**：已发布函数/结构体/枚举的名称不得改名（破坏 `dlsym`/ABI/调用方 `switch`）；新增符号须不与同作用域已有符号冲突。

## 2. 错误码约定

源定义：`interfaces/inner_api/utils/hdf_base.h:42-77`（`typedef enum {...} HDF_STATUS`）。

**段划分**：

| 段 | 起点 | 宏 | 用途 |
|---|---|---|---|
| 通用段 | `0`（成功）/ `-1`~-`20` | 无 | 跨域通用错误（参数/对象/内存/超时/权限/IO） |
| BSP 段 | `HDF_BSP_ERR_START = -100` | `HDF_BSP_ERR_NUM(v)` | 板级支持包：`-101`~-`104` |
| Device 段 | `HDF_DEV_ERR_START = -200` | `HDF_DEV_ERR_NUM(v)` | 设备/驱动：`-201`~-`211` |

**变更约束（Do not）**：
- 错误码**只能新增，不得复用、不得改值、不得删除**（见 `AGENTS.md` Do not 第 6 条；[coding-standards.md](../knowledge/coding-standards.md)）。
- 新增必须落在已划定段内，不得越段；BSP 段新增用 `HDF_BSP_ERR_NUM(v)`、Device 段用 `HDF_DEV_ERR_NUM(v)`。
- `HDF_FAILURE=-1` 是 OS 底层调用失败兜底，业务场景应返回更具体码值（如 `HDF_ERR_IO`/`HDF_ERR_TIMEOUT`）。
- 调用方判错应优先判 `== HDF_SUCCESS` 或 `< 0`，避免硬依赖具体负值（便于后续新增码值）。
- 改错误码定义需 **SIG-Driver Maintainer + 兼容性评审**（高风险，见 `AGENTS.md`《风险等级与审批链》）。

**配套常量**：`HDF_WAIT_FOREVER=0xFFFFFFFF`（`OsalMutexTimedLock`/`OsalSemWait` 永久等待）、`HDF_ARRAY_SIZE(a)`、`HDF_KILO_UNIT=1000`。

## 3. 权限与安全约定

| 面 | 约束 |
|---|---|
| IPC 调用方身份 | `HdfRemoteGetCallingPid/Uid/Sid`（`interfaces/inner_api/ipc/hdf_remote_service.h`）仅在 `Dispatch` 上下文有效，用于权限校验；非该上下文返回值未定义 |
| 接口令牌 | `HdfRemoteServiceWriteInterfaceToken/CheckInterfaceToken` 校验调用方持有预期 `DECLARE_HDI_DESCRIPTOR`，防越权调用 |
| SELinux | HDF IPC 受 `.te` 约束（由 `security_selinux_adapter` 仓维护）；新增 IPC 接口/服务注册须同步 `.te` 变更清单（见 `AGENTS.md` Ask before 第 2 条） |
| 服务可见性 | `ServicePolicy`（`interfaces/inner_api/host/shared/hdf_device_desc.h:56`）决定服务对外可见性：`SERVICE_POLICY_NONE`(0 不发布)/`PUBLIC`(1 内核态)/`CAPACITY`(2 内核+用户态)/`FRIENDLY`(3 可订阅)/`PRIVATE`(4 仅内部)；用户态访问需 `PUBLIC`/`CAPACITY` |
| 设备节点权限 | `/dev/hdf/<serviceName>` 节点权限 `DEV_NODE_PATH_MODE=0750`（`interfaces/inner_api/core/hdf_io_service.h:22`），由 init/SELinux 控制访问 |
| 敏感信息 | 日志/DFX 禁止打印 token、key、用户数据、IPC payload 原文（见 `AGENTS.md` Do not 第 9 条） |
| 第三方依赖 | 新增第三方库需架构+法务评审，按 OpenHarmony 规范新增/更新 `README.OpenSource`，同步 `bundle.json` 的 `deps.components`/`deps.third_party`（见 `AGENTS.md` Ask before 第 3 条） |

**变更约束**：新增 IPC 接口须给出权限校验点、调用方 UID/PID 白名单、SELinux `.te` 变更清单；改服务可见性须评估下游仓依赖。

## 4. 兼容性约定

`interfaces/inner_api/**` 与 `framework/include/**` 是跨模块稳定 API，**最高兼容性等级**（见 `AGENTS.md` 核心规则、[coding-standards.md](../knowledge/coding-standards.md)）。

**禁止（Do not）**：
- 不得删除或修改已发布函数的签名（返回类型/参数类型/参数个数/参数顺序/const 修饰）。
- 不得修改已发布结构体/枚举的字段名、字段类型、字段顺序（ABI 依赖）；新增字段须放尾部且不破坏旧调用方。
- 不得修改错误码语义（见第 2 节）。
- 不得修改函数的生命周期契约（如 `Obtain`/`Recycle` 配对、`Init`/`Release` 调用时机）。
- 不得修改 `bundle.json` 的 7 个 `header_base`（`//drivers/hdf_core/interfaces/inner_api`）指向（下游仓 `drivers/interface`、`drivers/peripheral`、`vendor/**` 依赖该路径）。

**允许（仅新增）**：
- 新增函数（不得与同作用域符号冲突）。
- 结构体尾部新增字段（需保证旧调用方零初始化兼容）。
- 枚举尾部新增值（不得改已有值或插值）。
- 新增 cmdId（不得复用已占用值，须在对应 `*Cmd`/`*InterfaceCode` 枚举尾部追加）。

**变更流程（Ask before）**：
- 修改已有 API 签名/错误码/生命周期：**SIG-Driver Maintainer + 兼容性评审**（高风险）。
- 改动前用 `grep -rln '<header名>' drivers/interface drivers/peripheral vendor 2>/dev/null` 列出下游依赖并给出联动 PR 清单或兼容性方案。
- 验证：`git diff -- ':(glob)framework/include/**/*.h' ':(glob)interfaces/inner_api/**/*.h'` 确认无破坏性改动。

**SBUF wire-format**：`HdfSbufType`（`SBUF_RAW`/`SBUF_IPC`/`SBUF_IPC_HW`/`SBUF_TYPE_MAX`，见 `interfaces/inner_api/utils/hdf_sbuf.h:50-55`）的序列化格式跨版本兼容；改格式需给迁移方案，`SBUF_IPC_HW` 为保留位，启用前须架构评审（见 `AGENTS.md` Ask before 第 4 条）。

## 5. HDI 版本约定

| 面 | 约束 |
|---|---|
| 命名空间 | `OHOS::HDI::<Domain>::V<N>_<M>`（如 `V1_0`），版本号嵌入命名空间 |
| 描述符 | `DECLARE_HDI_DESCRIPTOR(u"HDI.<Interface>.V<N>_<M>")`（`interfaces/inner_api/hdi/hdi_base.h`），用于权限校验与 `ListServiceByInterfaceDesc` 发现 |
| 基类 | HDI 接口类继承 `HdiBase`（`hdi_base.h`）；LiteOS 下基于 `std::enable_shared_from_this`，其余基于 `OHOS::RefBase` |
| Proxy 基类 | C++ proxy 继承 `IProxyBroker<INTERFACE>`（`interfaces/inner_api/ipc/iproxy_broker.h`），`hdi_facecast`/`hdi_objcast` 转换 |
| IDL 位置 | 业务 IDL 在 `drivers/interface/`（不在本仓）；`hdi-gen`（`framework/tools/hdi-gen/`）从 IDL 生成 proxy/stub/service/driver |
| 生成物 | proxy/stub/service/driver 生成物**不可手改**（`AGENTS.md` Do not 第 1 条）；改 IDL 后重跑 `hdi-gen` 再提交 |
| 版本演进 | 接口演进须升版本号（`V1_0`→`V2_0`）；同版本内仅可加方法，不可改已有方法签名/语义 |
| 按需加载 | `LoadHdiImpl/UnloadHdiImpl`（`interfaces/inner_api/hdi/hdi_support.h`）为进程内实现库动态加载；`IDeviceManager::LoadDevice` 为跨进程拉起 devhost，两者不可混用 |
| SMQ | HDI 高吞吐场景用 SMQ（`interfaces/inner_api/hdi/base/hdi_smq.h`），其共享内存布局与同步器属跨进程契约 |

**变更流程**：改 HDI IDL 须升版本号或新增方法，联动 `drivers/interface`、`drivers/peripheral`、`vendor/**` 下游仓 PR；改 `hdi-gen` 工具须用 `framework/tools/hdi-gen/test/**/*.idl`（51 个）回归生成物。

## 6. SysCap 约定

| 面 | 约束 |
|---|---|
| 组件声明 | `bundle.json:13` 声明组件 `name: hdf_core`、`subsystem: hdf`、`adapted_system_type: ["standard","small","mini"]` |
| 系统形态 | 三类形态（standard/small/mini）均须兼容；核心变更（`framework/core/**`、`interfaces/inner_api/**`、`framework/tools/hdi-gen/**`）须在三类各选一款参考产品编译通过（`AGENTS.md`《多产品验证》） |
| inner_kits | `bundle.json` 的 7 个 `inner_kits` 条目对外暴露头文件集合，`header_base` 均为 `//drivers/hdf_core/interfaces/inner_api`；新增公开头文件须同步对应 `inner_kits.header_files` |
| feature 开关 | 仓内 gn feature 仅限 `bundle.json:15-21` 声明的 6 个：`hdf_core_khdf_test_support`、`hdf_core_platform_test_support`、`hdf_core_platform_rtc_test_support`、`hdf_core_default_peripheral_config`、`hdf_core_default_hicollie_config`、`hdf_core_lite_utils_config`；不得臆造未声明开关 |
| 资源声明 | `rom: 735KB`、`ram: 1350KB`（`bundle.json:24-25`），核心变更须评估对资源预算影响 |

**变更约束**：改 `adapted_system_type` 须架构评审；新增 feature 开关须同步 `bundle.json` 与 `declare_args()`；新增 `inner_kits` 须评估下游可见性。

## 7. DFX 约定

| 面 | 约束 |
|---|---|
| 日志 | 使用 `HDF_LOG*` 宏（`interfaces/inner_api/utils/hdf_log.h`、`hdf_core_log.h`）；禁止打印 token/key/用户数据/IPC payload 原文；日志级别变更不得引入敏感信息泄露 |
| Trace | `HdfTrace`（`interfaces/inner_api/utils/hdf_trace.h`）用于关键路径耗时追踪；改 trace 点须与现有 HDF 事件机制兼容 |
| 故障归属 | `HDF_STATUS` 返回值是故障诊断主要依据；错误码变更须评估对诊断逻辑影响（见第 2 节） |
| Dump | `hdf_dbg`（`framework/tools/hdf_dbg/`）与 `devhost_dump_reg.h`（`interfaces/inner_api/host/uhdf/`）、`hdf_dump_reg.h`（`interfaces/inner_api/ipc/`）提供运行时 dump；dump 注册逻辑变更须与现有机制兼容 |
| OS 系统事件 | `OsalSystemEvent`（`interfaces/inner_api/utils/osal_sysevent.h`）与电源管理联动；电源事件变更须与 `IPowerEventListener` 回调一致 |
| Hiview/HiCollie | `bundle.json` 依赖 `hicollie` 组件；`hdf_core_default_hicollie_config` feature 控制默认看门狗配置 |
| Fuzz | 新增/修改公开接口后建议补 fuzz 用例（`framework/test/fuzztest/`、`framework/support/platform/test/fuzztest/`）；公开接口与反序列化路径须跑 `hdf_framework_fuzztest`/`hdf_platform_fuzztest` |

**变更约束**：改日志级别/DFX 输出不得引入敏感信息；故障归属/诊断逻辑变更须与现有 HDF 事件机制兼容；新增公开接口建议补 fuzz 用例。

---

## 审批链速查

| 变更类别 | 风险 | 审批 |
|---|---|---|
| `interfaces/inner_api/**`/`framework/include/**` 已有 API 签名/错误码 | 高 | SIG-Driver Maintainer + 兼容性评审 |
| HDI IDL 契约/SBUF wire-format/`framework/core/shared/` | 高 | SIG-Driver Maintainer + 架构评审 |
| SELinux/权限/第三方依赖/新内核适配 | 高 | 架构评审 + 安全/合规评审 |
| Manager/Host 内部实现、`adapter/uhdf2/**` 适配层 | 中 | 模块 Owner Review |
| `framework/model/**`/`framework/support/platform/**` 新增外设 | 中 | 模块 Owner Review |
| 文档/注释/`framework/sample/`/日志字面量微调 | 低 | 单 Reviewer |

（依据 `AGENTS.md`《风险等级与审批链》）
