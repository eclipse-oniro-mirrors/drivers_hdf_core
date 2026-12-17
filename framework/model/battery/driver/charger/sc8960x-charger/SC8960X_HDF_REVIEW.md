# SC8960x HDF 驱动审查与 USB 充电日志分析

审查日期：2026-11-19。本文对应本次审查读取到的工作区版本，后续代码变动后需要复核。原有 `SC8960X_PORTING.md` 尚有未更新的功能描述，本文以实际源码为准。

## 1. 审查范围和结论

Linux 对照基准是 `patchfile/drivers/power/supply/sc8960x-charger.c`。已核对其与 wukong100 构建所应用的 `kernel/linux/patches/linux-6.6/p7885_patch/kernel.patch` 中新增的 SC8960x 驱动内容一致。charger-manager 的调用链同时参考该 patch 中的代码，不能仅用原版上游内核判断厂商属性含义。

HDF 审查范围：

- `sc8960x_core.c`：寄存器操作、充电控制、限值设置、周期喂狗。
- `sc8960x_psy.c`：Linux power_supply 属性和厂商命令兼容。
- `sc8960x_hdf.c` / `sc8960x_charger.h`：HDF 生命周期、配置和服务协议。
- `sc8960x_pmic.c`：UMP962x PMIC 侧充电禁止位和检测寄存器。
- `sc8960x_vbus_regulator.c`：GPIO 控制的 Linux OTG VBUS regulator。
- 产品 HCS、内核配置和相关设备树。

当前结论：基本充电操作、power_supply 桥接、产品写模式和周期喂狗已有实现；GPIO VBUS 由独立 Linux regulator 提供。驱动仍依赖展锐 charger-manager 管理充电策略，尚不能等价替换原厂驱动的全部行为。

本次已确认修复的重点问题是：OVP 命令不再被误解释为开启充电。新提供的 USB 日志也表明，在电池实际接入后，USB 插入可以使电池由净放电转为净充电。

## 2. 当前职责划分

```text
展锐 charger-manager（充电策略、限流投票、快充配合）
    └─ Linux power_supply
         └─ sc8960x_psy.c
              └─ sc8960x_core.c
                   ├─ HDF I2C → SC8960x
                   └─ sc8960x_pmic.c → UMP962x regmap

HDF 独立服务 hdf_sc8960x
    └─ sc8960x_hdf.c → 同一个芯片 core

Linux USB-PD / USB3 consumer
    └─ Linux regulator
         └─ sc8960x_vbus_regulator.c → OTG/DCDC GPIO
```

`power_supply` 与 regulator 是两种接口。前者向 charger-manager 提供充电器控制；后者向 USB-PD/USB 控制器提供 VBUS 电源开关。HDF core 没有调用这个 VBUS 驱动，它们分别满足不同 consumer 的依赖。

本板原厂设置 `SC8960X_USE_GPIO_DCDC_CONTROL=1`，VBUS 的有效控制路径是 GPIO。现有独立 regulator 已覆盖这条路径；芯片内部 OTG 升压及故障重启分支不应直接列为本板必需缺失功能。是否改用通用 fixed-regulator，可作为后续独立整理事项。

参考：`sc8960x_psy.c:169`、`sc8960x_hdf.c:179`、`sc8960x_vbus_regulator.c:49`；原厂 `sc8960x-charger.c:1639`。

## 3. OVP 补充代码复核

### 3.1 原问题已修复

当前 `Sc8960xPsySet()` 明确区分 STATUS 中复用的命令：

| STATUS 输入 | 当前动作 |
| --- | --- |
| `CM_FAST_CHARGE_OVP_ENABLE_CMD` | 调用 `Sc8960xSetOvp(chip, 9000000)` |
| `CM_FAST_CHARGE_OVP_DISABLE_CMD` | 调用 `Sc8960xSetOvp(chip, 6000000)` |
| `CM_FAST_CHARGE_NORMAL_CMD`，即 1 | 开启充电 |
| 0 | 停止充电 |
| `CM_POWER_PATH_ENABLE_CMD` / `DISABLE_CMD` | 控制 power-path |
| 其他值 | 返回 `-EINVAL`，不操作硬件 |

`Sc8960xSetOvp()` 使用芯片互斥锁和写模式检查，仅更新 REG06 的 `0xc0` 掩码，即 bits 7:6；正常成功路径不改变 VINDPM、CHG 或 HIZ。6 V 请求映射 selector 1，9 V 请求映射 selector 2，与原厂上述命令的映射一致。

