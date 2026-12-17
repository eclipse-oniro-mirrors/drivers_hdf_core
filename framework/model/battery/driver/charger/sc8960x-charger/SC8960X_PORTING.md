# SC8960x HDF 独立移植说明（UNISOC P7885）

> 本文包含早期独立服务的移植范围记录。当前已增加 Linux psy、周期喂狗和 HDF charger 采样接入；当前注册、快照、HCS 配置和验证方式见 [SC8960X_FRAMEWORK_SAMPLING.md](SC8960X_FRAMEWORK_SAMPLING.md)，功能审查见 [SC8960X_HDF_REVIEW.md](SC8960X_HDF_REVIEW.md)。下文“暂未移植”和“后续需要”中的旧描述不能代替当前代码状态。

## 移植范围

该驱动保留自己的 HDF 外设服务，并通过 `BatteryRegister(BATTERY_CHARGER, ...)` 接入电池框架。仓库里的 BQ25890 代码只是 RK3588 移植的 HDF I2C 写法参考，没有复用其芯片配置或板级假设。

Linux 参考驱动为 `patchfile/drivers/power/supply/sc8960x-charger.c`。当前 P7885 overlay 包含 `revodts/revo_cfg/fast_charge-sc8960x.dtsi`，其中 charger 位于 I2C6、7 位地址 `0x6b`。原驱动还借用 UMP962x PMIC 的 regmap：syscon 的 `reg[1]` 是 charger-detect，`reg[2]` 是 charger-disable；P7885 UMP9620 DTS 中对应 `0x23a0` 和 `0x2398`，disable mask 为 bit 0。HDF 驱动也借用该 regmap，不负责创建或销毁它。

## 已移植

- SC8960x 寄存器读和掩码更新，通过 HDF I2C manager 访问，并由 OSAL mutex 串行化。
- REG0B 芯片寄存器读取；写模式可配置 ID mask/value，在任何寄存器写入前核对芯片 ID。
- 查找 P7885 UMP962x syscon 并借用 PMIC regmap，读取 charger-detect、控制 PMIC 侧充电使能。
- 状态/故障/DPM 原始寄存器读取，IINLIM、ICHG、VREG、VINDPM、OVP selector、终止电流读写，充电开关、HIZ power-path 控制和 watchdog reset 位操作。
- 可选硬件初始化：停止充电、关闭 OTG 和 watchdog timer、配置限值、关闭 BATFET reset 和自动 DPDM、按 HCS 设置 NTC。初始化后保持充电关闭，不执行芯片复位。
- HDF Bind/Init/Release、服务命令分发、参数校验和错误清理。
- 提供 P7885 opt-in HCS 示例。`initializeHardware=0` 是默认值，启动只读取芯片寄存器和 PMIC regmap，不改硬件配置。

在 `DRIVERS_HDF_BATTERY` 菜单下按需开启 `DRIVERS_HDF_BATTERY_SC8960X` 和 `DRIVERS_HDF_BATTERY_SC8960X_VBUS`。

## 暂未移植

- Linux `power_supply` 属性和回调、`sc27xx-fgu` 电池存在检测及电池信息读取。
- extcon、Type-C、PD、BC1.2、充电器类型/协商电流、无线充电和 charger-manager 命令。
- regulator OTG、OTG GPIO、GPIO IRQ、唤醒 alarm、PM suspend/resume、sysfs 寄存器 dump 和 Linux workqueue。
- watchdog 自动启用/周期喂狗和电流渐进调整。目前只提供 watchdog reset 位操作，初始化会关闭 watchdog timer。
- HDF charger role 注册、manager 轮询/事件、兼容 `power_supply` 和标准 HDI 命令。

REG09 连读两次，分别返回可能清除锁存状态的首次读取和当前故障读取。状态和充电状态寄存器以原始值返回；`chargeEnabled` 是 IC CHG 位与 PMIC disable 位的组合，不是实测充电状态，也不推断电池存在或充电器类型。

## 编译和配置

充电驱动需要 `DRIVERS_HDF=y`、`DRIVERS_HDF_BATTERY=y`、`DRIVERS_HDF_PLATFORM_I2C=y`、对应的平台 I2C manager、`I2C=y`、`REGMAP=y`、`OF=y`、`POWER_SUPPLY=y` 及 `DRIVERS_HDF_BATTERY_SC8960X=y`。

