# HDF 电池框架职责与迁移路线

日期：2026-11-21。依据用户的 HDF 电池框架设计图与当日工作区源码制定。本文是设计建议和实施顺序，不表示列出的新接口、策略及验收场景已经实现或测试通过。

进度更新：已完成阶段 A 中的 SC8960x charger 注册与只读周期采样接入，见 [接入说明](driver/charger/sc8960x-charger/SC8960X_FRAMEWORK_SAMPLING.md)。随后实现了独立档案/OCV、SOC 估算、HDF 状态机、可撤销限值请求及模拟执行闭环，见 [首版实现说明](BATTERY_HDF_MINIMAL_IMPLEMENTATION.md)。SC8960x 完整执行后端和实板控制权交接尚未完成，CM vote 桥接未实施。下文当前进度表保留路线制定时的基线。

目标调整：用户已明确以基础监测、常规充电、预充、临近满充规则及曲线计算为目标，后续优先采用 [小型 HDF 电池管理设计](BATTERY_HDF_MINIMAL_DESIGN.md)。下文的 CM vote 共享桥接改为可选过渡，不是必须实施的前置步骤。

最新接入：Wukong100 产品开关和 HCS 已启用观察模式，采用实装铭牌容量和旧 DTS 曲线，提供十秒周期诊断。完整编译烧录后的步骤见 [观察版测试说明](BATTERY_HDF_OBSERVE_TEST.md)；真实执行后端和控制权交接仍未完成。

## 1. 下一阶段目标

先完成一个由 HDF 决策、仲裁并执行的单电池、单充电器 5 V 充电闭环，再扩展快充、多充电器和其他板卡。现有应用到 HDI 的数据读取链路继续复用。

这里的“由 HDF 管理”应当可以验证：HDF 收集温度、电池、输入电源信息，接受限流请求，计算最终目标，调用充电器操作接口，并将实际执行结果和电池状态上报。该模式下 Linux charger-manager 不再产生该充电器的控制命令。

仍可通过 Linux 平台适配复用 PMIC regmap、USB/Type-C/PD、regulator、FGU 算法和电池档案解析。复用这些平台能力与由 HDF 决定充电行为并不冲突。芯片具体操作接口和厂商数据结构应限制在适配边界内。

## 2. 当前进度与问题根源

| 层次 | 当前情况 | 距离下一阶段的差距 |
| --- | --- | --- |
| SC8960x 硬件执行 | 已有 HDF I2C、PMIC 使能、限流限压、HIZ、OVP 和周期喂狗 | 统一限值、错误恢复与 PM 行为；接受框架统一控制 |
| Linux 兼容 | sc8960x_psy 将 charger-manager 请求转换成 core 操作 | 明确兼容模式与 HDF 控制模式的写入边界 |
| 电池采样 | 已有 gauge/charger slot、周期采样、快照和服务 | SC8960x 尚未注册 charger slot，控制接口尚未进入框架 |
| UMP9620 | 新增适配复用 sprd_fgu_probe、算法和 PM，并提供 HDF gauge 样本 | 保留 SOC 算法；核对温度、存在状态、有效性和故障事件 |
| 充电策略 | Linux charger-manager 负责温控、输入限制、满充、重充、快充等 | HDF 尚未实现对应的控制闭环 |
| 限值仲裁 | sprd_vote 汇总 charger-manager 的不同约束 | 直接 HDF 写入没有参与这套仲裁，会被随后重新下发的结果覆盖 |

当前数据流并非 HDF 不会操作芯片，而是决策仍来自 Linux：

```text
HDF 独立命令 ─────────────────────────────┐
                                        ├─ SC8960x core → 寄存器
charger-manager → sprd_vote → psy adapter ─┘
```

芯片互斥锁只保证两次寄存器操作不会同时执行，不决定哪一方设置应当长期有效。增加重写频率、在 psy setter 里无条件拒绝新值或简单关闭 vote，均不能补齐完整的控制权交接。

封装 sprd_battery_info 或 sprd_vote 可以隔离 Linux 依赖，但封装本身不会迁移 charger-manager 的状态机和控制权。

代码依据：

- [BatteryOps 当前只有 read](include/hdf_battery_device.h)。
- [框架当前负责采样、合并和快照](src/hdf_battery_manager.c)。
- [SC8960x 的独立服务及命令](driver/charger/sc8960x-charger/sc8960x_hdf.c)。
- [Linux 属性到芯片操作的映射](adapter/linux/sc8960x_psy.c)。
- [UMP9620 的现有适配](driver/fuelgauge/ump9620_fgu_hdf.c)。
- 原厂参考：`patchfile/drivers/power/supply/charger-manager.c` 中的 `cm_sprd_vote_callback()`、`try_charger_enable()`，以及 `sprd_vote.c` 的回调分派。