只读模式或 I2C 访问失败时，上层返回 `-EIO`，不会回退为开启充电，也不会向 charger-manager 假报 OVP 设置成功。

参考：`sc8960x_psy.c:179`、`sc8960x_core.c:542`；原厂 `sc8960x-charger.c:941`。

### 3.2 主机模拟验证

从当前源码提取 `Sc8960xPsySet`、`Sc8960xSetOvp`、`ScLock`、`ScRead`、`ScUpdate`，使用模拟 I2C/OSAL 和实际头文件编译验证，启用编译告警和 undefined-behavior sanitizer。

- 6 V、9 V 两条命令分别遍历 REG06 全部 256 种初始值，共 512 种组合：只改高两位，其他寄存器不变，没有充电/power-path 调用。
- 充电 0/1、power-path 开/关正确分派；不支持的 STATUS 命令不访问硬件并返回 `-EINVAL`。
- 不可写状态、I2C 读取失败、I2C 写入失败均返回错误，互斥锁正常释放。

上述检查通过。它覆盖提取函数的主机执行路径，不等于完整内核编译、真实并发或板上电气验证。

### 3.3 OVP 相关剩余事项

1. **退出快充的 Q1/HIZ 配合尚未移植。** 原厂在退出快充且输入电压仍高于阈值时设置 `need_disable_Q1`，后续停充会置 HIZ。新 OVP 函数只修改 OVP 字段，没有覆盖这个跨操作状态。当前已经满足“命令不误开充电”，但不能据此宣称整个快充退出流程与原厂等价。
2. **最大 OVP 命令仍明确不支持。** `CM_FAST_CHARGE_MAX_OVP_ENABLE_CMD` 目前返回 `-EINVAL`；原厂 SC8960x 对它未实际设置 OVP，只无操作地返回成功。当前 kernel.patch 的 charger-manager 在 CP/buck 协同初始化成立时检查该命令的错误并退出 CP 状态。是否会触发，需要结合最终设备树的 `cm-cp-buck-tgt-work` 和运行状态核实；不能仅因普通 PPS 支持开启就断言必然触发。
3. **OVP 配置语义需要统一。** 产品 HCS `ovpCode=1`，`Sc8960xSetLimits()` 将其当上限，但新 `Sc8960xSetOvp(9000000)` 允许写 selector 2。启动默认档位与运行时允许的最大保护阈值，应分开定义。不能简单将 selector 2 禁掉，否则正常快充命令也会被拒绝。
4. **边界请求存在原厂遗留映射。** 恰好 5.5 V、6.5 V、10.5 V 都进入 selector 3 分支；当前 6 V/9 V 命令不受影响。若将接口扩展为通用电压请求，应核实确切料号数据手册并明确允许的离散档位。

OVP 是保护档位，不是 USB-PD 的输出电压请求。当前 selector 对应的实际触发阈值仍应以确切料号数据手册和真机为准。

## 4. 其余功能差异和优先级

