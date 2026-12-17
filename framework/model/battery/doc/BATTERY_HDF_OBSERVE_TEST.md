# Wukong100 HDF 电池观察版测试

日期：2026-11-21。源码和产品配置已接入，已验证完整产品 HCS、主机测试及相关 AArch64 KHDF 构建。修复旧配置导致的加载失败后，用户上板日志已确认管理采样、自有估算和周期诊断运行；电量准确性与真实 HDF 充电控制仍待验证，见 §7。

## 1. 本次已接入的内容

- 管理代码随 `CONFIG_DRIVERS_HDF_BATTERY=y` 编译。执行观察测试前请确认产品 HCS 使用 `chargePolicy.mode = 0`。
- 实际 `hdf.hcs` 引入 `battery/battery_observe.hcs`，复用现有 `hdf_battery` 服务节点。
- 计量节点使用 `HDF_BATTERY_PSY_SOURCE` 读取 `sc27xx-fgu`，不调用私有 `sprd_fgu_read_sample`；原厂 Linux FGU 保持原来的绑定方式。
- 本板档案使用铭牌 5000 mAh，逐点转换旧 revo_battery 的 21 点 OCV 表。旧软件的 5108 mAh 满充容量和 10574 mAh 设计容量区别见实现说明 §9。
- `mode=0`、`estimator=1`、`publishEstimate=0`、`profileVerified=0`。新管理层只观察和估算，CM 继续管理实际充电。
- `diagnosticIntervalMs=10000`，每十秒输出采样、两套 SOC 和计划诊断，不需要额外安装诊断程序。

板上场景按已确认的 BAT 档位、Type-C 充电口处理。

## 2. 编译和烧录

按本产品原来的完整编译流程生成并烧录对应镜像，确保重新编译内核及 HCS。不要只编译应用或直接烧录之前生成的镜像。

产品 HCS Makefile 使用 `-b -i -a` 生成对齐的内置配置；完整编译会根据新的 HCS 生成配置。本次验证也使用对齐 HCB。现有工作区的旧 `hdf_hcs.hcb` 没有被手工覆盖，实际镜像应采用本次构建生成的内容。

`make_ohos.sh` 现已在生成配置前刷新临时内核目录的 defconfig，并调用本板 `check_battery_config.sh` 检查实际 `.config`。构建日志应出现：

```text
HDF battery configuration verified: framework, management, psy gauge, SC8960x and VBUS are built in.
```

也可从工程根目录单独检查：

```sh
sh device/board/revoview/wukong100/kernel/check_battery_config.sh \
  device/board/revoview/wukong100/kernel/wukong100_defconfig \
  out/wukong100/kernel/OBJ/linux-6.6/.config
```

观察版配置不要求关闭 `CONFIG_CHARGER_MANAGER`，也不要求修改 kernel.patch。SC8960x 现有 HCS 配置与现有 CM 兼容路径保持当前行为。

## 3. 启动后确认

先检查启动记录：

```sh
dmesg | grep 'HdfBatteryObserve'
```

应当能看到以下内容（前面的内核时间和 HDF 标签略）：

```text
HdfBatteryObserve started mode=0 estimator=1 capacity_mah=5000 ocv_points=21 publish=0 log_ms=10000
```

持续采集：

```sh
dmesg -w | grep --line-buffered 'HdfBatteryObserve'
```

每十秒一组，共三行，以相同 `t` 对应同一次采样：

```text
HdfBatteryObserve soc t=... err=... mask=0x... fg_pct=... soc_pm=... disp_pct=... valid=... gap=...
HdfBatteryObserve data t=... vbat_uv=... ibat_ua=... temp_dc=... present=... plug=... chg_status=...
HdfBatteryObserve plan t=... mode=0 state=... reason=... enable=... applied=0 apply_err=...
```

