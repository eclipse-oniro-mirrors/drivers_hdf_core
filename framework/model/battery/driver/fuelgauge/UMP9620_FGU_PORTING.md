# Wukong100 UMP9620 FGU 移植说明

`HDF_BATTERY_UMP9620_FGU` 现在直接通过 UMP9620 父 PMIC 的 SPI `regmap` 操作 `fgu@800`，由驱动通过 `BatteryRegister(BATTERY_GAUGE, ...)` 上报电池快照。Linux PMIC 驱动继续提供寄存器访问、eFuse 和 EIC GPIO。SOC 在 FGU 驱动内计算，HDF 管理器使用 GAUGE 模式消费该结果。

## 本版功能

| 功能 | 实现 |
| --- | --- |
| 硬件接管 | 校验 `sprd,ump9620-fgu` 节点已显式设为 `disabled`。取得 HDF gauge 槽位后，在采样线程等待 PMIC、eFuse 和 GPIO 就绪，再开启 FGU 模块和 RTC 时钟。采样采用轮询，初始化时屏蔽该 FGU 的中断源。 |
| 电压、电流、在位 | 用 `fgu_calib` eFuse 和 HCS 中的 `senseResistanceUohm` 校准 ADC。上报 µV、µA 和 `bat-detect-gpio` 的逻辑值。电流为正表示流入电池，为负表示放电。 |
| 开机 SOC | 读取 PMIC `USER_AREA_STATUS0/1`，校验正常启动标记和容量编码。用 `STATUS0` 恢复显示电量，用 `STATUS1` 恢复常温计量容量。`STATUS1` 无效时用有效的显示电量初始化计量。没有有效历史记录时，用 HCS 的 `internalResistanceUohm` 补偿上电 POCV，再查 HCS 的 `ocvTable`。上电样本不可用时，改用实测电压和电流。 |
| 运行中 SOC | 从当前 32 位硬件计数建立基线，用相邻计数之差更新常温计量容量。显示电量使用经过恢复点和 0%、100% 端点的分段线性换算，向框架上报整数百分比。支持两个方向的计数回绕。遇到可识别的异常跳变时丢弃该段增量，从新基线继续。首笔有效 SOC 后满 60 秒才开始保存。任一千分比变化时每 60 秒最多保存一次，分别写入两个容量位域并读回核对。检测到取出电池时将历史记录标为无效，重新插入后用实时采样估算。 |
| 温度 | 板上没有电池 NTC，驱动按 HCS 的 `constantTemperatureDeciC` 上报一个常量（当前 200，即 20.0 °C）。原厂驱动在充电期间同样固定上报 200，所以控制器看到的行为一致。该键缺省时不报温度，充电控制器会拒绝动作。 |

驱动的计算和采样入口见 [ump9620_fgu_hdf.c](ump9620_fgu_hdf.c)。本版复用现有的 HDF 2 秒采样和快照。健康状态保持未知。SOC 芯片内部计算保留计数精度，快照使用现有的整数百分比接口。

## Wukong100 手工启用

1. **配置板级设备树。** 将 `&pmic_fgu` 和 `&cm` 设为 `disabled`。保留 `fgu@800` 的 `compatible`、`reg`、`bat-detect-gpio` 和 `fgu_calib` NVMEM 引用。Linux adapter 通过 FGU 节点的父节点获取 PMIC 及其 `regmap`。父 PMIC、PMIC eFuse 和 EIC 控制器需要启用。

   ```dts
   &pmic_fgu {
       status = "disabled";
   };
   ```

2. **开启 HDF 编译选项。** 在 `device/board/revoview/wukong100/kernel/wukong100_defconfig` 增加 `CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU=y`，确保另外两项已启用。HDF 目录的 Kconfig 和 Makefile 已接好。`CONFIG_FUEL_GAUGE_UMP96XX` 可以暂时保留构建，由设备树阻止原厂驱动绑定。当前板级 `check_battery_config.sh` 要求 `CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE=y`，切换测试可以先保留这一编译选项。产品 HCS 只留一个 gauge 节点。若之后清理旧编译选项，同步调整该检查脚本。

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

   Wukong100 在 `vendor/revoview/wukong100/hdf_config/khdf/device_info/device_info.hcs` 的 `device_ump9620_fgu.device0` 中发布 FGU 设备节点。

   ```hcs
   policy = 2;
   priority = 70;
   permission = 0600;
   moduleName = "HDF_BATTERY_UMP9620_FGU";
   serviceName = "hdf_ump9620_fgu";
   deviceMatchAttr = "wukong100_ump9620_fgu";
   ```

   `/dev/hdf_ump9620_fgu` 用于确认驱动服务已发布。FGU 的硬件准备和首次采样可以晚于节点创建。节点不提供单独的读写命令，采样就绪状态和属性仍通过 `hdf_battery` 的 V6 快照查询。保留 `device_battery_management`，它负责将 `wukong100_battery` 档案和策略加载到管理器。

   产品 HCS 的 `charger.chargePolicy` 为 Wukong100 启用控制模式，通过 SC8960x 后端执行计划。`battery.estimatorPolicy` 选择 FGU 上报的容量。

