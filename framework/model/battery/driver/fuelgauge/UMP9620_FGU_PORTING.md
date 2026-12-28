# Wukong100 UMP9620 FGU 移植说明

`HDF_BATTERY_UMP9620_FGU` 现在直接通过 UMP9620 父 PMIC 的 SPI `regmap` 操作 `fgu@800`，由驱动通过 `BatteryRegister(BATTERY_GAUGE, ...)` 上报电池快照。Linux PMIC 驱动继续提供寄存器访问、eFuse 和 EIC GPIO。SOC 在 FGU 驱动内计算，HDF 管理器使用 GAUGE 模式消费该结果。

## 本版功能

| 功能 | 实现 |
| --- | --- |
| 硬件接管 | 校验 `sprd,ump9620-fgu` 节点已显式设为 `disabled`。取得 HDF gauge 槽位后，在采样线程等待 PMIC、eFuse 和 GPIO 就绪，再开启 FGU 模块和 RTC 时钟。采样采用轮询，初始化时屏蔽该 FGU 的中断源。 |
| 电压、电流、在位 | 用 `fgu_calib` eFuse 和板级私有配置中的 `senseResistanceUohm` 校准 ADC。上报 µV、µA 和 `bat-detect-gpio` 的逻辑值。电流为正表示流入电池，为负表示放电。 |
| 开机 SOC | 读取 PMIC `USER_AREA_STATUS0/1`，校验正常启动标记和容量编码。用 `STATUS0` 恢复显示电量，用 `STATUS1` 恢复常温计量容量。`STATUS1` 无效时用有效的显示电量初始化计量。没有有效历史记录时，用 HCS 的 `internalResistanceUohm` 补偿上电 POCV，再查 HCS 的 `ocvTable`。上电样本不可用时，改用实测电压和电流。 |
| 运行中 SOC | 从当前 32 位硬件计数建立基线，用相邻计数之差更新常温计量容量。显示电量使用经过恢复点和 0%、100% 端点的分段线性换算，向框架上报整数百分比。支持两个方向的计数回绕。遇到可识别的异常跳变时丢弃该段增量，从新基线继续。首笔有效 SOC 后满 60 秒才开始保存。任一千分比变化时每 60 秒最多保存一次，分别写入两个容量位域并读回核对。检测到取出电池时将历史记录标为无效，重新插入后用实时采样估算。 |
| 温度 | Wukong100 在 [私有配置](ump9620_config.h) 中设置固定 200（20.0 °C）。此值用于接口兼容，无法反映实际电芯温度。需要温控的产品应接入真实传感器并验证保护逻辑。 |

驱动的计算和采样入口见 [ump9620_fgu_hdf.c](ump9620_fgu_hdf.c)。由框架统一调度采样和发布快照。健康状态保持未知。SOC 芯片内部计算保留计数精度，快照使用现有的整数百分比接口。

## Wukong100 手工启用

1. **配置板级设备树。** 将 `&pmic_fgu` 和 `&cm` 设为 `disabled`。保留 `fgu@800` 的 `compatible`、`reg`、`bat-detect-gpio` 和 `fgu_calib` NVMEM 引用。Linux adapter 通过 FGU 节点的父节点获取 PMIC 及其 `regmap`。父 PMIC、PMIC eFuse 和 EIC 控制器需要启用。

   ```dts
   &pmic_fgu {
       status = "disabled";
   };
   ```

2. **开启 HDF 编译选项。** 确认板级 defconfig 与实际生成的内核配置均启用以下选项，并保留 SPI、REGMAP、NVMEM 和 GPIO 依赖。原生电量计只需一个 gauge 设备节点。

   ```text
   CONFIG_DRIVERS_HDF_BATTERY=y
   CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU=y
   ```

3. **在产品 HCS 中配置 FGU。** `vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs` 里的 `fgu` 节点通过 `batteryRef` 引用 `battery`。曲线按电压升序排列，每对值的单位分别为 µV 和 SOC 千分比。采样电阻、固定温度和开机校准参数由驱动私有头文件提供。 [ump9620_config.h](ump9620_config.h)

   `fullCapacityMah` 必须等于板级电池档案里的 `charge-full-microamp-hours`（5108），不能取铭牌的 5000。UMP9620 的库仑计数满量程公式是 `total_mah × 18 × cur_1000ma_adc × 采样率 / 5`，与原厂 `cap2clbcnt` 同构，取错数值会直接按比例偏掉 SOC 斜率。档案里另一个 `charge-full-design-microamp-hours`（10574）不参与原厂的 `total_mah`，同样不能拿来用。

   ```hcs
   fgu {
       match_attr = "wukong100_ump9620_fgu";
       configVersion = 2;
       deviceId = 2;
       role = 0;
       chipName = "UMP9620";
       enableSampling = 1;
       batteryRef = &root.battery;
   }
   ```

   Wukong100 在 `vendor/revoview/wukong100/hdf_config/khdf/device_info/device_info.hcs` 的 `battery.device_battery.device2` 中发布 FGU 设备节点。

   ```hcs
   policy = 2;
   priority = 70;
   permission = 0664;
   moduleName = "HDF_BATTERY_UMP9620_FGU";
   serviceName = "hdf_ump9620_fgu";
   deviceMatchAttr = "wukong100_ump9620_fgu";
   ```

   `/dev/hdf_ump9620_fgu` 用于确认驱动服务已发布。FGU 的硬件准备和首次采样可以晚于节点创建。节点不提供单独的读写命令，采样就绪状态和属性仍通过 `hdf_battery` 的 V6 快照查询。保留 `battery.device_battery.device3`，它负责将 `wukong100_battery` 档案和策略加载到管理器。

   产品 HCS 的 `charger.chargePolicy` 为 Wukong100 启用控制模式，通过 SC8960x 后端执行计划。`battery.estimatorPolicy` 选择 FGU 上报的容量。

4. **核对构建结果。** 重新生成设备树和 HCB，核对合并后的设备树与实际加载的电池档案。参见 [设备树与 HCS 迁移](../../doc/BATTERY_HDF_DTS_HCS_MIGRATION.md)。

## 验证

- 在电池模块目录执行 `python3 test/host/run.py --module fgu --module devices`。主机模拟 PMIC、eFuse、RTC 和在位检测，验证原生驱动与管理器的交互。
- 检查在位信号、显示容量和剩余容量。电流流入电池为正，放电为负。用独立仪表核实 ADC 标定与方向。
- 检查 `USER_AREA_STATUS0/1` 保存与恢复、换电池、计数回绕、休眠和满充校准。断电换电池后旧记录是否失效还取决于 PMIC 复位和启动标记。
- 电池容量与充电阶段分开判断。输入能力和充电保护要求见 [SC8960x 移植说明](../charger/sc8960x-charger/SC8960X_PORTING.md)。