| 优先级 | 项目 | 当前差异及影响 |
| --- | --- | --- |
| 高 | 单项电流/电压 setter 的板级限值 | 三个 setter 已接通 power_supply，但没有执行 `Sc8960xSetLimits()` 的 HCS 上限检查。例如 HCS 充电电流 1 A，不阻止 charger-manager 请求 2 A。需要区分启动值和产品硬性上限，统一所有写入口。 |
| 高 | VREG 边界编码 | `Sc8960xSetTerminationVoltage()` 在请求大于等于 4.44 V 时写 `0x2e`，经过 5 位字段截断为 `0x0e`；按当前读回公式得到 4.304 V。这是继承的原厂问题，不能以保持原样代替核实。 |
| 高 | 喂狗失败恢复 | 周期 worker 已有；但喂狗 I2C 失败调用 `ScWriteFailed()` 清除 initialized 并尝试停充，下一轮会因不可写返回 NOT_SUPPORT 并退出。它不是原厂的持续重试行为。需要明确可恢复 I/O 错误与故障停充的策略。 |
| 中高 | PRESENT、插拔、休眠联动 | 当前 power_supply 不处理 PRESENT；周期喂狗从写模式初始化后开始，不区分在线/离线，也没有对应 suspend/resume 和 alarm 处理。普通运行 15 秒喂狗不能证明系统休眠期间也满足硬件要求。 |
| 中高 | 无电池/高输入电压下停充 | 原厂根据电池存在、输入电压和启动模式决定 HIZ；当前停充没有这些条件。关闭 power-path 会先停充，也与原厂只改 HIZ 的入口行为有差异。 |
| 中 | 电池档案来源 | 原厂从 monitored-battery 读取参数；HDF 采用 HCS。当前参考 DTS 是 4.432 V、150 mA 终止电流，产品 HCS 是 4.34 V、60 mA，需要确认产品真实要求。 |
| 中 | 错误处理一致性 | 新增单项 setter / OVP setter I/O 失败只返回错误，与其他控制函数调用 ScWriteFailed 的方式不同。应明确哪些失败需要停充、重试、禁止后续操作。 |
| 中 | 状态读取语义 | HDF STATUS 依据芯片 CHG 和 PMIC disable 位，表示使能，不直接证明实际电池充电；原厂使用软件 charging 标志。当前已补“停充时两个电流属性返回零”，但仍不是电流实测值。 |
| 按产品需求 | 无线、从充电器、多 PMIC | 无线 TYPE 写入、电流渐进调整、从充电器 GPIO 和独立实例未移植；当前限于 UMP962x 单主充电器。 |
| 按产品需求 | IRQ 和诊断 | 原始寄存器读已有；原厂 debug sysfs、IRQ 申请与唤醒未移植。原厂 IRQ handler 本身基本为空，不能说原厂已具备完整故障上报。 |
| 架构演进 | HDF 电池模型 | SC8960x 仍为独立服务，未注册 BATTERY_CHARGER。现有 BatteryOps 只有 read，加入采样角色并不能替代 charger-manager 的策略和控制。 |

需一并核实 REG05 的 watchdog / 充电定时器位定义。当前代码沿用了原厂寄存器掩码，但注释对字段的解释不一致，应查确切料号而不是从名字推断硬件行为。

## 5. 跳线帽和供电方式的澄清

用户补充：此前用外部电源和 USB 给板子供电，但没有实际接入电池；改为跳线帽 BAT 档、使用电池开机后，显示约 53% 电量；该接法下可以通过插拔 USB 验证充电，无需反复拔除电池。

根据这一测试，应将“板子能够开机”和“SC8960x 充电输入获得有效电源”分开。外部电源可能只接到系统电源路径，USB 才接到充电器输入，但跳线帽具体切换 BAT、SYS 还是其他网络，单凭日志无法确认，需要板卡原理图或网络测量。

因此目前不能把“外部电源能开机但未充电”直接归因于 HDF，也不能把系统供电跳线与 OTG VBUS GPIO 认定为同一个开关。后续测试可保持真实电池接入，按板卡允许的接法切换 USB 充电输入。

## 6. 本次 USB 插拔日志分析

以下时间是本次启动后的内核时间，不是日期时间。用户提供的片段覆盖无 USB 输入状态及随后 USB 接入状态，没有展示后续再次拔出 USB 的完整变化。

| 内核时间 | Vbat | Ibat / 平均 Ibat | Vbus | msoc | chg_sts | 解释 |
| --- | --- | --- | --- | --- | --- | --- |
| 167.661 s | 3.667 V | -685 / -682 mA | 日志为 0 | 52.5% | 2 | 电池净放电。 |
| 182.769 s | 3.658 V | -725 / -680 mA | 日志为 0 | 52.5% | 2 | 电池继续供电。 |
| 197.870 s | 3.654 V | -750 / -698 mA | 日志为 0 | 52.4% | 2 | 电池继续供电。 |
| 228.087 s | 3.748 V | -74 / -79 mA | 4.526 V | 52.3% | 1 | USB 已被识别且充电已使能，但电池此时仍轻微净放电。 |
| 243.188 s | 3.819 V | +240 / +235 mA | 4.513 V | 52.3% | 1 | 电池已转为净充电，是比 charging 状态更直接的证据。 |

### 6.1 各字段实际含义