| 字段 | 含义和正常观察 |
| --- | --- |
| `t` | BOOTTIME 毫秒，应随时间增加 |
| `err` | 聚合采样结果，正常为 0；持续非零需查数据源初始化和读取错误 |
| `mask` | 有效字段位图；未设置的字段即使打印 0 也不可视为有效测量 |
| `fg_pct` | 通过 FGU 得到的整数百分比，已将原厂 0～1000 换算为 0～100 |
| `soc_pm` | HDF 自有估算的千分比，例如 523 表示 52.3% |
| `disp_pct` | HDF 自有估算的显示百分比；本版只作诊断，不替换原有上报 |
| `valid` | 自有估算本次是否有效；稳定采样且电池在位时应为 1 |
| `gap` | 存在未覆盖的电量区间；休眠/丢样后可能为 1，不代表程序崩溃 |
| `vbat_uv` / `ibat_ua` | 电池端电压/净电流，单位 uV/uA；正电流流入电池 |
| `temp_dc` | 0.1℃，只有 mask 的温度位 0x08 有效才可解释；本观察配置暂不提供可信温度 |
| `present` | 只有 mask 的在位位 0x10 有效才可解释；接入电池后应核对为 1 |
| `plug` | 0 无输入、1 AC、2 USB、3 无线，须检查 mask 的 0x80 位 |
| `chg_status` | 现有 charger 采样：0 未知、1 充电、2 放电、3 未充电、4 满充，须检查 mask 的 0x40 位 |
| `state` / `reason` | 新状态机的候选状态和原因；与实际硬件状态分别观察 |
| `applied` | 本版为 0，表示新体系没有已确认的硬件执行结果 |

正常情况下，gauge 提供 mask=0x17，SC8960x 提供 STATUS/PLUG，合并可能为 0xd7。在线但连接器映射或某字段不可用时，以实际 mask 为准。

## 4. 本版预期限制

观察版没有注册完整输入/故障/充电执行后端，也没有把可能固定返回 20℃ 的 FGU TEMP 当作真实温度。USB 在线时出现 `state=1 reason=2`（WAIT_READY / DATA）属于当前预期；输入确定断开时可看到 `state=0 reason=1`（NO_INPUT）。这不表示原有 CM 必须停止充电。

首次自有 SOC 由端电压查表产生，带载压降会造成它与原厂 SOC 有明显差异；本版也没有关机 SOC 保存。首轮先确认有效测量、积分方向和连续运行，再根据负载/静置记录评估误差。缺少可信温度时不会执行静置 OCV 校正。

## 5. 第一轮记录项目

1. 开机后确认启动行及持续增加的 t，记录最初 1～2 分钟。
2. 不接 USB 时记录电压、净电流、原厂 SOC 和自有 SOC；放电积分应逐步减少。
3. 插入 Type-C 充电后记录几分钟，包含输入及充电状态变化；不以瞬时净电流必须为正作为判定依据。
4. 改变负载后记录电压、电流与 SOC 趋势；不要把运行期间瞬时电压变化直接当作等比例电量变化。
5. 休眠/恢复后观察 gap，确认没有把最后一次电流积分整个休眠区间。

若没有任何启动行，优先确认烧录的是新内核及内置 HCS，再检查 HDF 管理节点和构建开关；若启动行存在但 err 持续非零、mask 缺少基本 gauge 字段或 valid 持续为 0，保留 HDF/FGU 错误日志一起分析。

实际预充、终止、重充、温控和故障停充的硬件验收留到完整执行后端及控制权交接之后；本轮不以这些行为由 HDF 接管作为通过条件。

## 6. 已定位的 -207 加载失败

用户首轮日志显示两个模块：

```text
failed to add device HDF_BATTERY_PSY_SOURCE, get driver failed
failed to AddDevice , ret = -207
failed to add device HDF_BATTERY_MANAGEMENT, get driver failed
failed to AddDevice , ret = -207
```

`DevHostServiceAddDevice()` 在按 moduleName 查找驱动失败时返回 `HDF_DEV_ERR_NODATA=-207`，发生在设备 Init 之前。因此此处没有进入 gauge 配置解析或管理启动函数，调整 HdfBatteryObserve 的日志级别不能解决。

