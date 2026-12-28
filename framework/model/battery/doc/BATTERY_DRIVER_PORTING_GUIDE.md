# HDF 充电器与电量计移植指南

这份指南面向准备接入新芯片的驱动开发者。当前框架管理一份逻辑电池档案、一个电量计槽位和一个充电器槽位。可以先移植其中一个外设。使用已有的快照字段和控制语义时，接入点在设备驱动、产品配置和构建文件，HDI 与 BatteryService 接口保持不变。

- [先运行示例](#先运行示例)
- [确定移植范围](#确定移植范围)
- [配置设备与关系](#配置设备与关系)
- [接入构建](#接入构建)
- [初始化和释放](#初始化和释放)
- [实现统一采样](#实现统一采样)
- [移植电量计](#移植电量计)
- [移植充电器](#移植充电器)
- [调度与事件](#调度与事件)
- [上层如何识别缺失数据](#上层如何识别缺失数据)
- [验收和排错](#验收和排错)

## 先运行示例

在 OpenHarmony 源码根目录执行以下命令。已有 `hc-gen` 时可以跳过构建工具这一步。

```sh
make -C drivers/hdf_core/framework/tools/hc-gen
python3 drivers/hdf_core/framework/model/battery/examples/run.py
```

在电池模块目录内可用 `python3 examples/run.py --mode observe` 单独检查观察模式，或用 `python3 examples/run.py --mode control` 检查模拟控制。Linux 主机需要 Python 3、GCC、pthread、ASan、UBSan，构建 `hc-gen` 还需要 C++14 编译器和 Make。示例允许通过 `HC_GEN` 指定已有的可执行文件。完整输出解释和场景入口见 [examples/README.md](../examples/README.md)。

| 阅读顺序 | 文件 | 移植时关注 |
| --- | --- | --- |
| 1 | [设备加载配置](../examples/config/device_info.hcs)、[电池配置](../examples/config/battery.hcs) | HDF 加载哪个模块，传入哪个节点，管理器期望绑定哪个实例 |
| 2 | [电量计驱动](../examples/fuelgauge_template/fuelgauge_template.c) | `GaugeProbe` 读取档案，`GaugePrepare` 等待硬件，`GaugeRead` 发布有效字段 |
| 3 | [充电器驱动](../examples/charger_template/charger_template.c) | `ChargerRead` 上报输入和反馈，`ChargerHealthy` 判断故障，`ChargerApply` 执行和读回 |
| 4 | [主机测试](../examples/host/example_test.c) | `main` 管理加载和释放，`TestSamples` 注入设备状态，`Step` 执行一轮，`ReadService` 验证上层可见数据 |
| 5 | [设备回调](../include/hdf_battery_device.h)、[管理器 API](../include/hdf_battery_manager.h)、[快照协议](../include/protocol/hdf_battery_protocol.h) | 开发时以当前头文件中的类型、返回值和有效位为准 |

**示例边界**　两个驱动的寄存器都在内存中。示例 HCS 默认使用 `mode = 0` 和 `profileVerified = 0`。[模拟控制覆盖文件](../examples/host/control_sim.hcs) 只在主机上使用。示例中的地址、芯片 ID、电池曲线和保护参数都没有经过实板验证。实际产品从观察模式开始，在硬件、电芯、板级保护和控制归属验证完成后再评估控制模式。

## 确定移植范围

先记录芯片型号与修订号、数据手册版本、原理图连接、总线和地址、供电时序、复位条件、IRQ 极性、检测脚、采样电阻、校准来源以及休眠唤醒依赖。充电器还要确认谁负责输入协商、充电使能、系统电源路径、反向供电和看门狗。

| 目标 | 驱动需要提供 | 可以复用 |
| --- | --- | --- |
| 独立电量计 | 芯片识别、采样、单位换算、在位检测，以及芯片需要的初始化和校准 | 电量计槽位、档案解析、采样退避、快照、HDI |
| PMIC 内置电量计 | 父设备句柄、regmap 或平台读写、标定参数、在位检测 | 同一套 `BatteryOps`。并不要求所有电量计都接 I2C |
| 只读充电器 | 连接来源、充电状态、实际能获取的输入能力和反馈 | 充电器槽位、快照、事件与观察策略 |
| 可调充电器 | 只读部分和 `apply`，量化、停充与实际寄存器读回 | 策略、用户限值、执行校验、失败重试 |
| 只能开关的充电器 | 只读部分和 `setEnabled`，声明固定硬件上限 | 固定上限检查和实际使能校验 |
| 已有 Linux power_supply 提供者 | 可选用 [只读来源适配器](../adapter/linux/battery_psy_source.c) 接入已有属性 | 适配的角色占用同一槽位，同角色只保留一个来源 |

### 建议目录和职责

以下 `acme` 文件名仅用于说明新驱动如何组织。示例代码保留在 `examples`，产品通过独立的芯片目录接入。

```text
framework/model/battery/
  driver/charger/acme/
    acme_charger_hdf.c      HdfDriverEntry、回调和生命周期
    acme_charger_core.c     寄存器访问、位域解析、限值编码和读回
    acme_charger_config.h   芯片私有参数、寄存器默认值
  driver/fuelgauge/acme/
    acme_gauge_hdf.c        HDF 注册、准备、采样和校准
    acme_gauge_config.h     采样电阻、标定规则和芯片差异
  adapter/linux/
    acme_platform.c         可选的 Linux 资源获取、通知与释放
    acme_platform_config.h  平台私有路径及资源定义
```

同一产品可在 HCS 中描述设备身份、总线连接、电池档案、输入类型和公共策略。芯片私有配置可保留在驱动的 `config.h`。依赖 Linux 的 PMIC syscon、NVMEM、USB PHY 路径和 Type-C extcon 放在平台适配层。接入 L0/L1 时按目标平台实现资源访问、时钟、同步和事件来源，公共节点无须填写 Linux 路径。本指南的内核构建示例针对 KHDF/Linux，未覆盖其他内核的整机构建。

可参考 [SC8960x 驱动](../driver/charger/sc8960x-charger/sc8960x_hdf.c)、[SC8960x 平台资源](../adapter/linux/sc8960x_platform_config.h)、[UMP9620 驱动](../driver/fuelgauge/ump9620_fgu_hdf.c) 和 [UMP9620 平台适配](../adapter/linux/ump9620_fgu_platform.c)。移植时保留新器件实际具有的依赖。

## 配置设备与关系

### 四种标识分别解决什么问题

| 字段 | 示例 | 解析或验证位置 |
| --- | --- | --- |
| `device_info.moduleName` | `HDF_EXAMPLE_GAUGE` | 与 `HdfDriverEntry.moduleName` 完全一致，找到编入镜像的驱动入口 |
| `deviceMatchAttr` 和 `match_attr` | `example_gauge` | 两端字符串一致，HDF 把匹配到的资源节点传给 `device->property` |
| `deviceId` 和 `role` | `102`、`0` | HCS 定义的实例身份和槽位。管理器按角色注册，再校验 ID 和关联 |
| `chipName` 和 `chipId` | `VirtualGauge`、`0x51` | 驱动识别型号的配置。实物需要读取芯片 ID 或使用器件规定的识别方法 |

`serviceName = "hdf_battery"` 是对外快照服务名。`HDF_BATTERY_MANAGER` 提供该服务，`HDF_BATTERY_MANAGEMENT` 读取电池档案和策略。两者各保留一个。芯片驱动只向管理器注册，通常无须额外向 HDI 发布服务。

### HCS V2 的设备关系

```text
HDF_BATTERY_MANAGEMENT  ->  battery (deviceId 101, 无 role)
                              | gaugeRef    -> fgu     (deviceId 102, role 0)
                              | chargerRef  -> charger (deviceId 103, role 1)
fgu.batteryRef          ->  battery
```

1. 把 [device_info 示例](../examples/config/device_info.hcs) 中需要的 `deviceNode` 合入产品现有的 host。已有管理节点时复用它们。主机示例自带的 `template host`、根节点和加载器只用于独立演示。
2. 从 [battery.hcs](../examples/config/battery.hcs) 选择需要的节点，改成产品自己的 `match_attr`、名称和非零 `deviceId`。电池、电量计和充电器 ID 互不重复。`role = 0` 对应 `BATTERY_GAUGE`，`role = 1` 对应 `BATTERY_CHARGER`。电池档案不写 `role`。
3. 在产品 HCS 入口包含这些节点。`gaugeRef`、`chargerRef` 使用实际 HCS 节点路径。提供了 `batteryRef` 的设备应当指向同一档案。管理器既支持先注册设备后绑定档案，也支持先绑定再注册。
4. 对照 [配置解析](../config/battery_config_parser.c) 和 [槽位校验](../src/battery_device_manager.c) 检查关系。省略某个引用表示没有显式指定该角色的期望 ID，仍允许符合条件的设备注册。要移除一个角色，还需移除相应加载节点或让驱动跳过注册。

| 配置组合 | 建议操作 | 预期 |
| --- | --- | --- |
| 两个外设 | 保留两个引用和两个驱动节点 | 统一采样，满足条件时标准策略可生成启充计划 |
| 只有电量计 | 移除充电器加载节点、`chargerRef` 和无用的充电器配置 | 保留电池档案和 `gaugeRef`。无充电策略时进入观察模式 |
| 只有充电器 | 移除电量计加载节点、`gaugeRef` 和无用的电量计配置 | 仍能发布输入与充电状态。标准策略缺少电池在位、电压和电流时禁止启充 |
| 没有外设 | 可保留管理和服务，去掉两个加载节点及相应引用 | 槽位均为空，普通采样停止，设备状态仍可查询 |

`enableSampling` 由驱动读取。模板对关闭采样返回 `HDF_ERR_NOT_SUPPORT` 并跳过注册。槽位管理器本身校验身份，产品驱动仍需要处理这个开关。省略依赖某节点的引用时，同时检查驱动的 `Probe` 是否需要它。示例电量计调用 `BatteryParseCellConfig`，因此依赖完整的 `batteryRef`，能独立输出 SOC 的芯片可以按自身需要选择是否读取档案。

### 配置字段从哪里取值

| 位置 | 关键字段 | 约束和来源 |
| --- | --- | --- |
| `battery` | `batteryName`、`fullCapacityMah`、`internalResistanceUohm`、`technology`、`ocvTable` | 示例电量计的档案解析要求 100 至 20000 mAh，内阻不超过 1000000 uOhm，技术字符串含结尾最多 32 字节。使用电芯厂商资料和实测结果 |
| `ocvTable` | 交替排列的电压 uV 和 SOC 千分比 | 2 至 32 对，两个维度均严格递增，SOC 端点为 0 和 1000。使用静置电压，避免把充电过程的端电压当成 OCV |
| `fgu`、`charger` | `configVersion = 2`、`chipName`、`enableSampling`、身份和引用 | 芯片私有标定数据由各自驱动校验 |
| I2C 设备节点 | `i2cBus`、`i2cAddress`、`chipId` | `BatteryParseI2cConfig(node, true, ...)` 要求三项齐全。地址范围为 0x08 至 0x77，填写未左移的七位地址 |
| `charger` | `chargeVoltageUv`、`chargeCurrentUa`、`inputCurrentUa`、`inputType` | 分别对应电池侧充电电压、充电电流、输入端电流上限和接口类型。板端额定值、源端可用能力和用户限值共同约束执行 |
| `battery.samplingPolicy` | `policy` 和各场景周期 | `fixed`、`adaptive` 或 `custom`。由调度器选择下次采样时间 |
| `battery.estimatorPolicy` | `estimator`、`publishEstimate` | 示例 `0/0` 使用电量计 SOC。选择 `estimator = 1` 时需要积分和静置校正参数，见 `ParseEstimatorPolicy` |
| `charger.chargePolicy` | `policy`、`mode`、`profileVerified`、`sampleMaxAgeMs` 及策略参数 | 管理器通过 `battery.chargerRef` 找到此节点。缺少策略时观察。控制配置需要通过完整校验，`profileVerified` 由产品验证结果决定 |

新配置把充电策略放在 `charger` 下面。旧版 `battery.chargePolicy` 和 `chargePolicyRef` 仅用于兼容，避免同时配置两份。示例 [hdf.hcs](../examples/config/hdf.hcs) 可以独立编译，真实产品可参考 [Wukong100 配置布局](../../../../../../vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs)。

## 接入构建

在 KHDF/Linux 的 [Kconfig](../../../../adapter/khdf/linux/model/battery/Kconfig) 中，把两个布尔配置放进已有的 `if DRIVERS_HDF_BATTERY` 块。以下假设两颗芯片都使用 HDF I2C，实际依赖按硬件调整。

```kconfig
config DRIVERS_HDF_BATTERY_ACME_CHARGER
    bool "ACME HDF charger"
    depends on DRIVERS_HDF_PLATFORM_I2C && I2C=y
    default n

config DRIVERS_HDF_BATTERY_ACME_GAUGE
    bool "ACME HDF fuel gauge"
    depends on DRIVERS_HDF_PLATFORM_I2C && I2C=y
    default n
```

在同目录的 [Makefile](../../../../adapter/khdf/linux/model/battery/Makefile) 中，将新目标放入已有的 `ifeq ($(CONFIG_DRIVERS_HDF_BATTERY),y)` 范围。沿用 `BATTERY_MODEL_OBJ` 相对路径。芯片私有头文件优先由同目录源文件包含。

```makefile
obj-$(CONFIG_DRIVERS_HDF_BATTERY_ACME_CHARGER) += $(BATTERY_MODEL_OBJ)/driver/charger/acme/acme_charger_hdf.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_ACME_CHARGER) += $(BATTERY_MODEL_OBJ)/driver/charger/acme/acme_charger_core.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_ACME_GAUGE) += $(BATTERY_MODEL_OBJ)/driver/fuelgauge/acme/acme_gauge_hdf.o
```

对应产品的 defconfig 片段如下。移植单一芯片时仅开启需要的子项。这里没有把示例挂到任何产品。

```text
CONFIG_DRIVERS_HDF_BATTERY=y
CONFIG_DRIVERS_HDF_PLATFORM_I2C=y
CONFIG_I2C=y
CONFIG_DRIVERS_HDF_BATTERY_ACME_GAUGE=y
CONFIG_DRIVERS_HDF_BATTERY_ACME_CHARGER=y
```

检查生成的 `.config`、内核链接结果和最终 HCB。确认依赖没有把子项关掉，设备入口可被 HDF 发现，产品实际加载的节点也已更新。若需要单独的 `adapter/linux/*.c`，将它挂到对应芯片开关，公共目标避免被两个子项重复链接。切换已有产品时还要检查以下几项。

- 保留 I2C 控制器、PMIC 父设备、供电、GPIO 和必要的 USB/OTG VBUS 提供者。核对 DTS 中依赖这些资源的消费者。
- 同一物理芯片的写控制权交给一个驱动。使用 HDF 直接访问芯片时，排查原有 Linux 驱动、charger-manager、调试节点或其他服务是否仍在改写相同寄存器。
- `PSY_SOURCE` 将已有 Linux 数据读入 HDF，`PSY` 向 Linux 提供兼容视图。选择方向时避免回读自身或重复占用槽位。参见 [PSY Adapter 配置与可运行示例](../examples/psy_adapter/README.md)。
- 编入电池框架和设备只决定代码可用性。观察模式下还应检查 `Init`、复位、IRQ、看门狗和平台适配代码是否存在隐式充电写入。

## 初始化和释放

### 回调清单

| 接口 | 适用角色 | 实现要求 |
| --- | --- | --- |
| `HdfDriverEntry.Init / Release` | 两者 | 模板中负责资源申请、注册以及对称退出，使用 `HDF_INIT` 导出入口 |
| `BatteryOps.read` | 两者 | 注册必需，统一采集本角色的有效数据 |
| `BatteryOps.prepare` | 两者 | 可选。等待父设备、首轮转换或可重试初始化时使用 |
| `BatteryOps.suspend / resume` | 两者 | 可选。按硬件需求处理时钟、电源、IRQ 和状态恢复。恢复操作允许重试 |
| `BatteryOps.readTemperature` | 两者 | 可选。提供电池温度的独立读法，覆盖同一角色 `read` 中的温度 |
| `BatteryOps.calibrateFull` | 电量计 | 可选。芯片支持且产品允许时才实现满充校准 |
| `BatteryChargerOps.isChargeHealthy` | 充电器 | 可选。对当前读到的故障作否决判断 |
| `BatteryChargerOps.apply` | 可调充电器 | 写入计划并返回实际读回的值 |
| `BatteryChargerOps.setEnabled` | 开关型充电器 | 与 `apply` 互斥。配合 `capabilities.fixedLimits` 使用 |

### 同步就绪

[ChargerInit](../examples/charger_template/charger_template.c) 的加载路径适合在 `Init` 中就能完成硬件识别和准备的器件。

```text
分配 chip -> 校验 HCS -> 打开总线并识别设备 -> 初始化回调依赖
    -> BatteryRegister(BATTERY_CHARGER, device->property, &samplingOps, chip)
    -> device->priv = chip
    -> BatteryRegisterChargerOps(&chargerOps, chip)    可选
    -> BatteryDeviceReady(BATTERY_CHARGER, chip)
    -> worker 调用 read -> 成功采样后设备状态变为 READY
```

`BatteryDeviceReady` 让管理器开始采样。设备注册成功、允许采样、得到有效样本是三个不同的时点。只读驱动可省略执行回调。需要 `isChargeHealthy` 时可单独注册只包含该回调的 `BatteryChargerOps`。同步电量计复用上述顺序，角色改为 `BATTERY_GAUGE` 并跳过充电器后端注册。

### 延迟准备

[GaugeInit 和 GaugePrepare](../examples/fuelgauge_template/fuelgauge_template.c) 演示另一条路径。先准备好上下文和所有回调需要的同步对象，再带着 `.prepare` 注册。注册成功后采样线程即可进入回调，避免依赖 `Init` 后续尚未执行的赋值。实现了 `prepare` 的设备再调 `BatteryDeviceReady` 会得到 `HDF_ERR_NOT_SUPPORT`。

| `prepare` 返回值 | 框架行为 | 适用场景 |
| --- | --- | --- |
| `HDF_SUCCESS` | 同一轮继续 `read` | 依赖已满足，设备可访问 |
| `HDF_ERR_DEVICE_BUSY` | 等待后重试，首次准备时仍为 `REGISTERED` | 父设备正在探测、首轮转换尚未完成 |
| `HDF_ERR_IO` | 进入可重试路径，记录错误 | 可恢复的总线错误 |
| 其他错误 | 停止本次准备流程，需要重新注册才能重新准备 | ID 不匹配、参数无效或不可恢复的配置错误 |

示例首次 `prepare` 故意等待一轮。实物应检查实际的 provider、转换完成位或中断状态。若 `Init` 在 `BatteryRegister` 之前直接失败，框架没有该槽位，采样退避也不会替它重跑 `Init`。对于可能晚到的依赖，在 `prepare` 中检查并支持重复调用。设备已激活后，带 `prepare` 的驱动在 `read` 返回 `HDF_ERR_IO` 或 `HDF_ERR_INVALID_OBJECT` 时会重新准备。避免每次重试重复申请 IRQ、重复复位或丢掉累计电量。

### 所有权、并发与回滚

- 每个实例持有一份长期有效的 `chip`。`BatteryRegister`、`BatteryDeviceReady`、`BatteryRegisterChargerOps`、`BatteryReportEvent` 和 `BatteryUnregister` 使用同一个指针。回调表会被保存，模板使用 `static const`。
- `read`、`prepare` 等设备回调由框架串行调用，可在允许睡眠的上下文访问总线。执行路径持有 SAMPLE 锁和对应角色锁，避免从回调重入注册、注销、上报事件或其他需要相同锁的接口。IRQ 与平台通知仍需驱动自行同步。
- 探测失败或 `BatteryRegister` 失败时，仅释放本实例已申请的资源，避免注销其他实例。注册成功后，若后端注册或就绪通知失败，走统一的 `Release`。模板用重复注册测试验证失败实例的 `priv` 为空。
- 退出时先阻止新的 IRQ、通知和定时任务，再等待已排队的工作结束。释放芯片锁后调用 `BatteryUnregister(role, chip)`。框架等待正在进行的采样，必要时尝试最后一次停充。此时总线、电源和上下文仍需可用。注销返回后再关闭总线、释放平台资源、清空 `device->priv` 并释放内存。
- 挂起前管理器检查计划新鲜度、执行确认和待处理请求。新鲜且已确认的计划可能保留。硬件有看门狗或持续保护要求时，由平台和驱动确认休眠期间仍安全。唤醒后缓存先失效，`resume` 失败可重试，成功采样后重新发布。

## 实现统一采样

[BatteryDeviceSample](../include/hdf_battery_device.h) 的输出在本轮开始前已清零。管理器提供 `sample->sampledAtMs`，每个到期角色在本轮通过一次 `read` 采集所需数据。芯片可能需要多次总线事务，建议先取得一致的一组原始值，再从中构造快照、输入能力和反馈。对读清寄存器尤其要保证故障不会被重复读取清掉。

### 快照字段与单位

[协议头](../include/protocol/hdf_battery_protocol.h) 的 `BatterySnapshotValid` 校验字段，管理器另行校验角色掩码。跨角色写入不允许的有效位会使整个角色的样本无效。

| 角色 | `snapshot` 字段 | 对应 `validMask` 位 | 单位或含义 |
| --- | --- | --- | --- |
| 电量计 | `capacityPercent` | `BATTERY_CAPACITY` | 整数 0 至 100 |
| 电量计 | `voltageUv` | `BATTERY_VOLTAGE` | 电池端电压，uV |
| 电量计 | `currentUa` | `BATTERY_CURRENT` | 瞬时电池电流，uA，流入电池为正，放电为负 |
| 电量计 | `currentAverageUa` | `BATTERY_CURRENT_AVERAGE` | 平均电流，符号与瞬时电流一致 |
| 电量计 | `present` | `BATTERY_PRESENT` | 确认在位为 1，确认不在位为 0，未知则不置位 |
| 电量计 | `fullCapacityUah` | `BATTERY_FULL_CAPACITY` | 满容量，uAh，必须大于 0 |
| 电量计 | `remainingCapacityUah` | `BATTERY_REMAINING_CAPACITY` | 剩余容量，uAh，需要同时提供满容量，值在 0 与满容量之间 |
| 电量计 | `technology` | `BATTERY_TECHNOLOGY` | 非空且在数组内以 NUL 结尾 |
| 两者 | `temperatureDeciC` | `BATTERY_TEMPERATURE` | 电池温度，0.1 °C，250 表示 25 °C |
| 两者 | `health` | `BATTERY_HEALTH` | 电池健康状态，使用 `HDF_BATTERY_HEALTH_*` |
| 充电器 | `plugged` | `BATTERY_PLUG` | `HDF_BATTERY_PLUG_*`，包含 NONE、USB、AC、WIRELESS |
| 充电器 | `status` | `BATTERY_STATUS` | `HDF_BATTERY_STATUS_*`，映射芯片实际充电状态 |
| 充电器 | `pluggedMaxCurrentUa`、`pluggedMaxVoltageUv` | `BATTERY_INPUT_LIMITS` | 输入侧可用电流上限和标称电压，共用一个有效位，确认离线时两者为 0 |

`sequence`、快照时间戳和 `devices[]` 由管理器维护。快照取所含角色中最早的采样时刻。输入与反馈有独立时间戳，新读到的值使用 `sample->sampledAtMs`，缓存数据保留原始时间。快照字段只填本轮可信测量，避免把陈旧缓存重新标成新样本。协议枚举应逐个映射，不能直接强转 Linux 或 HDI 枚举。

### 部分成功与读失败

| 本轮结果 | 驱动返回值 | 框架可见结果 |
| --- | --- | --- |
| 温度不可用，电压、电流可用 | `HDF_SUCCESS`，只置有效字段 | 保留可用数据 |
| 明确电芯已拔出 | `HDF_SUCCESS`，只置 `BATTERY_PRESENT` 并填 0 | 电量计依然可以是 READY |
| SOC 真实为零 | `HDF_SUCCESS`，置 `BATTERY_CAPACITY` 并填 0 | 上层能识别真实的 0% |
| 未提供任何可用数据 | `HDF_ERR_NOT_SUPPORT` | 已采样的槽位标为 OFFLINE，按调度器规则重试 |
| 设备总线读失败 | `HDF_ERR_IO` | 该角色本轮数据失效，设备记录 ERROR，另一角色仍可提供有效字段 |
| 采样成功但填入非法枚举或越界容量 | 框架转为 `HDF_ERR_INVALID_PARAM` | 该角色整份样本被丢弃 |

有独立温度传感器时，可实现 `readTemperature`。框架在 `read` 成功后读取，失败时保留其他字段并阻止本轮启充。两个角色都有电池温度时，合并优先使用充电器侧有效的电池 NTC。健康状态合并会保留已知故障。避免把芯片结温当作电芯温度，也不要用固定值表示传感器测量。现有 UMP9620 的固定 20 °C 配置不能提供真实的过温保护。

## 移植电量计

### 把模拟寄存器换成实际读数

1. 修改 [ExampleGauge](../examples/fuelgauge_template/fuelgauge_template.h)，用总线句柄、设备地址、校准系数、锁和硬件状态替换 `registers`、`ioError` 及测试计数器。保留每个实例独立的上下文。
2. 修改 `GaugeProbe`。从 HCS 取得设备配置和所需档案，检查总线和芯片版本。模板只比较了虚构的配置值，真机需要验证硬件身份。PMIC 内置电量计可改为获取父设备资源。
3. 修改 `GaugePrepare`。等待供电和转换完成，读取标定值，验证比例与偏移范围。依赖缺失时返回对应错误。如果探测时已经全部就绪，也可删掉该回调并在注册完成后调用 `BatteryDeviceReady`。
4. 修改 `GaugeRead`。在位检测可独立读取时优先判断在位，再读取电压、瞬时或平均电流、SOC 和温度。区分芯片手册定义的无效编码与合法的零值。
5. 按硬件能力实现 `GaugeCalibrateFull` 和休眠恢复。完整模拟中的 `socPermille = 1000` 只改变虚拟寄存器。真机没有可靠校准接口时省略回调。

下面的读操作适用于八位寄存器地址、单字节数据且支持两段组合传输的器件。实际地址宽度、字节序、锁和转换等待条件由芯片决定。可对照 [SC8960x 的 ScRead](../driver/charger/sc8960x-charger/sc8960x_core.c)。

```c
#include "i2c_if.h"

static int32_t AcmeReadByte(DevHandle bus, uint16_t addr, uint8_t reg, uint8_t *value)
{
    uint8_t data = 0;
    struct I2cMsg messages[] = {
        {.addr = addr, .flags = 0, .len = 1, .buf = &reg},
        {.addr = addr, .flags = I2C_FLAG_READ, .len = 1, .buf = &data},
    };
    if (bus == NULL || value == NULL) {
        return HDF_ERR_INVALID_PARAM;
    }
    if (I2cTransfer(bus, messages, 2) != 2) {
        return HDF_ERR_IO;
    }
    *value = data;
    return HDF_SUCCESS;
}
```

在初始化阶段用 `I2cOpen` 打开 HCS 指定的总线，在失败回滚和退出时对应调用 `I2cClose`。`I2cTransfer` 返回完成的消息条数，缺一段也算失败。读取多字节电流时先拼接原始位域并按有效位数扩展符号，再按标定值缩放。大容量或带比例的乘法用足够宽的中间变量，检查溢出后再写入 `int32_t`。

### 用已知输入验证换算

| [GaugeRead](../examples/fuelgauge_template/fuelgauge_template.c) 的输入 | 输出 | 容易出错的地方 |
| --- | --- | --- |
| `voltageMv = 3890` | `voltageUv = 3890000` | 仅在驱动边界做一次单位转换 |
| `dischargeMa = 240` | `currentUa = -240000` | 该虚拟器件放电为正，进入框架时需要反号 |
| `socPermille = 653` | `capacityPercent = 65` | [BatteryCapacityToPercent](../include/battery_units.h) 接受 100 或 1000 两种满量程，按最近整数取整 |
| `fullCapacityMah = 3000` | `fullCapacityUah = 3000000` | 示例取设计容量，芯片提供可信的学习容量时可按产品约定取值 |
| 3000 mAh 与 653 千分比 | `remainingCapacityUah = 1959000` | 按原始精度计算。用显示的 65% 回算会少 9000 uAh |
| `socPermille = 1001` | 清除容量和剩余容量有效位 | 独立有效的电压、电流和在位信息仍可保留 |

**无电池时的选择**　如果芯片能独立做在位检测，保留注册并只发布在位字段，插入时报告 `BATTERY_EVENT_PRESENT_CHANGED`。若设备完全断电，可利用独立 GPIO 或父设备通知恢复准备。若选择在初始化时直接退出，必须另有途径触发重新探测，空槽位本身无法感知物理插入。

**满充校准**　[标准策略](../src/battery_standard_policy.c) 使用时间窗口 `fullConfirmMs`。硬件终止路径会检查 DONE、FULL、实际终止电流、接近目标的电压和新鲜电量计样本。软件判满可配置 `fullVoltageUv` 和 `fullCurrentUa`，还依赖有效 power-good。观察模式不触发校准。控制模式下，使用电量计 SOC 且满足确认条件时才请求校准。回调成功后框架对齐本次发布的容量和可用的剩余容量。校准失败应如实返回错误。

## 移植充电器

### 先验证采样

将 [ExampleCharger](../examples/charger_template/charger_template.h) 中的虚拟寄存器替换为芯片和连接器状态。`ChargerProbe` 负责识别和检查限值，`ChargerRead` 同时填充三个输出。对控制权尚未确认的产品，可以只注册采样和健康判断。

| 输出 | 需要回答的问题 | 写入规则 |
| --- | --- | --- |
| `snapshot` | 上层看到什么 | 描述连接类型和当前充电状态。如已知输入上限，成对填入电流和电压 |
| `input.onlineKnown / online` | 能否确定外部输入可用 | 真正离线时为 true / false。检测失败时避免误报拔线 |
| `input.sink` | 本机是否处于受电方向 | OTG 向外供电时为 false |
| `input.capabilityKnown` | 当前输入预算能否确定 | 已确认允许取用的电压和电流后才置 true |
| `input.maxCurrentUa / voltageUv` | 输入侧允许使用多少 | 受板级上限、来源识别和协议协商约束，与电池侧电流分别表示 |
| `feedback.stage` | 充电芯片处于哪个阶段 | 映射为 `IDLE`、`PRECHARGE`、`ACTIVE` 或 `DONE` 并置 `BATTERY_FEEDBACK_STAGE` |
| `feedback.inputPowerNotGood` | 供电是否异常 | 确认异常时为 true。可测时置 `BATTERY_FEEDBACK_POWER_GOOD`，注意字段极性 |
| `feedback.fault` | 芯片是否报告故障 | 有可靠判断时置 `BATTERY_FEEDBACK_FAULT`。也可以使用 `isChargeHealthy` |
| `input.sampledAtMs / feedback.sampledAtMs` | 两份信息是否仍新鲜 | 本轮采集使用本轮时刻，旧信息保留旧时间 |

`feedback.validFields` 与 `snapshot.validMask` 独立。旧接口的 `feedback.valid = true` 且 `validFields = 0` 等价于三类反馈全部可信。新驱动建议按字段置位。寄存器有读清行为时，在 `read` 里保存本轮故障，`isChargeHealthy` 只读取这个结果。未实现钩子时不增加额外否决。钩子返回 false 会触发故障，返回 true 无法清掉已经报告的故障。

`inputType` 当前公共解析支持 `"usb"` 和 `"ac"`，缺省为 USB。虚拟充电器只实现 USB。SDP、CDP、DCP 属于运行时来源识别。固定 AC 适配器需要新驱动解析已验证的额定输入电压和电流、判断在线情况并填充 `BatteryInput`。现有 SC8960x 的 AC 实现可参考 [配置代码](../driver/charger/sc8960x-charger/sc8960x_config.c)。协议有 WIRELESS 枚举，接入无线输入还需补足相应配置解析与硬件识别。

### 选择控制接口

| 硬件能力 | 注册方式 | 执行确认 |
| --- | --- | --- |
| 只读 | 仅注册采样，或另注册不含写回调的 `BatteryChargerOps` | 观察模式允许计算计划，`appliedKnown` 为 false 时没有已确认的硬件结果 |
| 能编程限值 | 实现 `apply` | 回读实际使能、电池侧电流、输入电流、充电电压及声明支持且本轮请求的可选项 |
| 只能开关 | 实现 `setEnabled`，同时声明三项非零 `fixedLimits` | 读取真实开关状态并填写 `actualEnable`，数值回读字段为 0 |

对于开关型器件，下面的符号代表产品按器件最坏情况确认的常量。实际驱动提供 `AcmeSetEnabled`，原型为 `int32_t (void *context, bool enable, bool *actualEnable)`。这种方式不能同时提供 `apply` 或声明可编程限值。

```c
static const struct BatteryChargerOps g_switchOps = {
    .setEnabled = AcmeSetEnabled,
    .capabilities = {
        .fixedLimits = {
            .chargeCurrentUa = ACME_FIXED_CHARGE_UA,
            .inputCurrentUa = ACME_WORST_INPUT_UA,
            .chargeVoltageUv = ACME_FIXED_VOLTAGE_UV,
        },
    },
};
```

例如固定充电电流为 500 mA，当本轮只允许 300 mA 时，框架以 `BATTERY_REASON_LIMIT_UNSUPPORTED` 停充。选择开关型执行接口与选择充电策略是两个决定。`standard` 需要电池电压、电流、在位、输入能力和阶段等信息。温度和故障反馈从未提供时标准策略允许缺省，已使用后再丢失会影响启充。`hardware` 适用于硬件自主实施预充、终止和电池保护的产品，需要明确声明 `autonomousCharging` 并配置 `maxInputVoltageUv`。缺电量计时要按实际硬件能力评估策略。

### 可调充电器的写入与读回

1. 将 [ChargerProgram](../examples/charger_template/charger_template.c) 换成器件的寄存器操作。使能前重新检查必要的输入状态、控制权和芯片故障。保护系统供电路径，停充命令在输入丢失时也应可执行。
2. 校验目标能否由硬件表示。限值需要满足芯片的基值、步进、范围及特殊编码。示例采用从零开始的线性步进，真实芯片可能有分段表或偏移。请求低于最小档位时应拒绝或停充，避免向上取整突破上限。
3. 按芯片规定的顺序更新限值和使能位。避免回写读清位、自清命令及保留位。重复计划应能安全重放，虚拟寄存器赋值顺序不能用作实物上反复开关充电的时序依据。
4. 在 `ChargerApply` 中重新读取实际寄存器，解码到 `applied`。停充也要确认使能位已清除。传输 ACK 只能证明一次传输完成。若有多个控制点，例如芯片使能和 PMIC 开关，还要验证共同作用后的状态。
5. 仅声明能写入并读回的 `programmableLimits`。可选位有 `BATTERY_LIMIT_PRECHARGE_CURRENT`、`BATTERY_LIMIT_TERMINATION_CURRENT`、`BATTERY_LIMIT_RECHARGE_DROP`。回读的重充触发电压 `voltageUv - rechargeDropUv` 不得高于计划触发值。固定的硬件参数也要在板级验证。
6. 写入、读回或验证失败时返回错误。框架检查读回是否越限，尝试补发停充并锁定执行故障。在 [TestReadbackFailure](../examples/host/example_test.c) 中，首次停充写入被忽略，补发成功后 `appliedKnown = true`、`applied.enable = false`，同时 `applyError` 记录先前的错误。当前会话收到新鲜且明确离线的输入后解除锁定。无法确认停充时还需依赖芯片和板级独立保护。

`HDF_BATTERY_SET_CHARGE_LIMITS` 返回成功表示请求已提交。检查 [BatteryManagementStatus](../include/hdf_battery_management.h) 的 `requested`、`appliedKnown`、`applied`、`applyError` 才能判断执行结果。具体校验参见 [battery_expansion.c](../src/battery_expansion.c)。

## 调度与事件

驱动实现单次采样，管理器统一决定下一次何时执行。无需为普通属性轮询再创建独立线程。芯片看门狗、协议握手等有严格响应时限的任务仍按硬件要求处理。

### 选择采样策略

| `battery.samplingPolicy.policy` | 行为 |
| --- | --- |
| `"fixed"` | 默认使用 `defaultIntervalMs`，未指定时 2000 ms。字符串使用 `fixed` |
| `"adaptive"` | 随预充、常规充电、收尾、满充、放电、低电量及无电池状态调整周期。模板正常放电为 5000 ms |
| `"custom"` | 由产品注册 `BatterySamplingPolicyOps`。没有实现、求值失败或周期越界时回退到默认周期 |

下面的产品策略用有效容量判断是否需要缩短周期。它只计算时间，不能直接开启充电。三个内置选择共用异常重试、事件和保护时限。

```c
static int32_t ProductInterval(void *context, const struct BatterySamplingInput *input,
    struct BatterySamplingPlan *plan)
{
    const struct BatterySnapshot *s = input->snapshot;
    (void)context;
    plan->intervalMs = input->defaultIntervalMs;
    if ((s->validMask & BATTERY_CAPACITY) && s->capacityPercent <= 10 &&
        plan->intervalMs > 1000) {
        plan->intervalMs = 1000;
    }
    return HDF_SUCCESS;
}

static const struct BatterySamplingPolicyOps g_productSampling = {
    .name = "custom",
    .evaluate = ProductInterval,
};
```

在产品初始化时调用 `BatteryRegisterCustomSamplingPolicy(&g_productSampling, context)` 并检查返回值。退出时以相同参数调用 `BatteryUnregisterCustomSamplingPolicy`。只允许一组自定义实现。回调在 SAMPLE 锁内运行，不做 I/O、不保留输入指针、不回调管理器。`evaluate` 返回的是建议周期，常规周期当前范围为 100 至 8000 ms。框架会按数据有效期、满充确认、超时保护、准备和异常重试截止时间提前唤起。

首次准备可重试时示例从 1000 ms 开始，退避到最多 30000 ms。运行期间 I/O 错误从 500 ms 开始，最多 8000 ms。各槽位分别维护重试时间。参数说明见 [框架 README](../README.md) 和 [调度器实现](../src/battery_scheduler.c)。

### 从中断或通知触发采样

硬中断只记录必要的信息并安排工作。可睡眠的工作函数确认事件来源，释放芯片私有锁后，再以上述 `chip` 指针调用 `BatteryReportEvent`。同一角色可以按位组合事件。已有来源明确失效但无法分类时，可调用 `BatterySourceChanged(role, chip)`。

```c
/* Called in sleepable work after releasing the chip lock. */
static int32_t AcmeReportCable(void *chip, bool attached)
{
    uint32_t event = attached ? BATTERY_EVENT_INPUT_ATTACHED : BATTERY_EVENT_INPUT_DETACHED;
    return BatteryReportEvent(BATTERY_CHARGER, chip, event);
}
```

| `BATTERY_EVENT_` 事件 | 调度行为 |
| --- | --- |
| `INPUT_ATTACHED`、`INPUT_DETACHED`、`INPUT_CHANGED` | 尽快采样。接入默认 300 ms 后复查来源，拔出取消复查 |
| `PRESENT_CHANGED`、`CHARGE_FULL`、`FAULT`、`TEMPERATURE_ALARM` | 尽快安排重新采样。事件本身不替代读回和保护判断 |
| `CAPACITY_CHANGED`、`TEMPERATURE`、`CHARGE_CHANGED` | 默认合并 50 ms、去抖 100 ms、最多等待 500 ms |
| `DEVICE_READY`、`DEVICE_REMOVED`、`LIMIT_CHANGED`、`RESUME` 等 | 由框架管理，设备不能通过 `BatteryReportEvent` 直接发出 |

事件使采样提前，快照变化通知还受字段变化和阈值约束。两部分逻辑见 [battery_event.c](../src/battery_event.c)。无中断的器件可先依靠轮询。需要检测关机或睡眠期间的插拔时，还应检查唤醒源和事件丢失后的恢复。

## 上层如何识别缺失数据

设备槽位、物理电芯在位和某一字段可读是三个独立条件。诊断时可以按下面的顺序检查。

1. `BatteryGetDeviceCount(false)` 查看已注册数量，`BatteryGetDeviceCount(true)` 查看 READY 数量。`BatteryGetRelationship` 查看管理器期望的电池和设备 ID。
2. `BatteryGetDeviceInfo` 或 `BatteryGetDeviceById` 读取槽位状态与能力。`EMPTY` 表示无注册实例，`REGISTERED` 表示已注册但尚未产出有效样本，`SUSPENDED` 表示挂起。`OFFLINE` 和 `ERROR` 分别用于当前不可用和错误情形。
3. `BatteryGetDeviceSnapshot` 或服务 V6 快照可查看 `devices[]`，包括空槽位和过期状态。查询某个实际字段前检查 `validMask`，过期快照不能用来确认当前硬件状态。V2 至 V5 缺少槽位元数据，`UNKNOWN` 与 `EMPTY` 的语义不同。
4. 读取 `BATTERY_PRESENT` 有效位并结合 `present` 判断电芯在位。读取容量时另查 `BATTERY_CAPACITY`。单字段接口遇到不可用字段返回 `HDF_ERR_NOT_SUPPORT`，调用者还要处理超时和传输错误。

[HDF 电池数据适配器](../../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_data_adapter.cpp) 在 HDI 层处理兼容值。驱动保留真实有效位，无需在 HCS 增加 Mock 策略。

| 实际情况 | 当前 HDI HDF 路径 |
| --- | --- |
| 启动后持续取得两个 EMPTY、无有效字段的快照 | 等待 5 秒，再确认管理器不处于控制模式。满足条件且未被禁用时才使用默认数据 |
| 任一设备出现或有真实字段 | 退出默认数据路径。该适配器实例后续设备掉线不会回到启动 Mock |
| 已注册但初始化中、读失败、明确无电池或真实 0% | 保留硬件状态，缺失数据不触发启动 Mock |
| 只接电量计 | 从未见过充电器，电量计 READY、在位且容量、电压、电流、温度等必需项完整时，补充 UNKNOWN 状态和 NONE 插头类型 |
| 只接充电器 | 保留真实可读字段，缺失的容量和电池测量不由驱动虚构 |
| 连接断开或版本缺少槽位信息 | 不能据此判断两槽为空。断开会重置空槽等待计时 |

如果物理插入电池时两个外设都未注册，框架缺少发现插入的信号来源。产品应提供在位检测、正常注册的电量计或能触发探测的平台通知。仅改变上层默认显示值无法完成硬件发现。

## 验收和排错

### 可复现的主机验证

在 `drivers/hdf_core/framework/model/battery` 下执行。完整入口会先运行示例，再运行现有的管理、芯片和 HDI 测试，依赖完整源码树及仓库路径下的 `hc-gen`。

```sh
python3 examples/run.py --mode observe
python3 examples/run.py --mode control
python3 test/host/run.py
```

主机测试检查两种模式、部分采样、故障、确认停充、重新接入和清理路径。模拟时钟按 `next` 推进，不验证真实总线时序、实际功耗和中断并发。移植具体芯片后可在 [主机测试目录](../test/host) 中增加针对寄存器映射的测试，参考 [SC8960x 测试](../test/host/sc8960x_test.c) 和 [管理策略测试](../test/host/management_test.c)。

### 实板检查清单

- [ ] 最终 `.config`、镜像中的 HCB、模块名、`deviceMatchAttr`、总线地址、芯片修订号和档案 ID 一致。
- [ ] 空槽位、只加载一个角色、两种加载顺序、重复注册及初始化中途失败都能正确退出或恢复。
- [ ] 观察模式下核对芯片、PMIC 和平台侧的写记录。分别检查初始化、采样、休眠、唤醒和释放。
- [ ] 用仪表对比电压、充放电电流方向和量级。核对低电量、0%、满容量、温度、开路、短路和无电池的上报。
- [ ] 验证可用输入来源、未知来源、插拔抖动、供受电切换和降额。停充时系统供电路径仍稳定。
- [ ] 在具备独立保护的测试环境核对控制归属、限流步进、故障否决、写失败、读回不符、停充失败和恢复。确认真实温度保护及看门狗功能。
- [ ] 覆盖挂起前未完成的请求、长时间休眠、唤醒重采、总线恢复、连续充放电、满充确认及重充。记录时间戳、计划、读回和仪表值。
- [ ] 检查设备卸载与事件并发、服务重连、HDI 单次查询和回调一致性，确认没有残留工作或对已释放上下文的访问。

### 常见现象

| 现象 | 优先检查 |
| --- | --- |
| 找不到 `hc-gen` 或无法执行 | 检查工具构建产物、可执行权限或 `HC_GEN`。完整回归使用仓库工具路径 |
| 主机测试在 `LoadDevice` 断言失败 | 检查 HCS 包含顺序、`moduleName`、匹配字符串、`HDF_INIT` 入口和服务名 |
| 驱动已编译但设备数量为 0 | 检查产品节点是否加载、`device->property`、`enableSampling`、探测结果和注册返回值 |
| 注册返回 `HDF_ERR_DEVICE_BUSY` | 检查相同角色是否已有原生 HDF 驱动或 PSY 来源 |
| 注册或绑定提示身份错误 | 区分参数错误与关系冲突，检查 `role`、非零 ID、交叉引用和已有槽位 |
| 一直处于 REGISTERED | 同步驱动检查 `BatteryDeviceReady`，延迟驱动检查 `prepare` 的返回值、依赖及下次重试时间 |
| 某个字段缺失 | 检查角色字段掩码、单位、合法范围和协议版本。剩余容量依赖满容量，输入限值由一对字段组成 |
| USB 已连接但没有启充计划 | 检查 `requested.reason`、受电方向、输入预算、新鲜度、在位、电压、电流、阶段和故障 |
| `plan=1` 仍无执行确认 | 先检查观察模式，再查可写回调、后端上下文、`applyError` 和是否已进入执行故障锁定 |
| 已报告 DONE 却未校准 | 检查估算模式、实际终止电流、目标电压、有效容量、连续确认时间及校准回调 |
| 休眠唤醒后数据短暂不可用 | 检查 `resume` 重试、首轮采样和过期状态。不要用旧时间戳的数据填充新快照 |
