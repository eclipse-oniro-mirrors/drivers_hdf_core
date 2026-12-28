# HDF 电池框架

接入新芯片可先运行 [充电器和电量计示例](examples/README.md)，再按 [驱动移植指南](doc/BATTERY_DRIVER_PORTING_GUIDE.md) 完成 HCS 绑定、构建、回调实现和实板验收。示例在主机上使用虚拟寄存器，独立于产品配置。

本模块提供芯片注册、每类一个固定 slot、周期采样和 HDF 电池快照服务。
SC8960x 通过 HDF I2C 访问，UMP9620 通过父 PMIC 的 regmap 访问。Linux power_supply 桥接按需启用。

独立管理包含电池档案、OCV、SOC 估算、充电状态机和执行后端接口。板级集成见 [设备树与 HCS 迁移](doc/BATTERY_HDF_DTS_HCS_MIGRATION.md) 和 [HDI 设备访问](doc/BATTERY_HDF_HDI_DEVICE_ACCESS.md)。

Wukong100 产品 HCS 使用控制模式（`mode = 1`）、5108 mAh/21 点 OCV 档案和每十秒诊断日志。管理器通过 `battery.chargerRef` 找到 `charger.chargePolicy`，与芯片驱动读取同一份策略。托管 SC8960x 在观察模式（`mode = 0`）只注册只读后端，不初始化充电寄存器。

## 配置分层

Linux 产品的 [PSY Adapter 示例](examples/psy_adapter/README.md) 说明如何导入已有 `power_supply`、混用 Linux 电量计与原生 HDF 充电器、向 Linux 导出只读快照。在本目录执行 `python3 examples/run.py --mode psy` 可运行三个场景。

| 位置 | 内容 |
| --- | --- |
| `battery` | 电芯容量、内阻、OCV、设备关联、`samplingPolicy` 和 `estimatorPolicy` |
| `fgu` | 实例、采样开关和 `batteryRef`。采样电阻、启动校准及固定温度保留在 [UMP9620 私有配置](driver/fuelgauge/ump9620_config.h) |
| `charger` | 总线、地址、芯片 ID、充电限值、`inputType` 和 `chargePolicy` |
| [SC8960x 私有配置](driver/charger/sc8960x-charger/sc8960x_config.h) | ID 掩码、初始化、控制归属及寄存器默认值 |
| [Linux 平台配置](adapter/linux/sc8960x_platform_config.h) | PMIC syscon 路径和寄存器偏移、USB PHY 和 Type-C extcon 路径 |

HCS 版本仍为 2。旧的 `battery.chargePolicy`、其中的估算参数及指向它的 `charger.chargePolicyRef` 仍可解析。不要同时定义两份充电策略。没有充电策略时统一进入观察模式，不按产品名称推断充电权限。

SC8960x 的 `inputType` 缺省为 `"usb"`。SDP、CDP、DCP 由平台运行时识别。未提供 USB PHY 或 Type-C 检测资源时按未知 USB 来源处理，输入限流不超过 500 mA 和板级上限中的较小值。固定直流适配器可在 `charger` 中设置 `inputType = "ac"; inputVoltageUv = 5000000;`，并将 `inputCurrentUa` 配置为已确认的输入电流上限。该路径按芯片状态判断在线，跳过 USB 检测。当前仅支持单路 5 V 输入，HCS 额定输入电压与芯片的 VINDPM 调节阈值含义不同。

## 编译与运行模式

`CONFIG_DRIVERS_HDF_BATTERY` 是 HDF 电池总开关。关闭时整个电池目录不参与构建。开启时包含常驻电池管理、注册、采样和快照服务，五个硬件及兼容子项按需选择。无外设时管理状态可查询，普通轮询停止。只有电量计时保留电量估算，只有充电器时保留输入和充电状态，标准策略缺少必要量测时禁止充电。

关闭总开关也会移除 HDF 的 OTG VBUS 提供者。依赖它的产品需确认 USB/DP 所用的 `vbus-supply` 有其他提供者。关闭 HDF 不会自动启用 Linux 原生驱动。

