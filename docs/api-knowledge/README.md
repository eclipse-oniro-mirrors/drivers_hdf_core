# hdf_core API 知识导航

- 模块：hdf_core
- 基线提交：`876a1818a2aff227beca78af77318f102db110f5`
- 生成日期：2026-11-20
- 路径约定：代码路径相对模块根 `drivers/hdf_core/`

本目录（`docs/api-knowledge/`）提供 hdf_core 对外 API 的清单、实体知识、使用场景与变更约束。背景机制与术语见上级 [../knowledge/](../knowledge/) 目录。

## 文档索引

| 文档 | 内容 | 适用场景 |
|---|---|---|
| [api-inventory.md](api-inventory.md) | API 全量清单：4 类 API 面、14 组，含接口定义/实现入口/消费者/稳定性 | 查找某 API 属于哪个组、头文件与实现位置、下游依赖 |
| [hdf_core-Api.md](hdf_core-Api.md) | 12 个 API 组的五维实体表（接口定义/实现入口/调用者/约束/错误码与兼容性） | 理解某 API 的设计契约、调用约束、兼容性影响 |
| [hdf_core-Api-Usage.md](hdf_core-Api-Usage.md) | 5 个端到端使用场景（含代码骨架）：用户态绑定服务/驱动注册发布/电源管理/HCS 读取/HDI 按需加载 | 编写调用方或驱动实现时的参考范式 |
| [api-conventions.md](api-conventions.md) | API 设计与变更铁律：命名/错误码/权限/兼容性/HDI 版本/SysCap/DFX/审批链 | 改 API 前对照约束、判断风险等级与审批要求 |

## API 面总览

| 面 | 组数 | 位置 | 稳定性 |
|---|---|---|---|
| A1 Inner API | 6（core/hdi/host/ipc/osal/utils） | `interfaces/inner_api/` | 跨模块稳定，最高兼容性 |
| A3 HDI | HDI 框架基类 + 跨仓 IDL（`drivers/interface/`） | `interfaces/inner_api/hdi/` + 跨仓 | 跨仓契约 |
| A7 CLI/Tools | 6（hdf_dbg/hc-gen/hdi-gen/idl-gen/hcs-view/hdf_dev_eco_tool） | `framework/tools/` | 开发态契约 |
| A8 Config | HCS 文本 + HCB 二进制 + 7 个 header_base | `framework/tools/hc-gen/` + `bundle.json` | 配置契约 |

## 何时读哪篇

| 问题 | 读哪篇 |
|---|---|
| 这个 API 在哪个头文件？实现代码在哪？谁在用？ | [api-inventory.md](api-inventory.md) |
| 这个 API 的调用约束、返回值、兼容性影响？ | [hdf_core-Api.md](hdf_core-Api.md) |
| 怎么调用/实现这个 API？有示例吗？ | [hdf_core-Api-Usage.md](hdf_core-Api-Usage.md) |
| 改这个 API 合规吗？需要谁的审批？错误码能改吗？ | [api-conventions.md](api-conventions.md) |

## 关联背景知识

机制原理、业务实体、术语与编码铁律见上级 `docs/knowledge/`：

| 主题 | 文档 |
|---|---|
| 架构分层、设计原则、非功能约束 | [../knowledge/architecture.md](../knowledge/architecture.md) |
| 业务定位、核心职责、系统上下文 | [../knowledge/business-context.md](../knowledge/business-context.md) |
| 改代码前的领域约束（API/错误码/并发/电源/安全/许可） | [../knowledge/coding-standards.md](../knowledge/coding-standards.md) |
| 术语与易混概念（SBUF/HCS/hdf_devmgr/devhost/ServicePolicy 等） | [../knowledge/glossary.md](../knowledge/glossary.md) |
| 实体、状态、关系与生命周期（HdfDriverEntry/HdfDeviceNode 等） | [../knowledge/hdf-Entity.md](../knowledge/hdf-Entity.md) |
| 技术原理（驱动加载/SBUF/HCS/对象工厂/电源/平台 IO/异步消息） | [../knowledge/hdf-Technology.md](../knowledge/hdf-Technology.md) |
| 模块路由、目录职责、易放错位置 | [../knowledge/module-map.md](../knowledge/module-map.md) |
| hdf_devmgr 进程架构、生命周期、IPC | [../knowledge/hdf_devmgr.md](../knowledge/hdf_devmgr.md) |
| hdf_devhost 进程架构、驱动加载、服务发布、电源 | [../knowledge/hdf_devhost.md](../knowledge/hdf_devhost.md) |

## 维护说明

- 本目录文档基于基线提交 `876a1818a2aff227beca78af77318f102db110f5` 生成，随 `interfaces/inner_api/**`、`framework/include/**`、`framework/tools/`、`bundle.json` 的变更同步更新。
- 更新本目录前，先用 `git diff -- ':(glob)interfaces/inner_api/**/*.h' ':(glob)framework/include/**/*.h'` 确认 API 变更范围，再按 [api-conventions.md](api-conventions.md) 判断是否需要兼容性评审。
- 代码路径均相对模块根 `drivers/hdf_core/`；跨仓引用（如 `drivers/interface/`）会显式标注。