## 3. 对用户设计图的具体调整

### 3.1 保留设备管理、快照和 HDI 链路

DeviceManager 负责注册、能力查询、设备查找和生命周期；BatteryDriverService 负责 HDF 服务、快照与事件传递。可以基于现有实现扩展，无需为了增加控制功能先重写整个框架。

同一电池数据源在一个部署模式下只注册一次。已有原厂 FGU 算法应继续产生 SOC，不能用 SC8960x 的电压或充电使能位替代电量估算。

### 3.2 在 BatteryExpansion 内明确三种职责

- **关系管理**：确定哪个 gauge、输入电源和 charger 对应同一块电池。第一阶段一个实例关系即可；需要第二个实例时再扩展设备列表和绑定。
- **充电策略和状态机**：根据输入、电池和故障状态，决定是否允许充电、当前阶段和充电目标。
- **约束仲裁与执行协调**：汇总策略、输入能力、温控、用户请求和产品上限，生成唯一的目标并调用 charger。

可以放在一个 BatteryExpansion 模块内，不要求立即拆成三个独立服务或线程。

### 3.3 事件处理提交状态或约束

图中的 TempControlEvent、FullPowerEvent、ChangeCurrent 不应各自最终写入同一组芯片限值。它们分别更新温控约束、满充状态和用户约束，再由统一协调器计算执行目标。

例如温控将电流限制到 300 mA，而用户请求上限 500 mA，正确结果仍应是 300 mA。不能因 ChangeCurrent 的回调执行得更晚就将它改回 500 mA。

IRQ/notifier 回调排队，策略计算与执行在可睡眠的工作上下文中串行完成。对外事件用执行后的状态，避免“事件 → setter → 再发同一事件”的反馈循环。驱动本地故障保护可以立即停止充电，并将故障上报协调器；此类保护也必须进入可观测的实际状态。

### 3.4 区分逻辑电池、gauge 和 charger

Battery 是由配置、gauge 样本和充电状态组成的逻辑对象。若硬件没有额外的电池控制芯片，不必为了图中的 Battery Driver 方框再创建一个空驱动。Gauge 和 charger 的能力仍分别来自实际设备。

### 3.5 Linux 适配按能力划分

BatteryPsyAdapter 继续处理 Linux power_supply 的导入/导出。电池档案、USB/PD 输入能力、regulator 和 PM 也可位于同一个 Linux 适配目录，但应提供各自明确的内部接口，而不是全部塞进 PsyGetProp/PsySetProp。

最终 HDF 控制路径应是协调器直接调用 HDF charger 操作。兼容导出的 power_supply 可继续供 Linux 读取；写请求必须转换成框架约束并经过同一协调器，或者明确返回不支持。保持标准属性含义，对无法表达的请求使用明确的私有控制接口，不默默把任意命令改成另一种语义。

## 4. 建议的目标调用关系

```mermaid
flowchart TD
    App[应用 / BatteryService / BatteryHDI] --> Service[HDF 电池服务与快照]
    Gauge[FGU 样本与事件] --> State[电池状态与关系管理]
    Input[Linux USB / Type-C / PD 适配] --> State
    Profile[统一电池档案与产品上限] --> Policy[BatteryExpansion 充电策略]
    State --> Policy
    Request[受授权的限流请求] --> Vote[约束仲裁]
    Policy --> Vote
    Thermal[温控等约束] --> Vote
    Vote --> Apply[统一执行协调器]
    Apply --> Charger[HDF Charger 操作接口]
    Charger --> Chip[SC8960x core / HDF I2C / PMIC 适配]
    Charger --> State
    State --> Service
    USB[Linux USB consumer] --> Reg[Linux regulator / GPIO VBUS]
```

图示为 HDF 控制模式，charger-manager 不再写入该充电器。Linux 兼容模式保留原 charger-manager 的唯一决策权，用于迁移期间的稳定基线。

## 5. 先定义接口语义，再安排文件

以下是建议的内部能力，不是现有标准 HDI 或已经存在的函数声明：