本轮工作区证据：产品源码 defconfig 已启用 MINIMAL/PSY_SOURCE，但 `out/wukong100/kernel/src_tmp/linux-6.6/arch/arm64/configs/wukong100_defconfig` 仍是旧拷贝，实际 `.config` 两项都是 not set；旧 battery built-in.a 清单没有管理模块和 psy source。HDF Kconfig、Makefile 和 HCS 使用工作区的实时文件，直接在旧临时目录运行 make_ohos 会出现“新 HCS + 旧 defconfig”的组合。

修复为构建前同步板级 defconfig、生成后检查实际开关；并已刷新当前临时目录的配置与脚本。重新编译内核、生成并烧录新的启动镜像后验证。仅重新生成 HCB 或重新烧录旧 Image 不能补入缺失的驱动。

SC8960x 在首轮日志中已经成功注册为 `sc8960x_charger`。更早的 CM 找不到 charger 信息与稍后 HDF 注册之间存在初始化时序，不是本次两个模块缺失的原因。日志中其他平台设备的 -207 应按各自 moduleName 另行检查。

## 7. 已收到的首轮有效观察数据

用户反馈系统电量 93%，启动后约 62～112 秒的六组诊断如下：`err=0 mask=0xd7 fg_pct=93 soc_pm=739 disp_pct=74 valid=1 gap=0`；电压 4.121～4.141 V，净电流 -66～+41 mA，`present=1 plug=2 chg_status=1`；管理计划为 `mode=0 state=1 reason=2 enable=0 applied=0 apply_err=0`。

由此可以确认 gauge/charger 数据已合并、新管理回路周期运行、估算当前有效，且没有标记未知积分区间。`0xd7` 包含容量、电压、电流、在位、charger 状态及输入类型；不包含温度和健康字段。`temp_dc=0` 表示该字段没有有效测量，不能解释为 0℃。

系统继续显示原厂 93% 符合 `publishEstimate=0`。自有 73.9% 是启动时电压查表初值加后续净电流积分的结果，不是每次打印都重新查当前端电压。当前 4.133 V 按表瞬时插值约 76%，与运行中的 73.9% 也允许不同；缺少最初有效样本，不能从这些截取日志精确重建初值。

5000 mAh 电池的 0.1% 对应 5 mAh。以本段几十 mA 的电流量级，约 50 秒的变化不足以让千分比明显变化，而且电流正负交替；739 保持不变不能据此判为积分停止。算法每约 2 秒采样，而诊断每约 10 秒输出，六个打印点也不足以精确重建积分电量。

硬件 `chg_status=1` 表示充电阶段，但电池净电流正负交替且接近零，本段不能证明持续净充电。候选计划 WAIT_READY/DATA 是未提供可信温度和完整后端数据的预期；新体系未执行它，不影响 CM 继续控制实际充电。日志的 `[E]` 来源于当前诊断宏级别，采样是否出错应看 `err` 等返回值。

本次已通过观察版的基础运行检查，尚不能证明自有 SOC 的准确性，也不能由此认定原厂 SOC 错误。仍需检查启动初值、原厂保存/校准状态、板上实际电池曲线及温度测量。建议下一步在拔 USB 后记录 5～10 分钟稳定放电：应观察到负电流、输入断开和自有 SOC 缓慢下降；再插 USB 对照 CM 电压/限流日志判断净充电。500 mA 持续放电 5 分钟，理想积分变化约为 0.83 个百分点，可作为量级参考。

## 8. 温度日志：固定温度、放电积分与 SDP 输入

日志来源为本目录 `温度日志.txt`。相同内核时间和 t 的记录出现带线程号/不带线程号两份，分析时按同一次采样去重。

### 温度来源核查