4. **SC8960x 执行后端与充电参数。** SC8960x 驱动在启用 `CONFIG_DRIVERS_HDF_BATTERY` 时提供 `BatteryChargerOps`。控制模式下首次执行计划时才进行托管硬件初始化；观察模式仅提供反馈。

   `BatteryOps.read(context, sample)` 统一填充快照、输入和反馈。本轮新采集的输入和反馈使用 `sample->sampledAtMs` 标记时间，策略在采样结束后检查 `sampledAt <= now && now - sampledAt <= sampleMaxAgeMs`。

   `battery.hcs` 的 `charger` 节点给出充电电压、充电电流和输入电流限值。输入端的实际限流还受 USB PHY 的 BC1.2 分类和 SC8960x 板级输入上限约束。

   **ICHG 与 IINLIM 是两回事**（2026-11-27 实测踩过）：

   - `chargeCurrentUa` → REG2 **ICHG**，是灌进电池的电流。
   - `inputCurrentUa` → REG0 **IINLIM**，是从 VBUS 抽的**总**电流，**系统负载也占这份预算**。

   两者都设 600 mA 时，系统负载（约 500 mA）先吃掉输入预算，电池只剩约 100 mA —— 实测 36 分钟电压只涨 19 mV、`fg_pct` 不动。IINLIM 至少要大于 ICHG。

   **但 IINLIM 不能超过 USB 源供得了的量**，它是保护电源的闸门。本板实测（2026-11-27，用 PC USB 口）：

   | 配置 | 结果 |
   | --- | --- |
   | IINLIM 2.5 A / ICHG 2 A，一次写入 | `usb usb2-port4: over-current condition`，USB 输入整个崩掉（`plug=0`），电池转放电 896 mA |
   | IINLIM 2.0 A / ICHG 1.98 A，一次写入 | 仍然过流 |
   | IINLIM 2.0 A / ICHG 1.98 A，**逐步爬坡** | 正常 |

   PC USB 口只供 500 mA（USB 2.0）或 900 mA（USB 3.0），而板上系统负载就有 500~900 mA，端口的过流保护一旦被触发，VBUS 直接掉电，手机反而彻底充不上。

   上表为旧版测试记录，未记录当时的 BC1.2 分类。原厂 `sc8960x-charger.c` 的 `cur_work` 逐级调节用于无线充电，有线路径直接应用限值。

   当前 HDF 有线路径首轮即应用策略计算出的输入限流，并读回 REG00。板级 ICHG 和 IINLIM 上限分别为 1980000 和 2000000 µA。SDP 同时受枚举允许电流和 500 mA 上限约束，CDP 上限 1500 mA，DCP 使用板级预算。初始化和停充时保留保守输入设置。需要分别用 PC、充电器及弱电源复测插拔和压降。

   **电流符号**：UMP9620 的 `adc2current` 出来的正值表示流入电池（充电），与原厂一致 —— 原厂判定"充满"用的就是 `ibat_now_ma > 0 && ibat_now_ma < end_cur`。日志里 `ibat_ua` 为负说明那一刻电池在放电。

   **排查输入状态用寄存器读数**：驱动启动时会打一行四个寄存器（`SC8960x REGxx=`），`dmesg | grep "SC8960x REG"` 就能看到：

   - REG0x00 = IINLIM[4:0] | EN_HIZ[7]
   - REG0x01 = CHG[4] / OTG[5] / WD_RST[6]
   - REG0x08 = 充电状态[4:3]、PG_STAT[2]
   - REG0x0A = VBUS_GD[7] / VINDPM_STAT / IINDPM_STAT

   `chg_status=2`（DISCHARGING）+ `plug=0` 有两种可能 —— 没有输入（REG0A bit7 = 0），或者 **OTG 被打开**（REG01 bit5 = 0x20，手机在往外供电）。两者在快照里被映射成同一个值，靠上面的寄存器读数区分。

5. **更新设备树产物和 HCB。** 如果修改入口是 `kernel.patch`，确认构建重新应用了该补丁，或按你当前的增量流程手动同步到 `src_tmp` 后重编 DTBO。打包前确认有效内核 `.config` 含新选项，以及生成的 DTBO 合并后 `pmic_fgu` 和 `charger-manager` 都是 `disabled`。用包含新版 DTBO 与 HCB 的镜像验证。

   **HCS 是怎么进内核的**：`vendor/revoview/wukong100/hdf_config/khdf/Makefile` 有一条规则把 `khdf/hdf.hcs`（它 `#include` 了各个子 HCS）用 hc-gen 编成 `hdf_hcs_hex.c`，再编成 `hdf_hcs_hex.o` 链进内核，运行时由 `HdfGetBuildInConfigData` 提供。所以**改产品 HCS 后重编内核就会生效**，不需要单独跑 hc-gen，也不需要动 `vendor.img` 里的 `hdf_default.hcb`（那是 UHDF 用户态用的，和内核侧的服务注册无关）。

   该规则把 `HCS_DIR` 下**所有 .hcs** 都列为依赖（`HCS_INCLUDE_DEPS`），所以改任何子 HCS 都会触发重新生成。

   验证方法：内核里的 HCB 是二进制 blob，可以直接抠出来反编译看实际生效的值 —— magic 是 `0xA00AA00A`：

   ```sh
   python3 - <<'EOF'
   import struct
   d = open('out/wukong100/kernel/OBJ/linux-6.6/vmlinux','rb').read()
   off = d.find(struct.pack('<I', 0xA00AA00A))
   open('/tmp/embedded.hcb','wb').write(d[off:off+120000])
   EOF
   drivers/hdf_core/framework/tools/hc-gen/build/hc-gen -d -o /tmp/emb /tmp/embedded.hcb
   rg -A 30 wukong100_battery /tmp/emb.d.hcs
   ```