| 能力 | 至少需要表达的内容 |
| --- | --- |
| Charger 能力查询 | 电流、电压范围和步进，支持的使能、HIZ、故障、终止检测等操作 |
| Charger 状态读取 | 充电使能、实际硬件充电阶段、输入有效性、故障和当前配置读回；不把使能等同于有充电电流 |
| Charger 目标执行 | 输入限流、充电电流、充电电压、充电允许；返回真实执行结果及量化后的值 |
| Battery 样本 | 电池电压、电流、温度、存在、SOC、有效标志和采样时间 |
| 输入电源能力 | 在线状态、sink/source 角色、允许输入电流、有效电压/协商状态、更新时间 |
| 电池档案 | 充电电压、终止电流、温度策略、OCV/内阻等表，清楚的数据来源和生命周期 |
| 控制请求 | 请求来源、作用对象、上限或禁止原因、有效期、撤销；与寄存器原始值分开 |
| 控制结果 | 请求值、每项约束、仲裁值、实际写入值、最后执行错误和当前控制模式 |

现有 BatterySnapshot 适合向 HDI 上报可用数据，但容量只有整数百分比，不能作为所有内部策略的唯一输入。策略应使用带精度、有效性和时间戳的样本；对外快照可保持现有线协议，控制接口单独设计版本。

第一步可保留 read 快照接口并增加 ChargerOps，或渐进改成带能力声明的 getProperty/setProperty。无论采用哪种形式，都要先规定写请求从哪里进入、由谁仲裁、谁最终执行，不能把新 setProperty 直接开放给所有回调。

不同类别约束分别计算：IBUS 约束影响输入电流，IBAT 约束影响电池充电电流，VREG 约束影响充电电压。不能把输入电流上限当作电池充电电流实测值，也不能对不同量纲一起求最小值。

“禁止充电”使用独立的禁止原因/使能条件表达；不能仅把电流写为 0，当前 IINLIM 最小档位仍是 100 mA。无有效输入能力或关键状态失效时按明确规则停充/降级，而不是把无效读数当成零温度、零电压。

执行多个寄存器不具备事务原子性。协调器应记录实际成功程度和失败状态，只有执行成功后才能更新 applied 状态；芯片驱动仍对硬件范围和产品硬上限做最后校验。普通停充和关闭系统输入通路必须继续区分。

## 6. 分阶段实施与完成标准

### 阶段 A：建立统一入口和可解释的约束

保留 charger-manager 控制的现有产品作为基线。HDF 的日常控制请求不再直接写寄存器，先经明确的限流请求入口提交给当前仲裁；底层独立命令保留为受限制的诊断入口，并标明它不是持久策略设置。

如需过渡期立即使用限流请求，应复用 charger-manager 创建的同一个 sprd_vote 实例，为 HDF 请求新增独立 client ID，保留正确的回调上下文，支持撤销和生命周期清理。不能创建第二套仲裁实例同时驱动 SC8960x。该桥接是过渡实现，后续可将后端切到 HDF 仲裁。

同时把 SC8960x 注册为 charger 能力提供者，继续复用同一个 chip 实例和 core 锁；不再 open/初始化第二遍。完整系统 charging/full/plugged 状态由组合状态产生，不从一个 CHG 位凭空推导。

完成标准：发起 500 mA 上限请求，读回展示请求、仲裁及量化结果；温控约束更低时温控生效；撤销请求后重新计算，不再出现原因不明的覆盖。这一阶段仍由 Linux 控制，不能宣称已完成 charger-manager 替换。

### 阶段 B：准备 HDF 5 V 充电策略

增加统一电池档案接口和输入电源接口，先封装现有 Linux 实现。DTS 或 HCS 选择一个权威电池档案来源；明确区别启动默认值与产品硬性上限，避免 FGU、CM、SC8960x 各维护一套相互冲突的值。

在 HDF 实现最小状态集：无输入、等待输入/关键数据有效、允许充电、温度/故障禁止、满充、等待重充。第一版支持已验证的 5 V 输入能力，不主动协商 9 V、PPS 或启用 charge-pump；仍需识别 Type-C 角色和输入电流上限，不能看到 USB 在线就默认允许 2 A。

让 HDF 使用同一批样本计算目标并记录，但暂不写入硬件。此时 CM 仍唯一控制，便于对照每次状态变化、温控与限流结果。HDF 的观测计算不能调用有写副作用的芯片、协商或保护接口。

完成标准：USB 插拔、温控变化、数据失效、故障、满充/重充均有可解释的目标与原因；电池档案和输入限制足以支持下一阶段。

### 阶段 C：用独立构建模式交接控制权

第一版采用构建/产品配置选择控制模式，在重启后切换，不做在线热切换。