| 产品配置 | 托管 SC8960x 的行为 |
| --- | --- |
| 产品配置加载前、释放后，或 V2 未配置充电策略 | 使用内置观察策略，可查询管理状态和有效采样数据，限值命令返回 `HDF_ERR_NOT_SUPPORT`。 |
| 管理实例使用 `mode = 0` | 观察并计算计划，不执行。缺少显式策略的旧 Wukong100 兼容配置也只观察。 |
| 管理实例使用 `mode = 1`、`profileVerified = 1` | 需要有效配置、匹配的设备和可写后端。第一次下发计划（含停充）时才初始化托管硬件，是否启充由策略和反馈决定。 |

托管 SC8960x 仅在 `enableSampling`、`managedCharging`、`initializeHardware` 允许且非只读配置时注册可写回调。板级 `managedCharging = false` 时，SC8960x 仍注册到电池框架，并通过 Linux power_supply 兼容路径提供充电器服务，初始化写入由 `initializeHardware` 决定。

## 采样调度

[调度器](src/battery_scheduler.c) 为两个角色安排同一轮采样。默认间隔为 2000 ms，事件可提前唤起，挂起或没有待准备、可采样设备时不安排下一轮。

以下为节点位置示意，省略的设备属性和充电参数见 [Wukong100 产品配置](../../../../../vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs)。

```hcs
battery {
    chargerRef = &root.charger;
    samplingPolicy {
        policy = "adaptive";
        defaultIntervalMs = 2000;
    }
    estimatorPolicy {
        estimator = 0;
        publishEstimate = 0;
    }
}
charger {
    inputType = "usb";
    chargePolicy {
        fullConfirmMs = 2000;
    }
}
```

Wukong100 选择 `adaptive`，未指定策略的产品沿用 `fixed`。服务节点显式配置的策略或产品通过 `BatterySamplingStart()` 注册的策略优先于电池档案中的配置。显式注册只允许一个 owner，释放时用同一 owner 调用 `BatterySamplingStop()`。

| samplingPolicy 可选属性 | 默认值 | 用途 |
| --- | --- | --- |
| defaultIntervalMs | 2000 | 固定周期、状态不明或保护中 |
| prechargeIntervalMs / chargingIntervalMs / topOffIntervalMs | 1000 / 2000 / 1000 | 预充、常规、收尾 |
| dischargingIntervalMs / fullIntervalMs / absentIntervalMs | 5000 / 5000 / 5000 | 放电、满充等待、确认无电池 |
| lowCapacityPercent / criticalCapacityPercent / capacityHysteresisPercent | 15 / 5 / 3 | 低电量和极低电量分别在 18% 和 8% 退出 |
| lowCapacityIntervalMs / criticalCapacityIntervalMs | 2000 / 1000 | 有效电量达到阈值后缩短周期 |
| prepareRetryMs / maxPrepareRetryMs | 1000 / 30000 | 初始化依赖等待，退避上限可配至 60000 ms |
| errorRetryMs / maxErrorRetryMs | 500 / 8000 | 运行时采样失败 |

三种策略共用按槽位独立计时的指数退避。失败后间隔翻倍，达到上限后维持该间隔，成功后清零。单独重试失败时保留健康设备的原截止时间，恢复时重新采集关联数据。PSY 通知可提前唤醒对应设备的准备流程。未确认停充时优先安排 500 ms 内的重试。预充超时、总充电超时、收尾保持及满充复核可提前触发工作队列。

固定间隔和自定义策略的建议值范围为 100～8000 ms。策略失败或返回越界值时回退到配置周期。框架为快照有效期、管理样本有效期及 SIMPLE 积分间隔中最短的窗口预留 20% 余量，并扣除采样已耗时间。等待满充复核时可提前调度。

`fullConfirmMs` 取值 1～60000 ms，默认 2000 ms。软件终止及硬件 DONE 后的 SOC 校准均要求不同时间的合格样本。相邻样本间隔超过 `sampleMaxAgeMs` 时重新计时。硬件 DONE 上报和 `topOffHoldMs` 保持原有语义。

### 自定义周期

在产品 HCS 的 `samplingPolicy` 中设置 `policy = "custom";`。产品驱动提供一组 [BatterySamplingPolicyOps](include/battery_scheduler.h)，例如：