## 上板检查

```sh
tr -d '\000' < /proc/device-tree/$(tr -d '\000' < /proc/device-tree/__symbols__/pmic_fgu)/status
dmesg | grep -E 'ump9620_fgu|UMP9620 FGU|HdfBatteryObserve'
```

- 管理启动日志应显示 `mode=1 estimator=0`。正常电池在位时观察 `fg_pct`、`vbat_uv`、`ibat_ua`、`temp_dc` 和 `present`。充电状态和插头类型仍由 charger 槽位提供。
- 控制模式下 `plan` 日志应显示 `state=3`（正常充电）、`reason=0`、`enable=1`、`applied=1`、`apply_err=0`。若停在 `state=1 reason=2`（WAIT_READY / DATA），说明框架没接受后端的反馈：看 `data` 那行的 `mask` 是否缺温度/电压/电流/在位，以及后端是否用了自己读的时间戳（见上）。
- **`plan` 的 `state` 不能在 3 和 1 之间来回跳**。跳了就是反馈被判成过期，`apply(false)` 会把充电停掉、再重启，表现为充电电流断续和 `chg_status` 在 1/3 之间摆。
- 插上 USB 后确认 `inputCurrentUa` 和 `chargeCurrentUa` 已生效：SC8960x 的 REG2（ICHG）应是 10（600 mA / 60 mA）、REG3[3:0] 终止电流 1（120 mA）、REG4[7:3] 充电电压 18（4.432 V）、REG6[3:0] VINDPM 5。REG0B/REG08 的充电状态位应从 idle 变为 fast charge。
- 开机查看 `SOC USER_AREA` 中两个原始寄存器的 `display_pm` 和 `normal_pm`。若 `SOC seed USER_AREA` 打印 `normal_pm=52 display_pm=34`，应以 5.2% 建立计量基线，首笔 `fg_pct` 应为 3。另两种初值来源分别显示为 `SOC seed POCV` 和 `SOC seed compensated VBAT`。如果保存失败，查 `USER_AREA` 的操作名、寄存器地址和错误码。若看到 battery-detect 资源错误或持续 `present=0`，先核对板上 `pmic_eic` 电池检测引脚和极性。原厂代码在部分构建中直接上报在位，旧日志中的 `present=1` 无法验证这个 GPIO。
- 验证 Linux 镜像切到 HDF 镜像时，记录 Linux 最后一次的 SOC，并在 HDF 开机后立即抓取 `SOC USER_AREA` 和 `SOC seed`。随后运行至少 60 秒，记录最新 SOC，再验证 HDF 镜像重启后的恢复结果。刷机或断电后若 PMIC 已复位，恢复走电压估算。
- 切换前记录原厂额定容量、电压和净电流，切换后对照同一电池和负载的电压、电流符号及 SOC 变化。复测空载和带载启动、休眠恢复、低电量和重启。SOC 初值的验收应和电压电流、计数增量各自对照。

## 后续工作

- 在实板验证 bootloader 和刷机流程对 PMIC `USER_AREA` 的保留行为。驱动在有供电时通过在位 GPIO 检测电池取出。若在关机期间换电池且 PMIC 供电持续，是否能识别旧记录取决于 PMIC 的复位和启动标记。
- 首版采用固定内阻和一张 OCV 曲线，低电压校准和温度容量补偿需要实测。休眠后能否覆盖整个区间取决于 FGU 计数器实际是否保持运行，仍需上板验证。
- 温度目前是常量。要接真实电池温度，需要先确认 ADC/NTC 通路并补齐 `voltage-temp-table` 的换算，再把 FGU 驱动的常量改成实测值。
- 故障判断目前恒为无故障：REG09 的故障锁存位读一次就清，后端为了不破坏诊断信息而不去读它，所以 `charger->fault` 一直是 false。要做真正的故障保护，需要引入一个不消耗锁存位的读取方式。
- 输入能力目前是板级常量，没有 BC1.2/PD 分类。要按充电器类型区分电流，需要另做输入源识别。
- 禁用 Linux FGU 后，原 `/sys/class/power_supply/sc27xx-fgu` 数据源随原厂驱动退出。若要让状态栏和低电量策略使用新 FGU，需切换系统侧的 Battery HDI 数据源或提供兼容上报。新驱动的直接验收入口是 HDF 快照和观察日志。