- 电压字段使用微伏，电流字段使用微安；msoc 的满量程为 1000，即每单位 0.1%。`msoc=523` 是 52.3%，不是 523%。日志取自 fuel gauge 的容量结果，界面还可能有四舍五入与平滑。
- 此实现把非负电池电流作为充电方向，负值表示净放电。`ibat` 来自 FGU 的 CURRENT_NOW，`ibat_avg` 是平均电池电流。
- `chg_sts=1` 是 CHARGING，`2` 是 DISCHARGING。CHARGING 是 charger-manager 综合充电使能等条件得到的状态，允许暂时与负 Ibat 同时出现。
- `chg_lmt_cur=1980000` 是配置的 1.98 A 充电电流，`inpt_lmt_cur=2000000` 是配置的 2 A 输入限流，均不表示电池已经流入这么大电流。1.98 A 与 60 mA 步进下对 2 A 请求向下取整一致。
- `chgr_type=3` 在该厂商枚举中是 CDP。它表示软件分类，不能单凭此字段断言实际电源必能提供 2 A。`is_fchg=0`、`fchg_en=0` 表示这几条日志未进入快充，因此没有验证 9 V OVP 切换。
- `ibus=-22` 在这里是 `input_cur=-EINVAL` 的初始占位值。日志仅在 charge-pump 状态机运行时尝试读取它；本片段不能把它解释为实测 -22 µA，也不能仅据此认定 SC8960x I2C 失败。
- 无外部电源在线时，get_charger_voltage() 提前返回，日志变量保持初值 0。因此 `vbus=0` 首先表示软件没有取得在线输入电压，不能代替接口电压的万用表实测。
- `OCV` 是 FGU 根据电压、电流和内阻等补偿计算得到的开路电压估计，不是直接测到的静置电压。大电流或插拔过程中的 OCV 变化，不能单独当作实际电量突变。

参考：原厂 `charger-manager.c:8248`、`:8284`、`:8292`、`:8315`、`:8349`；`sprd_fuel_gauge_core.c:1097`、`:2230`、`:2284`。

### 6.2 86.9% 与 53% 不能作放电前后对比

之前实际未接入电池时的 86.9%，不能视为真实电池剩余容量，也不能据此推断电池从 86.9% 突然掉到了 53%。无电池供电状态下，FGU 仍可能有被外部电路抬起的电池采样节点、保存的容量或初始化结果；具体是哪种原因，本组日志不足以判定。

源码还有一个直接相关的行为：若没有定义 `PRJ_FEATURE_H_BOARD_BATTERY_DETECT`，FGU 初始化会直接设置 `bat_present=true`。因此 sysfs 的 present=1 也不一定证明电池已实际接入。需要核实最终构建宏和电池检测接法，不能仅检查配置文件中的宏缺失就断言运行镜像一定走哪条分支。

当前约 53% 的结果来自实际电池接入后的运行状态，可作为后续充放电观察基准；绝对 SOC 是否准确仍取决于电池档案、FGU 校准和保存状态。不要仅凭一次跳线切换去强制改写 SOC。

参考：`sprd_fuel_gauge_core.c:4730`；kernel.patch 中同样包含该条件分支。

### 6.3 为什么配置近 2 A，电池只充进约 240 mA

电池净电流还受系统负载和实际输入功率影响，配置限值不能代替实测。无 USB 时电池供电约 0.7 A；USB 插入后先减轻放电，再转为正电流，符合输入电源开始承担系统负载并向电池供能的现象，但当前没有有效 IBUS 数据，不能精确算出充电器输出和效率。

本次 VBUS 报告约 4.51 V。如果 USB 电源标称为 5 V，需要观察是否持续偏低并检查电源、线缆、连接器和采样偏差；仅凭这两条日志不能确定是压降、输入限流、VINDPM 还是 ADC 偏差。保持一致负载，换已知稳定的电源和线缆比较，并在条件允许时测量充电器输入处电压。

msoc 在正电流出现后短时间仍为 52.3% 不足以说明异常；这一段只有约 15 秒间隔，且容量本来经过估算/平滑。应连续记录数分钟，观察平均 Ibat 是否持续为正以及 SOC 的长期趋势。

最后一条 init cgroup.procs 文件不存在日志不属于充电驱动，本片段没有证据显示它与充电变化有关。

## 7. 建议的下一轮验证

