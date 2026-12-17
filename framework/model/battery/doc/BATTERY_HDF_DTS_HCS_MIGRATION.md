# Wukong100 HDF 电池驱动设备树依赖与 HCS 迁移评估

设备树基线核对日期为 2026-12-08。范围是 Wukong100 的 SC8960x 充电驱动、UMP9620 电量计、HDF 充电管理及相关 Linux 适配。SC8960x 编译时配置启用 `managedCharging`，板级 HCS 的 `charger.chargePolicy` 启用控制模式，由 HDF 计算并下发充电计划。合并后的设备树中，原 Linux `fgu@800` 和 `charger-manager` 节点均为 `disabled`。 [产品 HCS](../../../../../vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs) · [P7885 板级设备树补丁](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch)

## 当前依赖与迁移评估

| 当前依赖 | 代码实际使用 | HCS 迁移评估与状态 |
| --- | --- | --- |
| SC8960x 芯片地址与 I²C 总线 | HCS 的 `charger` 节点配置 `i2cBus = 6` 和 `i2cAddress = 0x6b`。`Sc8960xOpen()` 通过 HDF I²C 接口访问芯片。Linux 适配层用已注册的 `i2c_adapter.nr` 作为 HDF 总线号，Wukong100 的 `i2c6` alias 指向 `/soc/ap-ahb/i2c@22a0000`。 | **寻址和芯片 ID 由 HCS 提供。** I²C 控制器的注册和编号仍由 Linux 设备树及 I²C 子系统提供。旧 `charger@6b` 目前还承担 OTG VBUS 的 Linux 绑定。 [SC8960x core](driver/charger/sc8960x-charger/sc8960x_core.c) · [Linux I²C 适配](../../../adapter/khdf/linux/platform/i2c/i2c_adapter.c) |
| SC8960x 的 PMIC 充电寄存器 | `sc8960x_platform_config.h` 提供充电检测偏移 `0x23a0`、充电禁止偏移 `0x2398` 和禁止位掩码 `0x1`。两个偏移均配置为零时，适配层仍支持从 syscon 的 `reg[1]` 和 `reg[2]` 获取。 | **Wukong100 的偏移由头文件提供。** Linux 适配层校验对齐、重复偏移和 regmap 报告的地址范围。 [平台配置](adapter/linux/sc8960x_platform_config.h) · [PMIC 适配](adapter/linux/sc8960x_pmic.c) |
| SC8960x 的 PMIC syscon 与 regmap | 头文件中的 `pmicSysconPath` 指定 `/soc/aon/spi@400000/pmic@0/syscon@2000`。适配层校验节点可用且兼容 `sprd,ump962x-syscon`，再从已绑定的父 PMIC 获取 regmap。空路径按唯一 `compatible` 节点查找。 | **实例路径由头文件提供。** 当前实现仍依赖 DTS 节点、Linux PMIC 驱动和它注册的 regmap。 [PMIC 适配](adapter/linux/sc8960x_pmic.c) |
| UMP9620 FGU 节点与父 PMIC | `Ump9620FguGetResources()` 全局匹配唯一的 `sprd,ump9620-fgu` 节点，要求 `status = "disabled"`，并验证 `reg` 等于驱动使用的 `0x800`。它沿父节点找到 `sprd,ump9620` 的 Linux SPI 设备和 regmap。 | **仍依赖旧 FGU 节点。** 如果要减少板级假设，可以先把资源实例的选择交给 HCS 和 Linux 适配层，再重做 GPIO 与 NVMEM 的绑定。现阶段应保留禁用的 `fgu@800` 节点，这也阻止原 Linux FGU 与 HDF 同时接管。 [FGU 平台适配](adapter/linux/ump9620_fgu_platform.c) |
| UMP9620 电池在位 GPIO | `fwnode_gpiod_get_index()` 从 `fgu@800` 取得 `bat-detect-gpio`，板上是 `pmic_eic` 第 3 路，高电平有效。驱动通过 GPIO descriptor 读取电池在位状态。 | **仍由 DTS 绑定。** 如需迁移资源选择，平台层需解析控制器、引脚和极性。PMIC EIC 和 GPIO descriptor 的注册与生命周期继续由平台提供。 [FGU GPIO 获取](adapter/linux/ump9620_fgu_platform.c) · [FGU DTS](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L4988) |
| UMP9620 eFuse 校准 | `of_nvmem_cell_get()` 从 FGU 节点的 `nvmem-cells` 和 `nvmem-cell-names` 查找 `fgu_calib`，再由 `nvmem_cell_read()` 读取该芯片实烧的校准值。 | **仍由 DTS 和 NVMEM 提供。** 可重做校准单元的资源绑定，运行时仍应读取每颗 PMIC 的 eFuse。板级采样电阻在 `ump9620_config.h`。 [FGU 校准读取](adapter/linux/ump9620_fgu_platform.c) · [eFuse 节点](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L4443) |
| 开机 OCV 校准的关机时长 | `ump9620_config.h` 配置 `bootCalibMinOffSeconds = 900` 和 OCV 区间。上次关机时间来自 `/chosen/bootargs` 的 `charge.shutdown_rtc_time`，当前时间来自 Linux RTC。 | **阈值由 FGU 头文件提供。** 上次关机时间属于每次启动的数据，继续由启动链和平台提供。 [关机时长计算](adapter/linux/ump9620_fgu_platform.c) · [产品 HCS](../../../../../vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs) |
| Type-C extcon | 头文件中的 `SC8960X_TYPEC_PATH` 指向 `/soc/aon/spi@400000/pmic@0/typec@380`。Linux 适配层按路径取得 extcon，订阅插拔并读出 sink 状态，触发 HDF 采样。读不到 sink 状态时，快照在线判断回退到 SC8960x 芯片状态。 | **提供者路径由头文件提供。** Type-C 节点、IRQ 和实际的 extcon 状态继续由 Linux 提供。 [Type-C 适配](adapter/linux/sc8960x_typec.c) · [快照在线判断](driver/charger/sc8960x-charger/sc8960x_hdf.c) |
| USB PHY 与 BC1.2 | `SC8960X_USB_PHY_PATH` 指向 `/soc/ssphy@25310000`。适配层读取 Linux PHY 的 SDP、CDP、DCP 分类和电流能力，`ScInputLimit()` 据此选择限流并受 HCS 中的 `inputCurrentUa` 约束。 | **提供者路径由 Linux 私有头文件指定。** USB PHY 未配置或来源未识别时，输入电流上限取 500 mA 与板级上限中的较小值。明确配置为 5 V AC 时跳过 USB 探测。 [USB 分类读取](adapter/linux/sc8960x_typec.c) · [输入限流](driver/charger/sc8960x-charger/sc8960x_hdf.c) |
| 电池档案与充电策略 | HCS 的 `battery` 提供容量、内阻、OCV 曲线及 `estimatorPolicy`，`charger` 提供 `chargePolicy`、输入类型、充电电压和电流限值。FGU 的采样电阻与固定温度由驱动头文件提供，终止电流来自产品 HCS 的充电策略。 | **电池档案、充电限值和管理策略由产品 HCS 提供。** 旧 FGU 的 `io-channels`、IRQ、旧 SC8960x 的 `irq-gpio` 及原 Linux 充电策略属性，按各自的 Linux 消费者核对后可清理。旧 JEITA 规则若要接入 HDF，需要相应策略逻辑和有效温度输入。 [HCS 解析](config/battery_config_parser.c) · [FGU 采样](driver/fuelgauge/ump9620_fgu_hdf.c) · [原 Linux 策略配置](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L1469) |
| OTG VBUS regulator | `sc8960x_vbus_regulator.c` 作为 Linux I²C 驱动匹配 `charger@6b` 的 `sc,sc8960x_chg`，取得该节点的 `otg-enable-gpio`，并为 `vddvbus:otg-vbus` 注册 5 V regulator。启停只切换 AP GPIO 42。 | **当前仍走专用 provider。** 这路电源依赖属于 Linux USB／PD。可替换其注册方式，现有 `vbus-supply` 引用仍需解析到有效 provider。各方案见下节。 [VBUS 驱动](adapter/linux/sc8960x_vbus_regulator.c) · [板级 VBUS 节点](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L709) |

`CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE` 在产品内核配置中启用，Wukong100 的 HCS 只声明原生 HDF FGU 和 charger 作为采样源。`battery_psy_source.c` 是按 HCS 名称获取 Linux `power_supply` 的可选路径。SC8960x 的 `power_supply` 导出由 `managedCharging = false` 启用，Wukong100 的头文件选择了 `managedCharging = true`。 [产品设备节点](../../../../../vendor/revoview/wukong100/hdf_config/khdf/device_info/device_info.hcs) · [PSY 导入](adapter/linux/battery_psy_source.c) · [SC8960x 初始注册](driver/charger/sc8960x-charger/sc8960x_hdf.c)

## OTG VBUS 的替代方案

当前 I²C 绑定节点是 `/soc/ap-ahb/i2c@22a0000/charger@6b`，regulator 节点是其下的 `otg-vbus`。合并后的 DTB 中，PMIC PD、USB2 和 USB3 的 `vbus-supply` 都指向这个 regulator。PMIC PD 在 probe 时获取 VBUS。引用存在但 provider 尚未注册时，Linux regulator core 会返回 `-EPROBE_DEFER`。当前 DWC3 驱动在 probe 取不到 VBUS 时会清空句柄并继续，因此 provider 的注册时序也会影响切换结果。 [PD 和 USB 的 DTS 引用](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L772) · [Linux regulator 查找](../../../../../kernel/linux/linux-6.6/drivers/regulator/core.c#L2018) · [DWC3 probe](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L1117601) · [PD probe](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L1127667)

| 方案 | 改动和适用条件 | 当前状态 |
| --- | --- | --- |
| 复用 Linux `regulator-fixed` | 把 `vddvbus` 移到独立板级节点，用现有 GPIO 42、5 V 和 `enable-active-high` 描述它。消费者的 `vbus-supply` 继续引用同一标签，I²C6 控制器继续启用，HDF 充电驱动继续按 HCS 配置访问 `0x6b`。产品已启用 `CONFIG_REGULATOR_FIXED_VOLTAGE=y`，切换时可退出专用 VBUS 驱动，并同步调整板级配置检查。 | **备选，已验证设备树。** 临时 DTBO 移除旧 `charger@6b` 后完成了编译和合并，三个 VBUS 引用都解析到新节点。当前产品源码和构建产物仍使用专用 provider。 [固定电源绑定](../../../../../kernel/linux/linux-6.6/Documentation/devicetree/bindings/regulator/fixed-regulator.yaml) · [产品 defconfig](../../../../../device/board/revoview/wukong100/kernel/wukong100_defconfig) · [板级配置检查](../../../../../device/board/revoview/wukong100/kernel/check_battery_config.sh) |
| 保留节点并将现有 provider 归到 Linux 适配层 | 保留当前 DTS 绑定和 Linux I²C probe，把专用 GPIO regulator 的代码归到板级适配。USB 电源的注册由 Linux 设备生命周期决定。 | **已采用。** 专用 provider 由 `adapter/linux/` 提供。 [当前实现](adapter/linux/sc8960x_vbus_regulator.c) |
| 保留节点并由 HDF 的 Linux 适配层注册 regulator | 复用现有 `otg-vbus` 节点作为 Linux provider 的绑定目标，合并当前独立 I²C driver 的职责。USB／PD 能否取得供电句柄会依赖 HDF 侧的注册时序和生命周期。 | **备选。** 需要验证冷启动、注册失败和卸载时的行为。 [Linux regulator 查找](../../../../../kernel/linux/linux-6.6/drivers/regulator/core.c#L2018) |
| 由 PD 驱动直接控制 GPIO | 需要修改 Linux USB／PD 代码，并明确 PD、USB2、USB3 对同一路 VBUS 的控制权及开关顺序。 | **备选。** 对这块板的改动范围大于复用 Linux regulator。 [板级供电引用](../../../../../kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch#L4279) |

## 跨平台边界

HCS 提供电池档案和设备实例参数。Wukong100 的充电策略由产品 HCS 提供，FGU 校准保存在驱动私有头文件，SC8960x 的 Linux 资源参数保存在 [平台私有头文件](adapter/linux/sc8960x_platform_config.h)。共享的 PMIC regmap、GPIO、eFuse、extcon、USB PHY 和 regulator 由各平台提供，再通过适配接口交给电池驱动。SC8960x 配置中的 DT 路径属于 Linux 后端参数，将来可由其他平台提供同等资源。 `Ump9620FguPlatform*` 已经隔离设备树与寄存器访问。FGU 公共代码通过平台接口调用 64 位除法和限频日志，寄存器位定义保留在 FGU 驱动内。 [HDF 开发规范](../../../../../docs/en/contribute/OpenHarmony-hdf-coding-guide.md) · [FGU 平台接口](include/ump9620_fgu_platform.h) · [FGU 驱动](driver/fuelgauge/ump9620_fgu_hdf.c)

## 验证范围

- 已核对当前工作区源码、产品 HCS、已生成的 HCB，以及现有 Wukong100 基础 DTB 与板级 DTBO 的合并结果。
- SC8960x PMIC 偏移迁移此前通过了 HCS 解析、模拟 regmap 的新旧配置切换、ARM64 相关源文件编译及电池管理主机测试。 [SC8960x 主机测试](test/host/run_sc8960x.py) · [电池管理主机测试](test/host/run_management.py)
- `regulator-fixed` 验证覆盖临时 DTBO 编译、合并、5 V 和 GPIO 极性以及三个消费者的 phandle。冷启动时的 provider 注册、OTG 供电和 DP 显示仍需上板验证。