```c
static int32_t ProductEvaluate(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    (void)context;
    plan->intervalMs = (input->pendingEvents & BATTERY_EVENT_INPUT_ATTACHED) ?
        500 : input->defaultIntervalMs;
    return HDF_SUCCESS;
}

static const struct BatterySamplingPolicyOps g_productOps = {
    .name = "custom",
    .evaluate = ProductEvaluate,
};
```

产品初始化时调用 `BatteryRegisterCustomSamplingPolicy(&g_productOps, context)`。卸载时先用相同参数调用 `BatteryUnregisterCustomSamplingPolicy()`，成功后再释放上下文。只允许一个实现，HCS 和实现的加载顺序不限。注册实现不会替换 `fixed` 或 `adaptive`。未注册、校验失败、计算失败或结果越界时使用 `defaultIntervalMs`。回调在 SAMPLE 锁内执行，禁止操作硬件、保留输入指针或重入框架。

### 事件和通知

设备在可睡眠工作线程中、释放芯片锁后调用 `BatteryReportEvent(role, context, events)`。事件位见 [battery_event.h](include/battery_event.h)。框架按角色合并，策略从 `pendingEvents` 读取本轮事件，从 `eventSourceMask` 读取来源位图。原 `BatteryChanged()` 保持立即刷新。故障和温度告警要求本轮停充，恢复需重新采集有效数据。输入拔出、在位变化、限值和恢复等事件立即采样。

以下均为 `samplingPolicy` 的可选字段：

| 属性 | 默认值 | 用途 |
| --- | --- | --- |
| eventMergeMs / eventDebounceMs / maxEventDelayMs | 50 / 100 / 500 | 容量、温度、阶段普通事件的首个等待、重复去抖、最大等待时间 |
| inputRecheckMs | 300 | 输入插入后复核，0 关闭复核 |
| voltageDeltaUv / currentDeltaUa | 10000 / 50000 | 电压、电流及平均电流通知变化量 |
| temperatureDeltaDeciC / remainingDeltaUah | 10 / 10000 | 温度、剩余容量通知变化量 |
| maxNotifyIntervalMs | 30000 | 有变化但未达到阈值时的最长通知等待 |

缓存和序列号保留真实变化。采样值与上次成功通知时的值比较，容量百分比、有效位、插拔、健康及设备状态变化立即通知。HDI 收到事件直接读缓存，正常连接每 10 秒补读，空槽或初始化阶段每 2 秒补读。回调投递失败后 1 秒重试，连接失败按 1、2、4、8、15 秒退避。

## 目录与职责

驱动向管理器注册采样和可选控制回调。管理器合并样本、执行策略并发布快照，HDI 从服务读取快照。

```text
battery/
├── include/                         设备描述、管理接口、协议、内部平台边界
├── src/
│   ├── hdf_battery_service.c         HDF 服务生命周期、命令编解码、事件发送
│   ├── hdf_battery_manager.c         驱动注册入口、采样、校验、快照合并与有效期
│   ├── battery_scheduler.c          周期策略、有效期约束和满充复核调度
│   ├── battery_device_manager.c      固定 gauge/charger slot、重复检查与注销同步
│   └── battery_expansion.c          充电计划、执行反馈和电量估算
├── adapter/
│   └── linux/
│       ├── battery_platform.c       Linux 锁、CLOCK_BOOTTIME、workqueue
│       ├── battery_psy_source.c     Linux power_supply → HDF
│       └── battery_power_supply.c   HDF → Linux power_supply
├── config/                          公共 HCS 解析和旧版产品配置兼容
├── driver/
│   ├── charger/                     SC8960x 驱动和私有配置
│   └── fuelgauge/                   UMP9620 驱动和私有配置
├── doc/                             移植、板级配置和设备访问说明
├── examples/                        驱动模板与 PSY 接入示例
└── test/                            主机回归测试和测试专用 Mock
```