| 日志 | 核查结论 |
| --- | --- |
| HDF `temp_dc=0 mask=0xd7` | 0xd7 没有温度有效位 0x08；该值不是实测 0℃ |
| CM `Tbatt=200` | 单位 0.1℃，表示接口报告 20℃；当前 FGU 编译分支把结果强制设为 200 |
| CM `Tboard=250` | 单位 0.1℃；CM 初始化值就是 250，日志同时存在读取失败，因此不能作为可信实测 25℃ |
| GPU `failed to get the temp of gpu thmzone` | GPU 的 thermal_zone_get_temp 返回错误，并造成 DVFS 表更新失败；属于另一条测温路径，需要单独定位 |

FGU 的 `sprd_fgu_get_temp()` 先读 IIO/ADC、补偿并查温度表，随后有以下覆盖：

```c
#ifndef PRJ_FEATURE_H_BOARD_THERMISTOR_ENABLE
    *temp = 200;
#else
    if (charge_mode == true)
        *temp = 200;
#endif
```

实际补丁位置为 `kernel.patch:172677`，临时内核与参考文件中也有同样代码。已使用当前 `.sprd_fuel_gauge_core.o.cmd` 中的真实编译参数进行宏预处理，确认 `PRJ_FEATURE_H_BOARD_THERMISTOR_ENABLE` 未定义。因此本构建即使 ADC 和 NTC 表正常，也会把电池温度覆盖为固定 20℃；这比仅凭温度不变推测默认值更明确。

CM 的 `cm_get_board_temperature()` 先赋值 `CM_INIT_BOARD_TEMP=250`；测温未启用或 thermal 读取失败时，可能保留该值。此前启动日志还出现过 thermal 初始化失败。FGU 固定 20℃、CM 板温读取失败和 GPU thermal 错误应分别处理，不能用某一个默认温度代替其他传感器的结果。

固定温度还会进入原厂温度补偿，例如 FGU 的内阻补偿 OCV。该 OCV 是根据端电压、电流和估计内阻计算的，不是静置开路电压实测值。日志放电时 Vbat 约 3.86 V、OCV 约 4.28 V，与补偿计算的方向一致；当前不能把较高 OCV 直接作为 SOC 准确性的依据。

### 本次已验证的放电行为

去重后 t=848156～938876 ms，约 90.72 秒，HDF 自有 SOC 从 722 降至 716，即 72.2%→71.6%，下降 0.6 个百分点。5000 mAh × 0.6% = 30 mAh，对应平均放电约 1.19 A，与所见约 -1.16～-1.31 A 相符。

近似同时段 CM 的 msoc 从 914 降到 908，也下降 0.6 个百分点，两套结果仍相差约 19.2 个百分点。本段表明积分方向和量级正常，差异主要表现为已有偏移，并未显示明显发散；由于打印稀疏和 SOC 量化，不能据此完成精确误差评定。

拔 USB 时 `plug=0 chg_status=2 state=0 reason=1`，是输入断开、放电、NO_INPUT 的正确组合。

### 再插入 Type-C 后

t≈1059 秒后，`plug=2 chg_status=1`，CM 的 `chgr_type=1` 对应 SDP，充电/输入限流均为 600000 uA，与旧 DTS 的 SDP 档一致。电池净电流仅约 -48～+53 mA，SOC 712 保持不变符合量级；该段未显示明显持续净充电。Type-C 是连接器类型，实际被识别为 SDP 时不会自动采用 DCP 的 2 A 配置。

后续优先获取 FGU 所用 IIO/ADC 的真实测温结果、核对 NTC 电路和表的适用性，先以观察方式验证，再提供 HDF 的可信温度字段。直接启用 psy 的 TEMP 字段仍会读到固定 20℃，不能因此认为温控输入已补齐。GPU/板温的 thermal 错误另行检查，现有 HDF 采样 `err=0` 不能证明这些测温链路正常。

## 9. 第二轮：电脑 USB 供电、熄屏

用户已明确本轮环境为电脑 USB 供电、屏幕熄灭。`温度日志.txt` 已替换为本轮记录；§8 保留上一轮的分析，本节对应当前文件。