示例是 `sc8960x_example.hcs`，没有加入产品 HCS。启用前必须停用 Linux `sc8960x_charger`，避免 HDF 与 Linux 同时访问 I2C6/`0x6b`；同时保留 UMP962x PMIC driver，使 PMIC regmap 可用。HCS 的电池电压和终止电流参考当前 P7885 overlay，写模式前仍须核实完整的板级限值和芯片料号。

默认 `initializeHardware=0` 只做发现。写模式需将其改为 `1`，并根据确切 SC8960x 型号的数据手册填写非零 `idMask`/匹配的 `idValue`。示例 ID mask 为 0，因此不会允许任何写命令。

## HDF 服务命令

服务名为 `hdf_sc8960x`。请求以 uint32 版本号 `1` 开头；有回复的命令也以版本号 `1` 开头。

| 命令 | 版本号之后的请求 | 版本号之后的回复 |
| --- | --- | --- |
| `SC8960X_READ_REGISTER` (1) | uint32 寄存器号 0..14 | uint32 原始寄存器字节 |
| `SC8960X_GET_STATE` (2) | 无 | status、首次 fault、当前 fault、DPM、ID、充电使能、power-path 使能、PMIC charger-disabled、PMIC detection（均为 uint32） |
| `SC8960X_GET_LIMITS` (3) | 无 | 充电电流 uA、输入电流 uA、充电电压 uV、VINDPM uV、终止电流 uA、OVP selector（均为 uint32） |
| `SC8960X_SET_LIMITS` (4) | 上述 6 个限值字段 | 无 |
| `SC8960X_SET_CHARGING` (5) | uint32 0/1 | 无 |
| `SC8960X_SET_POWER_PATH` (6) | uint32 0/1 | 无 |
| `SC8960X_FEED_WATCHDOG` (7) | 无 | 无 |

没有任意寄存器写命令。只读初始化时写操作返回 `HDF_ERR_NOT_SUPPORT`。`SET_LIMITS` 会先停止充电，调用者检查限值后需要显式重新开启充电。运行时电流、电压、OVP 和终止电流不能超过 HCS 配置上限。多寄存器更新失败时，已写入的前序寄存器不会事务回滚；驱动会尽力停止充电并关闭后续写入，重新初始化成功后才恢复写操作。

## 换算与注意事项

Linux 源码在 VREG 边界处把 `4440` 转成 `0x2e`，但 REG04 只有 5 位；在 3500..3855mV 范围也可能出现低于 3856mV 的无符号减法。本移植拒绝超出配置范围的 VREG，并按 32mV 步进向下取整。IINLIM、ICHG、VINDPM 分别按 100mA、60mA、100mV 步进向下取整；例如配置 1A ICHG 实际写入 960mA，配置 4.34V VINDPM 实际写入 4.3V。终止电流保留源代码在大于等于 480mA 时写 code 8 的特殊处理，但 HCS 请求范围限制在 60..480mA。换算和特殊边界都需要对照确切 SC8960x datasheet 并真机寄存器读回确认。初始化不做芯片 reset。

## 后续需要

- 确认 SC8960x 完整料号、REG0B PN/revision 位以及可用的 `idMask`/`idValue`。
- 真机确认 P7885 的 I2C6/`0x6b` 走线、UMP962x syscon parent/regmap、disable 极性与 bit mask。
- 核实产品允许的充电电流、电压、终止电流、VINDPM、OVP 和 NTC 策略；当前示例值不能替代硬件验证。
- 确认 HDF I2C manager 能打开 bus 6，且 UMP962x PMIC driver 在 HDF SC8960x Init 前已提供 regmap。
- 停用 Linux charger 后在真机验证寄存器读写、PMIC disable 极性、插拔、过压/过热故障和 watchdog 行为。
- 电池框架接口稳定后，再补 battery role 注册、状态采样/事件、充电策略和 HDI 对接；当前没有自动采样。

本次没有启用产品 HCS、停用 Linux charger 或执行 P7885 真机测试。