`drivers/hdf_core/adapter/khdf/linux/model/battery` 仅保留 Kconfig/Makefile 接入，
电池模块自己的适配实现集中在本模块 `adapter/linux`。这里的 Linux 适配不仅包含单芯片事件衔接，
也包括整套框架使用的调度、时间和 power_supply 兼容。
`src` 不直接包含 Linux 头文件；锁和时间通过 `battery_platform.h` 的内部接口访问。
后续其他 OS 可以在 `adapter` 下实现同一平台边界。

## 接入新设备

框架管理一个逻辑电池档案和两个硬件槽位。产品 HCS 为每个实例指定唯一、非零的 `deviceId`，驱动不得自行生成 ID。`match_attr` 仍用于 HDF 匹配。硬件节点另填 `role`（0 为电量计，1 为充电器）。注册签名为 `BatteryRegister(role, device->property, &ops, context)`。使用旧配置的产品需补齐这些属性并重新生成 HCB。

Wukong100 的 `battery`、`fgu`、`charger` 分别使用 1、2、3。产品配置加载和后续注册时都会校验 `gaugeRef`、`chargerRef` 及反向 `batteryRef`。未到位的槽位允许稍后注册，显式引用错配时拒绝本次绑定或注册。UMP9620 自身仍依赖电芯档案，V2 托管充电配置仍需充电器限值。

使用 `BatteryGetDeviceCount(false/true)` 统计注册/就绪的硬件槽位，通过 `BatteryGetDeviceInfo`、`BatteryGetDeviceById` 查询状态和能力，`BatteryGetRelationship` 查询管理实例的预期关联。

### 设备就绪

`BatteryRegister()` 先占用槽位。选择以下一种方式启动采样，取得首个有效样本后才发布 `READY`。电池不在位和 USB 未连接均可作为有效样本。

- 同步设备在完成初始化和可选控制回调注册后调用 `BatteryDeviceReady(role, context)`。上下文必须匹配注册者，重复通知不会重复排队。SC8960x 在 `enableSampling = 0` 时保留诊断服务，不通知就绪。等待通知的槽位不触发周期轮询。
- 延迟设备实现 `BatteryOps.prepare(context)`，由共享工作队列调度。成功后本轮即可读取，后续正常采样不再调用准备回调。UMP9620 在准备阶段获取校准数据并使能 FGU，PSY 等待所需的数据源注册。设备实现了 `prepare` 时不允许用主动通知绕过准备。

准备期间 `HDF_ERR_DEVICE_BUSY` 和 `HDF_ERR_IO` 在下一轮工作中重试，事件也可提前唤起。其他准备错误停止重试，需注销并重新注册。已就绪设备读取返回 `HDF_ERR_INVALID_OBJECT` 或 `HDF_ERR_IO` 时，支持延迟准备的驱动下一轮重新准备。首次等待依赖使用 V6 的 `REGISTERED`，已就绪后再次等待依赖使用 `OFFLINE`。没有待准备和可采样的槽位时停止周期调度。

通知接口可睡眠，调用前先释放芯片锁。准备回调与读取回调使用相同的锁，不可重入注册、注销或就绪接口。卸载前取消并等待异步通知结束，再注销并释放上下文。

快照 V6 增加两组设备 ID、状态及能力；V2 至 V5 的格式不变。V6 即使没有测量值也返回设备状态。空槽表示未注册，不能区分未配置和初始化失败；OFFLINE 表示已注册但没有数据。只有 `BATTERY_PRESENT` 有效且 `present == 0` 才能确认无电池。此时仍保留在位检测以发现重新插入。HDI 单项查询保留可用字段，不完整的整包不作为有效电池事件发送。

产品用 `device_info.hcs` 的 `moduleName` 和 `deviceMatchAttr` 绑定驱动与实例。FGU 可通过 `batteryRef` 引用电芯档案。驱动按需使用 `BatteryParseDeviceConfig()`、`BatteryParseCellConfig()`、`BatteryParseChargeLimits()` 或 I²C 配置助手。芯片私有配置由驱动组装，见 [Sc8960xParseConfig](driver/charger/sc8960x-charger/sc8960x_config.c)。

