# SC8960x HDF 充电器移植说明

SC8960x 通过 [HDF 入口](sc8960x_hdf.c) 注册 `BATTERY_CHARGER`，使用 [芯片核心](sc8960x_core.c) 串行访问 I²C 寄存器。电池管理器读取统一采样结果，HDI 通过 `hdf_battery` 获取快照。`hdf_sc8960x` 是独立的芯片诊断服务。

## 编译与资源

1. 启用 `CONFIG_DRIVERS_HDF_BATTERY`、`CONFIG_DRIVERS_HDF_PLATFORM_I2C` 和 `CONFIG_DRIVERS_HDF_BATTERY_SC8960X`，检查 I2C、REGMAP、OF、POWER_SUPPLY 依赖及平台 I²C 控制器的加载顺序。
2. 在产品 HCS 配置 `HDF_CHARGER_SC8960X`，让 `deviceMatchAttr` 与 `charger.match_attr` 匹配。为设备分配唯一非零 ID，设置 `role = 1`，并从电池档案用 `chargerRef` 引用它。见 [移植指南](../../../doc/BATTERY_DRIVER_PORTING_GUIDE.md)。
3. Wukong100 使用 I²C6 和七位地址 `0x6b`。在 [芯片配置](sc8960x_config.h) 与 HCS 中核对 ID 掩码和匹配值。在 [平台配置](../../../adapter/linux/sc8960x_platform_config.h) 核对 PMIC syscon、寄存器偏移、充电禁止位极性及 Type-C、USB PHY 资源。
4. 停用 Linux 原生 SC8960x 驱动，保留父 PMIC 及 regmap。若 USB 控制器依赖芯片节点提供的 `otg-vbus`，可启用 `CONFIG_DRIVERS_HDF_BATTERY_SC8960X_VBUS`。参见 [设备树配置](../../../doc/BATTERY_HDF_DTS_HCS_MIGRATION.md)。

## 控制归属

- `managedCharging = true` 时由 HDF 策略管理。先以 `mode = 0` 观察，检查输入方向、状态和量测。确认电池档案、板级限值和独立保护后再评估控制模式。托管模式下诊断服务拒绝命令 4 至 7。
- `managedCharging = false` 时由 Linux 充电管理器经兼容的 `power_supply` 控制。核对 `initializeHardware` 设置并保证只有一个写入方。
- 写入前检查芯片身份。使能时回读充电芯片和 PMIC 开关，停充保留系统供电路径。平台负责看门狗调度和休眠恢复。

## 采样与诊断

USB 输入类型由平台识别，限流同时受输入源与板级上限约束。区分 Type-C 接入、VBUS 有效和芯片实际充电阶段。CDP 带载出现 VINDPM 且充电停滞时，驱动可将本次连接的上限降低到 500 mA。降额后仍丢失 VBUS 时抑制充电，确认拔线后重新识别。

普通采样读取 REG00、REG01、REG08、REG0A 和 PMIC 状态。健康回调使用本轮 REG0A 的输入过压位。诊断读取 REG09 会消耗故障锁存，避免在周期采样中反复调用 `GET_STATE`。`chargeEnabled` 反映使能开关，实际充电阶段和净电池电流应分别核对。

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

## 限值和验证

托管计划的 IINLIM、ICHG、VREG 和 VINDPM 分别按 100 mA、60 mA、32 mV 和 100 mV 步进量化。请求低于硬件可编程范围时应停充。输入电流还需供给系统负载，电池净电流可能与充电电流设定值不同。

在电池模块目录运行 `python3 test/host/run.py --module scapi --module charger`。测试覆盖硬件识别、寄存器量化、单次采样、输入异常、写入失败、执行读回和休眠。兼容接口的特殊编码见 [测试说明](../../../test/README.md)。实板需按具体料号验证输入和充电限值、故障响应、看门狗及温度保护。