| 项目 | Linux 兼容模式 | HDF 控制模式 |
| --- | --- | --- |
| 充电决策与仲裁 | charger-manager + 现有 sprd_vote | HDF BatteryExpansion + HDF 约束仲裁 |
| SC8960x 芯片操作 | 同一份 HDF core | 同一份 HDF core |
| 充电器 psy 写入 | 原厂命令兼容 | 不开放绕过协调器的写入 |
| 原始 HDF 写命令 | 诊断使用，避免与策略并行控制 | 经统一请求/执行边界，避免绕过仲裁 |
| USB/PD、PMIC、VBUS | Linux 平台实现 | 可继续用 Linux 平台适配 |

关闭 charger-manager 必须核对整体构建和事件依赖，不能只改一个配置项。当前 kernel.patch 把 sprd_vote、sprd_vchg_detect、sprd_fchg_extcon 与 charger-manager 一起组成 sprd-charger-manager；关闭 CM 后若仍复用这些模块，要将需要的对象改为独立构建，并重新安排注册和生命周期。

当前 charger-manager.h 在 CM 关闭时提供空的 cm_notify_event；这有助于链接，但原 FGU/USB 发往 CM 的事件随之失去处理方，不能认为已有 HDF 事件链。必须接入 HDF observer/输入事件接口，保留轮询兜底。

关闭 CM 还会移除其聚合 power_supply、容量平滑、满充/重充、欠压处理和部分 PM 调度。应检查 HDI 已选择 HDF 数据后端、原 FGU 需要的充电状态通知有替代来源，满充、低电量行为及系统关机职责有明确接收者；不能只解决限流覆盖后忽略这些功能。

完成标准：HDF 模式没有 CM 的在途写入、worker 或其他原始 setter 绕过统一路径；USB 插拔、电池存在、温控、故障、输入上限、满充/重充、休眠/恢复、重启/关机可验证，HDF 故障时仍能按定义停止充电。寄存器配置不会被第二个策略控制者覆盖。

### 阶段 D：按功能扩展

5 V 闭环稳定后，再逐项加入固定高压快充、OVP 切换时序、PPS/CP、IR 补偿、阶梯充电、多电池/多充电器。每项都明确输入、控制方和失败后的恢复路径，再决定复用、移植或重写原厂实现。

HDF 跨 OS 的目标可继续推进：将 Linux workqueue、regmap、power_supply、device_node 等留在适配边界后方。第一阶段不要求重新实现 USB/PD、FGU 校准和 GPIO regulator 才算有进展。

## 7. sprd_battery_info、sprd_vote 和 psyadapter 的处理顺序

| 模块 | 建议 |
| --- | --- |
| sprd_battery_info | 阶段 B 封装档案加载；传入拥有正确 monitored-battery 引用的节点/设备，管理表格所有权，不伪造一个无设备树关系的 psy |
| sprd_vote | 阶段 A 可复用共享实例；阶段 B/C 将仲裁抽象和结果下发分开，保留/提取算法都可。由 HDF 提供约束来源以后，单独移动 vote.c 才有意义 |
| charger-manager | 先梳理并替代所承担的策略、事件和 PM 职责，再在 HDF 构建模式中退出；不需要逐行重写整个文件 |
| sc8960x_psy | 阶段 A 保持兼容；阶段 C 关闭绕过 HDF 协调器的写入口，保留有明确消费者的读取/通知 |
| VBUS regulator | 保留本板 GPIO provider，保障 USB consumer；是否改成 fixed-regulator 是独立优化 |
| FGU | 保留已适配的采样、校准和 SOC 算法；迁移充电状态反馈和事件。后续需要更强跨 OS 能力时再拆平台依赖 |

## 8. 建议下一批实际改动

下一批优先交付一个小而完整的控制基础：

1. 明确现有 CM 模式和未来 HDF 模式；列出所有 SC8960x 写入口、状态通知和 PM 调用。
2. 给框架增加 charger 能力与内部执行接口，并将 SC8960x 接入已有注册机制。
3. 增加可提交/撤销的充电约束请求接口，先支持运行时电流上限；报告约束来源和实际执行结果。
4. 用已有 CM 仲裁作为过渡后端验证限流请求，不急于同时迁移快充和重写 SOC。
5. 准备输入源和统一电池档案接口，作为实现 HDF 5 V 策略的必要输入。

框架的单一控制路径建立后，再迁移策略才不会反复遇到“一个事件刚设置，另一个 worker 又改回去”。验收的目标是请求有明确语义、最终结果有来源、硬件执行有唯一协调方；更严格的限制生效属于正常仲裁结果。