| 用途 | 驱动接口和数据 |
| --- | --- |
| 上报 FGU 或 charger 样本 | 实现 `BatteryOps.read(void *context, struct BatteryDeviceSample *sample)`，只置位实际取得的 `sample->snapshot.validMask` 字段。charger 可以上报电池 NTC 温度和电池健康状态。使用 `BatteryRegister()` 注册角色和上下文。 |
| 确认满充后校准电量 | FGU 可实现 `BatteryOps.calibrateFull()`。 |
| 框架托管充电 | charger 硬件就绪后，以采样注册时的上下文调用 `BatteryRegisterChargerOps()`。可调芯片实现 `apply()`，开关型芯片实现 `setEnabled()`。 |
| 响应硬件状态变化 | 释放芯片锁后调用 `BatteryChanged()`，由共享的 `g_sampleWork` 调度下一轮读取。卸载时先注销角色，再释放上下文。 |
| 处理系统挂起和恢复 | 按需实现 `BatteryOps.suspend()` 和 `BatteryOps.resume()`。框架跳过空回调，恢复后统一排队采样。回调可睡眠，调用时持有 SAMPLE 和对应设备锁。 |

每个角色由一个提供者占用。服务的整份快照和单字段 IPC 都读取共享缓存。轮询、充电策略、快照提交分别由平台工作队列、BatteryExpansion 和 manager 协调。接口的单位、有效位和锁约定见 [驱动回调](include/hdf_battery_device.h) · [框架接口](include/hdf_battery_manager.h) · [快照协议](include/protocol/hdf_battery_protocol.h)。