按相同 t 去重后有 38 组完整 HDF 样本，t=1987197～2360159 ms，覆盖 372.962 秒，约 6.22 分钟；诊断间隔约 10.08 秒。

| 项目 | 本轮结果 |
| --- | --- |
| HDF 采样 | 38 组均 err=0、valid=1、gap=0、mask=0xd7 |
| 自有 SOC | 全程 711，即 71.1%；显示 71% |
| 原厂 SOC | HDF 整数百分比均为 90%；25 条 CM 记录的 msoc 均为 903，即 90.3% |
| 电池电压 | HDF 4.106～4.133 V |
| 电池净电流 | HDF -60～+69 mA，采样点算术平均约 -4.08 mA |
| USB 状态 | plug=2、chg_status=1；CM 全程 chgr_type=1，即 SDP |
| 设置上限 | CM 充电电流和输入电流上限均为 600 mA；不是实测电流 |
| VBUS | CM 约 4.593～4.632 V |
| 温度 | HDF 没有有效温度，CM 仍报告固定/默认的 20℃、25℃ |
| 管理状态 | 全程 mode=0、WAIT_READY/DATA、applied=0 |

以十秒诊断点作梯形近似，净电量约 -0.47 mAh，相当于 5000 mAh 的约 -0.009 个百分点，因此千分比 711 不变符合量级。这个数是稀疏日志估计，不能替代算法内部约两秒采样的真实积分；但原厂 msoc 同样未变化，整体支持“本段没有明显持续净充电”。

按当前设置上限与约 4.6 V 的 VBUS 估计，USB 输入功率上限约 2.8 W，还需承担整机负载和转换损耗。实际输入电流未测得，不能把 600 mA 设置值直接当作实际供电，也不能据此精确计算整机功耗。电脑 USB 被识别为 SDP 与用户描述吻合；Type-C 连接器本身不保证更高供电能力。

熄屏不等于已经深度休眠。当前通用电池 DTS 含 `cm-keep-awake`，CM 成功使能充电时会持有 charge wakeup source；运行时是否仍持有可另查唤醒源。本轮还有约每三秒一组网络通路错误：127 次 mailbox channel 120 未打开、127 次 SIPA work 发送失败、2032 条 sipa_eth 发送失败记录。这些显示持续的后台活动，可能增加功耗，但不能仅按打印条数定量归因或认定是净充电接近零的唯一原因。

本轮证明 HDF 观察回路持续正常运行，没有提供新的真实温度数据，也未证明已进入充电收尾或满充。建议下一次以普通 5 V 充电器作对照，保持同样熄屏/负载条件，记录 USB 识别类型、输入限值、VBUS 与净电流。若供电档位变化后电池明显净充电，则优先解释为供电能力/负载预算差异；若更高能力输入下仍接近零，再核对实际供电、电流/电压读回、DPM 和硬件状态。保持当前观察模式与 CM 控制，不通过直接改 SDP 限流或关闭温控来代替验证。

## 10. 低电量放电至关机：SOC 准确性尚未通过

`电量日志.txt` 经筛选、去重后有 727 组完整 HDF 样本，覆盖约 122 分钟，全部 `err=0 valid=1 gap=0`，输入断开且持续放电。HDF 内部电量由 14.9% 提前降到 0%，之后设备仍运行约 43.3 分钟才关机。归零前打印点积分约 746.8 mAh，与 5000 mAh × 14.9% 接近，支持该段积分量级正常，但已有的绝对 SOC 偏差未被校正。

最终有序关机与原厂电量四舍五入到 1% 后延迟约 60 秒高度吻合；缺少用户态调用日志，尚不能直接证明关机发起者。HDF 仍为观察模式且不发布估算电量。详细时间线、证据边界及筛选文件见 [电量日志分析_20261123.md](电量日志分析_20261123.md)。基础采样检查通过不能等同于 SOC 准确性通过，当前不宜切换系统容量来源。
