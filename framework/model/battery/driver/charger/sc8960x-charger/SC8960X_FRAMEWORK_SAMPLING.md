# SC8960x 接入 HDF 注册与采样体系

## 本次接入范围

当 `CONFIG_DRIVERS_HDF_BATTERY=y`、`CONFIG_DRIVERS_HDF_BATTERY_SC8960X=y` 时，SC8960x 在已有 HDF 独立服务和 Linux power_supply 兼容接口之外，注册为 `BATTERY_CHARGER` 采样提供者。

```text
SC8960x 已打开的同一个 chip 实例
    → BatteryRegister(BATTERY_CHARGER, read, context)
        → BatteryDeviceManager 保存 charger slot
            → BatteryManager 周期调用 read
                → 合并 gauge 与 charger 数据
                    → 更新 BatterySnapshot
                        → HDF 服务发变化事件，HDI 获取新快照
```

默认采样周期为 2000 ms，可通过 `samplingPolicy.defaultIntervalMs` 调整。初始化完成后通知框架开始采样，Type-C 事件可提前唤起。每次计划变化时直接设置有线输入限流，调节速度不再依赖采样次数。

在 `managedCharging = false` 的兼容模式中，charger-manager 仍通过已有 `sc8960x_charger` power_supply 控制芯片。

SC8960x 充电器服务和 VBUS regulator 均依赖 `CONFIG_DRIVERS_HDF_BATTERY`，开启框架后可分别选择。SC8960x 的 Linux psy 兼容接口本身需要 `POWER_SUPPLY=y`。

## 与设计图各模块的对应

| 设计图模块 | 职责 | 本次处理 |
| --- | --- | --- |
| DeviceDriver / Charger Driver | 提供芯片能力、寄存器访问和设备样本 | 在 SC8960x 已有实例上增加 read 回调 |
| DeviceManager | 驱动注册、查找、注销及在途访问同步 | 使用已有 BATTERY_CHARGER slot，拒绝重复 owner |
| BatteryDeviceManager / DeviceDispatcher / DeviceList | 按设备类型定位目标、维护设备目录与关系 | 复用现有固定角色定位；未扩展多实例目录和关系路由 |
| BatteryDriverService / SnapshotBatteryData | 管理采样结果、合并数据、提供服务快照 | 复用已有 manager/service，charger 只提供 STATUS/PLUG |
| EventDispatcher / EventObserver | 分发状态变化、通知上层更新数据 | 复用已有快照比较与 HDF changed 事件 |
| SC8960x 配置 | 读取芯片地址、ID、限值和采样开关 | 产品 HCS 提供实例参数，`sc8960x_config.h` 提供芯片私有设置 |
| BatteryExpansion / BindRelationship / 联动事件函数 | 绑定电池相关设备，处理跨设备策略和动作 | 本次不新增联动策略；尚未实现图中完整的关系系统 |
| BatteryPsyAdapter | Linux power_supply 与驱动之间的兼容 | 保留 sc8960x_psy；新的框架采样不回读 CM 或 psy |
| BatteryHDI Impl / Provider / Backend | 数据传输、缓存、转换与更新通知 | 使用已有快照协议和事件，无新增标准 HDI 命令 |
| Application / BatteryService / API | 读取电池信息及接收上层通知 | 不修改应用 API |

图中的上层目录/关系分发与底层驱动注册可以逻辑分层；当前代码使用固定 gauge/charger slot，不能把本次 slot 注册等同于已经完成整张图。

## 数据来源与状态含义

`Sc8960xReadChargeState()` 在同一芯片互斥锁下读取 REG00、REG01、REG08、REG0A 及 PMIC 充电禁止状态。它不写硬件、不读取 REG09，不消费诊断故障锁存。

| 数据 | 来源 |
| --- | --- |
| 充电阶段 | REG08 CHRG_STAT[4:3]，0=idle、1=precharge、2=fast charge、3=charge done |
| 输入存在 | REG0A VBUS_GD[7] |
| 输入电源有效 | REG08 PG_STAT[2] |
| 充电使能 | REG01 CHG_CONFIG[4] 且 PMIC 没有禁止充电 |
| 输入通路使能 | REG00 EN_HIZ[7] 为 0 |
| 芯片 OTG 模式 | REG01 OTG_CONFIG[5] |

快照映射：