HDI 的电池头文件搜索范围限定为 `include/protocol`。客户端通过 `BatteryWriteSnapshotRequest()` 写入版本前缀，通过 `BatteryReadControlMode()` 校验应答中的版本和模式。充电策略、调度器和完整管理状态留在驱动内部。跨仓变更要求见 [协议兼容与发布](doc/BATTERY_HDF_HDI_DEVICE_ACCESS.md#协议兼容与发布)。

可调芯片回报实际充电电压、充电电流、输入限流和使能。`programmableLimits` 声明可回读的预充电流、终止电流和重充压降。策略按需请求这些值，未请求或未声明的项在 `applied` 中记为 0。

两个角色都上报电池温度时，优先采用 charger 的值。健康状态优先保留任一角色报告的已知异常。某个角色采样出错时，快照继续发布其余有效字段，缺失字段的单项查询返回 `HDF_ERR_NOT_SUPPORT`。托管充电遇到角色读取错误会下发停充计划。

### 选择充电策略

在 `charger.chargePolicy` 中选择 `policy`。已有策略节点省略该属性时选择 `"standard"`。Wukong100 使用此策略的预充、温度迟滞、超时、满充和重充规则，需要有效的电池电压、电流、在位信息、输入能力及充电阶段。

**可选保护接口**（见 [hdf_battery_device.h](include/hdf_battery_device.h)）：

- `BatteryOps.readTemperature(void *context, int32_t *temperatureDeciC)`：FGU 或 charger 在 `read` 成功后返回电池温度（0.1 ℃），覆盖本角色的内联值。已注册的回调返回错误时，该角色的温度失效，本轮停止充电，其他有效字段保留。未注册时沿用 `read` 的温度。Wukong100 当前固定上报 20 ℃，不是传感器实测值，不能提供真实电芯温度保护。
- `BatteryChargerOps.isChargeHealthy(void *context)` 在 `BatteryOps.read` 成功后使用本轮数据判断是否允许充电。`false` 表示故障，`true` 不覆盖已有故障。读取错误由 `read` 返回。SC8960x 仅检查本轮 REG0A 的输入过压位，不消费 REG09 故障锁存。
- 两个回调均可为空，执行时持有 SAMPLE 和角色锁，不能重入注册接口。标准策略在没有对应数据源时默认放行该项，不伪造有效位。同一充电会话已取得的温度或故障反馈丢失时等待数据恢复。自定义策略可用 `requiredFields`、`requiredFeedback` 强制要求反馈。

托管充电在休眠前遇到计划过期、待处理限值或执行异常时尝试停充；正常新鲜计划保留充电路径，恢复后重新采样。管理退出时停充失败，框架保留停充重试，确认停充或移除执行器之前拒绝新的管理实例。SC8960x 启停会核对充电芯片和 PMIC 的开关状态；写失败后先停充，在检测断开并重新允许充电后才尝试重新初始化。

对于硬件自行执行预充、终止和电池保护的产品，可选择 `"hardware"`。驱动在 `BatteryChargerOps.capabilities.autonomousCharging` 中确认该能力，产品通过 `profileVerified` 确认电芯和板级配置。此模式仍需要新鲜的输入在线状态、受电角色、输入电压和可用输入电流。阶段、故障和 power-good 可通过 `BatteryChargerFeedback.validFields` 单独上报。发现已知故障会停充。

```hcs
chargePolicy {
    policy = "hardware";
    mode = 1;
    profileVerified = 1;
    sampleMaxAgeMs = 10000;
    maxInputVoltageUv = 5500000;
}
```

该示例配合 `battery.chargerRef` 引用的充电电压、充电电流及输入电流上限使用。默认从 FGU 读取 SOC。选择软件估算时，在电芯档案提供设计容量及 OCV 表，在 `battery.estimatorPolicy` 设置 `estimator = 1` 和静置校正、积分、显示参数。无充电策略时，软件估算所需的 `coldDeciC`、`hotDeciC` 也放在估算节点。使用充电策略时这两个温度边界来自充电策略。

固定电流设备在 `capabilities.fixedLimits` 中声明电池侧电流、最大输入电流及充电电压，在 `setEnabled()` 中设置开关并回读实际使能。框架逐项比较器件固定值和本轮允许上限。例如固定充电电流为 500 mA、用户请求最多 300 mA 时，框架下发停充，管理状态的 `requested.reason` 为 `BATTERY_REASON_LIMIT_UNSUPPORTED`。撤销请求后重新计算。开关型设备的 `applied.enable` 表示确认的开关状态，数值限值的回读字段为 0。

产品需要独立算法时，可实现 `BatteryChargePolicyOps.evaluate()`，声明 `requiredFields` 和 `requiredFeedback`。回调在 SAMPLE 锁下运行，接收已按产品、输入源和用户限值初始化的计划，也会收到拔线和缺样周期，缺样时 `cycle->sample` 可为空。产品自己的管理驱动在 Init 中调用 `BatteryManagementParseConfigWithPolicy(node, &ops, &config)`，让 HCS 的 `policy` 匹配 `ops.name`，再设置可选的 `policyContext` 并调用 `BatteryManagementStart()`。产品只绑定一个管理驱动，释放时调用 `BatteryManagementStop()`。 [策略接口](include/hdf_battery_management.h) · [固定电流设备与自定义策略示例](test/host/management_test.c)

## 正式接口与构建名称

| 项目 | 当前名称 |
| --- | --- |
| 框架入口 | `BatteryRegister` / `BatteryUnregister` / `BatteryChanged` |
| 读取快照 | `BatteryGetSnapshot`，结构 `BatterySnapshot` |
| 驱动回调 | `BatteryOps`，当前为 `read` 快照回调 |
| 服务模块 | `HDF_BATTERY_MANAGER` |
| HDF 服务名 | `hdf_battery` |
| 协议 | `HDF_BATTERY_VERSION = 2`，快照仍按字段编码 |
| 框架 Kconfig | `CONFIG_DRIVERS_HDF_BATTERY` |
| 电量计 | `CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU` |
| 充电器及 OTG 供电 | `CONFIG_DRIVERS_HDF_BATTERY_SC8960X` / `CONFIG_DRIVERS_HDF_BATTERY_SC8960X_VBUS` |
| Linux 桥接 | `CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE` / `CONFIG_DRIVERS_HDF_BATTERY_PSY` |
| GN 开关 | `drivers_peripheral_battery_hdf_backend` |
| HDI 传输命名空间 | `OHOS::HDI::Battery::Hdf` |
| 产品配置示例 | `vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs` |

## 用户态充电限值

### HDI SetChargingLimit

HDF 路径通过 `HDF_BATTERY_UPDATE_HDI_LIMITS`（20）提交一批增量限制。命令只在产品管理会话处于控制模式时接受。HDI 和内核需配套更新，旧内核不支持命令 20 时直接返回错误，不会回退到整包覆盖。Linux 后端继续使用原有文件接口。

| HDI 入参 | HDF 路径约定 |
| --- | --- |
| `TYPE_CURRENT` | 电池侧充电电流上限，0 至 10000 mA。USB 输入电流预算仍由输入源和板级配置约束 |
| `TYPE_VOLTAGE` | 电池侧充电电压上限，0 至 4500 mV |
| `protocol` | 支持空字符串（默认通道）、`sc` 和 `buck`，区分大小写。对应热管理的请求来源，与芯片型号无关 |
| `value = 0` | 仅撤销该通道、该类型的限值。保留本次未提供的其他限制 |

单位沿用当前热管理配置，HDI 转换为 µA 和 µV 后发送。空列表、非法类型、负数、超上限值返回 `HDF_ERR_INVALID_PARAM`，未知通道返回 `HDF_ERR_NOT_SUPPORT`。同一批内同一通道和类型出现多次时取最后一次更新。任一元素校验失败时整批不提交。

内核为本次管理会话保存限制，在采样锁下更新。单充电器对每种类型采用所有有效上限中的最小值，再与板级配置、输入预算和原命令 19 请求共同约束计划。HDI 断开或重新连接不会自动撤销限制，撤销需显式传 0。结束管理会话会清空限值。

例如先提交 `{TYPE_CURRENT, "sc", 1000}` 和 `{TYPE_CURRENT, "buck", 1100}`，再单独提交 `{TYPE_VOLTAGE, "sc", 4200}`。额外上限为 1000 mA 和 4200 mV。仅撤销 sc 电流后，剩余上限为 1100 mA 和 4200 mV。

成功返回只确认提交。下一轮采样才会更新充电计划与执行读回。低于硬件最小可编程值的限制会导致停充，例如 Wukong100 的 SC8960x 最低电压为 3856 mV，热管理下发 3000 mV 时无法启充。撤销或提高限制后重新评估，其他保护仍然有效。

### 原有限值请求

可访问 `/dev/hdf_battery` 的客户端可以通过 HDF `Dispatch` 提交 `HDF_BATTERY_SET_CHARGE_LIMITS`（19）。请求依次包含五个 `uint32_t` 字段。客户端可用 `BatteryWriteLimitRequest()` 编码。 [协议定义](include/protocol/hdf_battery_protocol.h) · [编码函数](include/hdf_battery_management_protocol.h)

| 字段 | 含义 |
| --- | --- |
| `version` | `HDF_BATTERY_VERSION`（2） |
| `disable` | 1 表示禁止充电，0 表示由充电策略判断 |
| `chargeCurrentUa` | 电池侧充电电流上限，单位 µA |
| `inputCurrentUa` | 输入电流上限，单位 µA |
| `voltageUv` | 充电电压上限，单位 µV |

各限值填 0 表示取消对应的额外约束。将 `disable` 和三个限值全部填 0 可清除命令 19 的整份请求，HDI 独立限值仍然生效。每次调用替换同一份运行时请求。命令通过返回码确认提交，回复没有业务字段。托管模式在下一轮采样时按电池档案和当前输入能力计算并应用限值，可通过 `HDF_BATTERY_GET_MANAGEMENT` 查看请求计划和执行结果。观察模式只计算计划。未启用或未启动充电管理时返回 `HDF_ERR_NOT_SUPPORT`。

## HDI 无外设兼容

空板默认数据由用户态 [HdfBatteryDataAdapter](../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_data_adapter.cpp) 合成，内核保留真实槽位状态和有效字段。[Mock 驱动](test/mock/battery_mock.c) 仅由主机测试链接，用于验证注册和失败回滚，不进入产品镜像，也无需产品 HCS 节点。

HDI 后端内置自动适配，无需 HCS 开关或产品回调。首次读取到 V6 双空槽且无有效字段时开始等待，期间每秒复查，主动查询返回 `HDF_ERR_DEVICE_BUSY`。连续 5 秒后，只有现有管理接口明确返回观察模式才生成内存 Mock（电量 11%、不在位、未插电、未充电）。等待结束即使内核序列号不变也会触发首次推送。

通信中断会重置等待时间。后端实例一旦看到真实设备、真实数据或确认托管控制模式，后续即使设备注销或服务重连也不会退回 Mock。双空槽只说明没有已注册的驱动，不能由此确认物理电池不存在。观察模式下两个驱动均未能注册时仍可能满足自动模拟条件。

电量计就绪、在位且容量、电压、电流和温度均有效时，若从未检测到充电器且其槽位为空，HDI 用未知枚举补齐充电状态及插入类型。仅有充电器、真实电池移除或测量失效时只提供有效属性，不合成电量。单项查询、整包查询和回调共用适配结果；不缓存历史电量，不写文件或内核，也不参与充电控制。

## 调用与并发边界

单电池框架由 `hdf_battery_manager.c` 持有一个 [BatteryManagerContext](src/battery_manager_context.h)。挂起标志属于整个管理器，内部状态按职责分组。

- `BatteryDeviceManager` 保存固定设备槽位和电池绑定关系。设备注销只释放对应槽位。
- `BatterySnapshotContext` 保存各角色样本、已发布快照和查询错误码。采样和恢复在 SAMPLE 锁下更新样本，快照读者只持有 SNAPSHOT 锁。
- `BatteryManagementContext` 保存管理会话、策略、估算器、限值和执行状态。标准策略使用会话内的 `policyContext`，自定义策略保留产品传入的上下文。管理退出不清空已注册设备或快照；若停充失败，保留停充重试，成功后才能启动下一次管理会话。

每轮采样开始时框架记录 `sample->sampledAtMs`，每个角色只调用一次 `BatteryOps.read`。FGU 填充 `sample->snapshot`。充电器将原 `BatteryChargerOps.read` 的采集逻辑合入该回调，同一组硬件读数生成对外快照、`sample->input` 和 `sample->feedback`。新采集的输入与反馈使用本轮时间戳，已有缓存保留原时间戳。仅提供输入或阶段反馈的充电器可以不设置快照字段。

策略在采样结束后检查数据新鲜度。读取失败时丢弃该角色本轮输出，设备注销引起的快照重建不重新读取硬件状态。SC8960x 允许接口仍连接、VBUS 已失效时上报 USB 在位并禁止充电。执行后的寄存器和 PMIC 读回单独保留。

驱动调用 Manager 的注册入口，Manager 委托 DeviceManager 保存 slot；服务请求快照时只读取缓存。
Linux worker 调用 Manager 采样，Manager 经 DeviceManager 调用具体驱动。
DeviceManager 不负责服务对象、快照字段分配或采样周期。

采样及注册/注销由 SAMPLE 锁串行化；设备回调与移除还使用各自 slot 的锁。
快照发布和查询使用独立 SNAPSHOT 锁，读取快照不会等待芯片 I2C 事务完成。
注销等待在途采样结束后清除对应样本，避免已移除设备的数据被延迟发布。
驱动回调不得注册/注销设备；驱动释放时也不能持有芯片锁等待注销。
SERVICE 锁保护服务对象及观察者注册信息。发布通知时在锁内取得观察者引用，释放锁后执行回调。回调可能并发进入，应只排队工作，禁止在回调内同步注销自身。`BatteryClearObserver()` 会停止分发新回调，等待该观察者的在途回调全部退出。随后调用者还需同步取消已排队的工作，才能释放上下文。

当 HDF 服务已挂载时，通知是否成功由 HDF 事件投递结果决定。即使本地观察者已排队，投递失败仍需重试。没有挂载服务时，成功调用本地观察者即可完成通知。

## 配置与验证

在 OpenHarmony 源码根目录运行 [主机测试](test/README.md)。`core` 使用独立测试配置，全量运行还覆盖产品 HCS、芯片驱动、示例及 HDI 传输。

```sh
python3 drivers/hdf_core/framework/model/battery/test/host/run.py --module core
python3 drivers/hdf_core/framework/model/battery/test/host/run.py
```

主机测试使用真实 HCS 编译/解析器、驱动、SBuf 和用户态传输代码，模拟 I2C、时间、PM 与调度。
覆盖注册冲突、配置绑定、快照编码、样本失效、传输重连、设备离线与无电池处理。
配置片段和 Kbuild 源文件路径也参与验证。