1. 保持真实电池和 BAT 接法，USB 拔出观察电池负电流、软件离线和 DISCHARGING；再次插入观察充电使能、平均电流由负转正。不要仅用 STATUS 判断真实充电。
2. 在同一系统负载下连续记录数分钟。若平均 Ibat 持续为负或 VBUS 长期偏低，再优先排查输入电源、线缆和 DPM/故障状态。
3. 用板卡允许的方式区分外部电源对 SYS 的供电与对充电器输入的供电，结合原理图确认跳线网络。
4. 单独验证快充升降压：确认 OVP 命令返回值、REG06 高两位以及适配器电压变化顺序；当前约 4.5 V、快充标志为 0 的日志不能证明 OVP 快充路径已实机通过。
5. 完善运行时上限、VREG 编码、PRESENT、休眠与故障恢复后，再验证插拔循环和休眠充电。

## 8. 运行时寄存器观测节点与验证方法

为解决"如何证明真的能控制充电"这个问题，桥接层新增了一个只读 sysfs 节点：

```
/sys/class/power_supply/sc8960x_charger/registers
```

它由 `sc8960x_psy.c` 的 `Sc8960xPsyRegistersShow()` 实现，通过 `cfg.attr_grp` 挂到
power_supply 自己的 device 上（`power_supply_register()` 会把 `cfg->attr_grp` 赋给
`dev->groups`，`device_add()` 再统一建文件），所以路径就在 class 目录下。

输出内容：

1. 15 个寄存器的原始值，寄存器名沿用被删掉的 Linux 驱动 `reg_tab[]`：
   `REG_0x00=0x17  EN_HIZ/EN_ICHG_MON/IINDPM` …
   每一项都是一次真实的 I²C 读（`Sc8960xReadRegister()`），不是缓存。
2. 一段解码值：`IINLIM / ICHG / VREG / ITERM / VINDPM / OVP_CODE`，
   以及 `CHG_ENABLED / POWER_PATH / PMIC_CHARGE_DISABLE / ID / FAULT`。

### 为什么需要它

power_supply 属性路径是"展锐 charger-manager 视角"的窄接口：只暴露 manager 会驱动的属性，
并且在未充电时把限流属性读成 0（与原驱动一致）。因此单看属性读写无法区分
"写进去了"和"写失败但被缓存"。

寄存器 dump 可以直接把"写前 / 写后"的差异摆出来：

```sh
cat /sys/class/power_supply/sc8960x_charger/registers > /tmp/reg_before
echo 600000 > /sys/class/power_supply/sc8960x_charger/constant_charge_current
cat /sys/class/power_supply/sc8960x_charger/registers > /tmp/reg_after
diff /tmp/reg_before /tmp/reg_after
```

预期 `REG_0x02` 的低 6 位（ICHG）从 0x21（1980 mA）变成 0x0a（600 mA）。

### 编码粒度（写之前要知道）

- ICHG：60 mA/LSB，寄存器只存整数格。写 500000 uA 会被截到 480000 uA（格点 8）。
  想让读回值和写入值完全一致，写 600000（格点 10）。
- IINLIM：100 mA/LSB 且有 100 mA 偏置。写 1000000 uA → 寄存器 9 → 解码 1000000 uA，正好。
- VREG：32 mV/LSB，3856 mV 偏置。
- OVP：REG_0x06 的 bit7:6，0=低于 5.5 V，1=6 V，2=9 V，3=高于 10.5 V。

### 验证顺序（电池插着 + USB 插着）

1. `cat /sys/class/power_supply/sc27xx-fgu/present` 确认电池在位。
2. 基线 dump。
3. 写 `constant_charge_current` / `input_current_limit`，立刻 dump 看 REG_0x02 / REG_0x00。
4. `STATUS` 写 0 停充、1 启充，看 REG_0x01 的 CHG_CONFIG 位。
5. `STATUS` 写 2 / 4 切 OVP，看 REG_0x06 的高两位。
6. `STATUS` 写 3，必须失败并在 dmesg 留下 "unsupported STATUS command 3"。
7. 等 20 s，看 charger-manager 把限流投票回它自己的值（同时证明投票路径是通的）。

注意：`status` 是枚举属性，必须写数字 0/1，写文本 `"Not charging"` 会被解析成枚举值 3，
在 STATUS 命令空间里撞上 `CM_FAST_CHARGE_MAX_OVP_ENABLE_CMD`，因此返回 -EINVAL。

## 9. 验证范围说明

本文包含工作区静态审查、此前完成的 OVP 主机模拟检查，以及用户提供的真机日志分析。未连接板卡，未执行完整内核构建或实测充电器输入/电池端电压，未替用户修改驱动、产品 HCS 或设备树。