- 无输入或芯片正在 OTG 输出：DISCHARGING、PLUG_NONE。
- 输入存在且 HIZ=1 或充电被禁止时，返回 NOT_CHARGING 并保留已配置的插入类型。
- 输入和充电通路已启用时，precharge 和 fast charge 都映射为 CHARGING。输入电压调节期间，实测 PG=0 时芯片仍可报告 fast charge。
- 输入在位、通路和充电使能有效时，charge done 且 PG=1 映射为 FULL。Wukong100 实测 charge done 时 PG 可以为 0。此时要求 VINDPM、IINDPM 和 ACOV 均未触发，方可上报 FULL。idle 映射为 NOT_CHARGING。软件满充要求 PG=1。

该状态是充电芯片的硬件阶段与使能条件组合，不表示电池净电流必然为正；实际净电流由 gauge 提供。FULL 表示芯片 charge-done，不包含 CM 的软件满充延时、强制满充和重充策略。

当前采样不输出虚构的温度、健康、电量或电压字段，gauge 继续提供这些数据。输入/充电寄存器的位定义需要在确切料号上读回确认。独立 GPIO VBUS 的 source/sink 角色不等于芯片 OTG 位，完整 Type-C 角色判断留给后续输入源适配。

## 产品配置

Wukong100 的 `charger` 节点提供 I²C 总线和地址、芯片 ID、充电电压、电流限值、`enableSampling`、`inputType` 及 `chargePolicy`。PMIC 寄存器与路径、Type-C 和 USB PHY 参数定义在 [Linux 平台配置](../../../adapter/linux/sc8960x_platform_config.h)。

产品 HCS 通过 `device_info.hcs` 将 `hdf_sc8960x` 服务绑定到 `charger`。采样关闭时，服务保留诊断功能，周期采样跳过芯片读取，充电管理也不会通过该设备执行计划。

## 注册和释放顺序

初始化读取设备配置并打开芯片，随后注册 charger slot 并初始化硬件。根据 `managedCharging` 选择 HDF 托管或 Linux psy 兼容路径，完成后请求采样。

占用 charger slot 的检查发生在硬件写入之前，避免第二个实例初始化时改动正在工作的充电器。失败实例也不会注销已存在实例的 psy。

释放顺序：注销 charger slot 并等待在途采样结束 → 注销本实例的 psy → 关闭 chip → 释放驱动上下文。这样周期 worker 不会访问已释放的芯片。

charger 采样失败时，框架保留有效的 gauge 字段并清除本轮缺失的 charger 字段。charger 恢复后，下一轮采样重新发布其有效字段。

## 系统挂起和恢复

Wukong100 挂起前暂停采样和周期喂狗，保留充电使能和供电通路。驱动保存并清零原厂驱动使用的 `REG05[5:4]` 看门狗字段。挂起回调失败时，框架记录错误并继续系统挂起。唤醒时恢复已保存的字段并重新排队喂狗，恢复失败会在采样时重试。托管模式在取得新样本后重新生成充电计划。

## 验证

```sh
python3 drivers/hdf_core/framework/model/battery/test/host/run_sc8960x.py
```

主机测试编译实际 core、HDF 适配、设备管理、采样管理、HDF 服务和 HCS 解析器，模拟 I2C、PMIC、Linux psy 注册与工作队列。覆盖：

- 有无 Type-C extcon 的两种构建，以及框架采样、观察、托管控制和 Linux 兼容路径。
- gauge/charger 合并、服务快照编解码、变化事件和样本过期。
- 未插入、预充、快充阶段、charge done、idle、PG 无效、HIZ、PMIC 禁止、芯片 OTG。
- 采样没有寄存器写入，也不会读/清 REG09。
- I2C/PMIC 读取失败和恢复、重复 slot 竞争、psy 注册失败、注销后的资源清理。

测试使用模拟调度和外设，不等价于完整内核构建或板上测试。USB/PD/CM 行为仍应在产品镜像验证。

## 上板检查

1. 构建产品镜像并重新生成 HCS，确认 `hdf_battery`、SC8960x 和唯一的 gauge 提供者成功加载。
2. 使用已有 HDF 电池快照客户端观察 STATUS/PLUG 有效位；保持 BAT 接法，拔出/插入 USB，等待一次采样周期及调度延迟。
3. 无输入时应为 DISCHARGING/NONE；有输入时插入类型为 USB，状态按硬件阶段变化。以 gauge 的电流正负辅助判断净充放电。
4. 对照 REG08、REG0A、PMIC 状态确认实际位值。已有诊断 dump 本身会读取故障寄存器，检查采样是否消费锁存时不要混入额外 dump。
5. 确认 CM 仍正常设置电流/电压，新增采样不改变配置。HDI 是否使用 HDF 后端由原产品选择决定，本次不切换后端。
