# HDF 电池框架代码评审意见

> 历史评审：本文保留评审当时的名称、路径和问题描述。当前代码已完成正式命名与职责拆分，
> 最新目录、接口名称、验证结果和待办见 [README.md](README.md)。本文中的旧名称不作为现行接入配置。

| 项目 | 内容 |
| --- | --- |
| 评审对象 | HDF 电池框架（新增加的四部分代码） |
| 评审日期 | 2026-11-10 |
| 评审范围 | 框架层协议/注册表、KHDF 适配层、UHDF HDI 层、产品 HCS 配置 |
| 总体结论 | **架构选型正确，分层合理，但当前状态跑不起来，且存在若干会在启用后打挂现有电池功能的问题** |
| 修订记录 | v1（2026-11-10 初评）→ v2（同日复核）：评审期间 `hdf.hcs` 已修正，**B3 已解决、B8 部分解决、B5 降级为潜在问题**，详见下文各条状态标注 |

---

## 1. 代码构成概览

本次评审的代码分四层，共约 2000 行新增实现：

| 层 | 路径 | 职责 | 文件 |
| --- | --- | --- | --- |
| 协议层 | `drivers/hdf_core/framework/model/battery/include/` | 线上协议、快照结构、字段化编码 | `hdf_battery_protocol.h`(117) `hdf_battery_device.h`(35) `hdf_battery_config.h`(26) |
| 框架层 | `drivers/hdf_core/framework/model/battery/src/` | 角色注册表、采样调度、事件分发、HCS 配置解析 | `hdf_battery_manager.c`(67) `hdf_battery_config.c`(68) |
| 芯片驱动 | `drivers/hdf_core/framework/model/battery/driver/` | 直连 I2C 电量计（CW2015 示例） | `cw2015.c`(316) |
| KHDF 适配层 | `drivers/hdf_core/adapter/khdf/linux/model/battery/` | Linux power_supply ↔ HDF 双向桥接 | `battery_device.c`(261) `battery_psy_source.c`(352) `battery_power_supply.c`(159) |
| UHDF HDI 层 | `drivers/peripheral/battery/interfaces/hdi_service/` | 用户态传输、事件订阅、HDI 实现 | `hdf_battery_provider.cpp`(137) `hdf_battery_backend.cpp`(89) `battery_interface_hdf_impl.cpp`(232) |
| 产品配置 | `vendor/hihope/rk3568/hdf_config/khdf/battery/` | 板级 HCS | `battery_common.hcs` `charger_common.hcs` `cw2015.hcs` `meter.hcs` `sgm41528.hcs` `battery_template.hcs` |

### 架构定性

这套框架走的是 **"给现有 Linux 驱动加 HDF 出口"** 的路线：

- 硬件仍由 Linux `power_supply` 驱动持有（`rk817_battery` / `bq25890_charger` 未被替换、未被复制）
- KHDF 适配层把 `power_supply` 属性读成 HDF 快照，经 HDF 服务暴露给 UHDF
- UHDF 侧 HDI 不再直接读 sysfs，改为走 HDF 传输

**这是正确的选型。** 它回避了整颗芯片移植的两个硬约束：

1. `extcon` / Type-C / USB-PD 事件无 HDF 等价物
2. `rk817_battery.c:1919` 的 `temperature-source` phandle 强依赖 `bq25890` 注册的 `power_supply`

因此下面所有问题都属于"接线/契约/并发"层面，**不涉及寄存器逻辑返工**。

---

## 2. 结论摘要

| 维度 | 评价 | 状态 |
| --- | --- | --- |
| 架构分层 | ✅ 清晰。协议 / 注册表 / 适配 / HDI 四层职责边界明确，跨 OS 移植边界合理 | — |
| 协议设计 | ✅ 优秀。字段化编码规避 padding，validMask 区分"不可用"与"零值" | — |
| 错误处理 | ⚠️ 部分字段异常会导致整份快照作废，需改为字段级降级 | 待改进 |
| 并发安全 | ❌ 全局锁下调用芯片回调、持锁回调 observer，两处死锁隐患 | 待修复 |
| HCS 配置 | ❌ 字段命名与代码不匹配、设备节点未启用 | 待修复 |
| 服务注册 | ❌ moduleName / serviceName 与驱动实际值四处对不上，当前必然绑不上 | **待修复（最高优先级）** |
| 功能完整性 | ⚠️ 启用后相对现有 sysfs 路径有功能回退（充电类型/technology/电流均值） | 待补齐 |
| 可交付性 | ❌ 当前状态无法启动，需先修阻断项 | 待修复 |

### 问题清单索引

| 编号 | 问题 | 严重度 | 状态 |
| --- | --- | --- | --- |
| B1 | moduleName / serviceName 四处对不上 | 阻断 | 待修复 |
| B2 | battery 设备节点嵌套在 GPIO 设备内 | 阻断 | 待修复 |
| B3 | device_info.hcs 重复 include | 阻断 | ✅ 已解决 |
| B4 | HCS 目录内嵌 .git，配置不受版本管理 | 阻断 | 待修复 |
| B5 | battery_common.hcs 重复 include | 潜在 | 当前未触发 |
| B6 | HCS 字段命名与解析代码不匹配 | 阻断 | 待修复 |
| B7 | 一个电池设备都未启用 | 阻断 | 待修复 |
| B8 | 芯片选型与本板硬件不符 | 中 | 部分解决 |
| F1 | HDF 路径丢失 technology / chargeType / currentAvg 等 | 高 | 待补齐 |
| F2 | feature 默认关闭（现状安全） | 信息 | 需确认启用时机 |
| F3 | 限流/限压能力在 HDF 路径下消失 | 中 | 待补齐 |
| C1 | 全局锁下调用 ops->read() | 高 | 待修复 |
| C2 | 持锁回调 observer + 持锁发 IPC | 高 | 待修复 |
| C3 | 单字段异常导致整份快照作废 | 中 | 待修复 |
| C4 | 双定时器重复 + 事件丢失窗口 + 10s 超时 | 中 | 待修复 |

---

## 3. 阻断级问题（修复前无法跑通）

### B1. moduleName / serviceName 与驱动实际值对不上【最致命 · 待修复 ❌】

HDF 的服务名取自 `device_info.hcs` 的 `serviceName` 字段，**不由 moduleName 派生**。参照 light 驱动的既有写法（`moduleName = "HDF_LIGHT"` + `serviceName = "hdf_light"`，UHDF 侧 `HdfIoServiceBind(LIGHT_SERVICE_NAME)`）。

当前四处全部不匹配：

| 位置 | 当前值 | 应为 | 依据 |
| --- | --- | --- | --- |
| `device_info.hcs:43` | `moduleName = "HDF_BATTERY_MANAGER"` | `HDF_BATTERY_TEMPLATE_MANAGER` | `src/hdf_battery_manager.c:62` |
| `device_info.hcs:44` | `serviceName = "HDF_BATTERY_MANAGER"` | `hdf_battery_template` | `include/hdf_battery_protocol.h:11` |
| `device_info.hcs:50` | `moduleName = "HDF_CW2015_METER"` | `HDF_BATTERY_CW2015` | `driver/fuelgauge/cw2015.c:312` |
| `device_info.hcs:58` | `moduleName = "HDF_SGM41528_CHARGER"` | `HDF_SGM41528_TEMPLATE` | `chipset/sgm41528/sgm41528_template.c:127` |

**后果**：moduleName 不匹配 → 驱动不会被加载；serviceName 不匹配 → HDI 的 `HdfIoServiceBind("hdf_battery_template")` 永远返回 NULL。且事件是从 manager 设备发出的，服务名错了连事件都收不到。

**修复**：统一改为上表右列。注意 `serviceName` 必须全小写（与 UHDF 侧 `HDF_BATTERY_TEMPLATE_SERVICE` 字面量完全一致）。

---

### B2. battery 设备节点被错误嵌套进 GPIO 设备内部 【待修复 ❌】

`device_info.hcs:38` 的 `device_batttery :: device {` 被插入到 `device_info.hcs:35` 的 `device_gpio :: device {` 内部。

GPIO 控制器与 battery 设备应当平级，均挂在 `platform_host` 下。当前结构下 GPIO 的 `device0` 与 battery 设备混在同一个 device 内，设备优先级、preload 策略都会互相干扰。

**修复**：把 `device_batttery :: device { ... }` 整块移出 `device_gpio`，与 `device_gpio` 平级。

---

### B3. device_info.hcs 被 include 两次 【已解决 ✅】

> **v2 状态：已修复。** 复核时 `hdf.hcs` 第 1 行的 `#include "device_info/device_info.hcs"` 已保留，重复的那一处已删除，当前文件中该文件仅被包含一次。

初评时 `vendor/hihope/rk3568/hdf_config/khdf/hdf.hcs` 第 1 行原有 `#include "device_info/device_info.hcs"`，新增内容中又 include 了一次。HCS 没有 include guard，device node 重复定义会导致 HDF 配置加载异常或节点覆盖。

**后续**：每次改动 `hdf.hcs` 时注意不要重复引入 `device_info.hcs`。

---

### B4. HCS 目录内嵌了 .git 仓库，导致配置不受版本管理 【待修复 ❌】

```
vendor/hihope/rk3568/hdf_config/khdf/battery/.git/
```

主仓库会把该目录识别为 gitlink，**目录内的 7 个 .hcs 文件不会被主仓库跟踪**。同事拉取代码时该层配置为空，构建直接失败或退化。

**修复**：`rm -rf vendor/hihope/rk3568/hdf_config/khdf/battery/.git`，并确认 .hcs 文件被主仓库 `git add` 跟踪。

---

### B5. battery_common.hcs 被 include 两次 【潜在问题 ⚠️】

> **v2 状态：当前未触发。** `hdf.hcs` 已不再 include `battery/cw2015.hcs`，因此 `battery_common.hcs` 目前只被包含一次（`hdf.hcs:28`）。但 `battery/cw2015.hcs` 首行仍有 `#include "battery_common.hcs"`，一旦将来启用该文件就会重现重复包含。

初评时 `hdf.hcs:28` 直接 include `battery/battery_common.hcs`，而 `battery/cw2015.hcs` 首行又 `#include "battery_common.hcs"`。

**修复**：删除 `battery/cw2015.hcs` 首行的自包含 include，各芯片 .hcs 一律不自包含，统一由 `hdf.hcs` 引入。

---

### B6. HCS 字段命名与解析代码不匹配 【待修复 ❌】

解析代码要求**扁平 key**（`src/hdf_battery_config.c:34-56`）：

```
configVersion / role / i2cBus / i2cAddress
```

而 `battery/cw2015.hcs` 提供的是**嵌套节点**：

```hcs
batteryBusConfig :: batteryBusInfo {
    busType = 0; busNum = 5; busAddr = 0x62; regWidth = 1;
}
```

`resource->GetUint32(property, "i2cBus", ...)` 必然失败 → `Cw2015Parse()` 返回 `HDF_ERR_INVALID_PARAM` → `Cw2015Init()` 直接失败。`role`、`configVersion` 同样缺失。

`battery/meter.hcs` 内容与 cw2015.hcs 相同（`match_attr = "hdf_battery_driver"`，chipName 仍为 cw2015），存在同样的问题。

**根因**：代码与 HCS 是两套独立的命名体系（`i2cBus/i2cAddress` vs `busNum/busAddr`），且层级模型不同（扁平 vs 嵌套）。

**修复**：统一为一套。建议保留代码侧的扁平 key（解析更简单），HCS 相应改成：

```hcs
battery_chip_config : batteryConfig {
    match_attr = "hdf_battery_cw2015_driver";
    configVersion = 1;
    role = 0;          /* 0 = GAUGE, 1 = CHARGER */
    i2cBus = 5;
    i2cAddress = 0x62;
    ...
}
```

---

### B7. 当前一个电池设备都没有启用 【待修复 ❌】

`battery/battery_template.hcs` 中所有 include 均被注释，且其引用的目录：

```
drivers/peripheral/battery/template/hcs/*.hcs
```

**不存在**（实际目录为 `drivers/peripheral/battery/chipset/`）。因此该文件目前只是一个空 `root {}`，不会注册任何设备。

同时 `vendor/hihope/rk3568/hdf_config/khdf/Makefile` 新增的依赖：

```make
$(wildcard $(SOURCE_ROOT)/drivers/peripheral/battery/template/hcs/*.hcs)
```

同样指向不存在的路径（wildcard 返回空，语法无害但无作用）。

**修复**：

1. 创建实际的 HCS 目录，或把 `battery_template.hcs` 里的路径改到真实位置
2. 至少启用一个真实设备（建议先 mock 打通链路，再切 psy source）

---

### B8. 芯片选型与本板硬件不符 【部分解决 ⚠️】

> **v2 状态：部分解决。** `battery/cw2015.hcs` 已从产品 `hdf.hcs` 中移除（`hdf.hcs` 当前只 include `battery_template.hcs` 与 `battery_common.hcs`），该文件不会再被编译进产品。但目录下仍残留其他非本板芯片的配置，且 `battery_common.hcs` 仍被产品配置引入。

本板实际硬件为 **RK817 内置电量计 + TI BQ25890 充电芯片**，不存在 CW2015 / SGM41528。

目录中残留的其他项目配置：

- `charger_common.hcs`：`chipName = "sgm41528_charger"`、`busAddr = 0x62` —— 未被任何文件 include，但仍是误导性内容
- `meter.hcs`：chipName 为 cw2015，`match_attr = "hdf_battery_driver"` 与代码中的 `hdf_battery_cw2015_driver` 不对应
- `sgm41528.hcs`：本板无此芯片
- `ssd1306_i2c_test.hcs`：OLED 测试配置，与电池无关

**对本板当前交付真正有用的是 `battery_psy_source` 路径**（读取现有 Linux `power_supply`）。CW2015 / SGM41528 / mock 属于框架能力的示例，可保留在框架内，但**不应进本产品的 hdf.hcs**。

**修复**：将非本板芯片的配置移出产品目录（或移到框架侧 template 目录），产品 `hdf.hcs` 只保留实际启用的设备配置。

---

## 4. 功能回退问题（能跑，但弱于现状）

### F1. HDF 路径丢失现有 sysfs 路径的一半能力

`drivers/peripheral/battery/interfaces/hdi_service/BUILD.gn:30-43`：当 `drivers_peripheral_battery_hdf_backend` 打开后，`power_supply_provider.cpp` / `battery_config.cpp` / `battery_thread.cpp` 全部被注释移除。

而新实现 `battery_interface_hdf_impl.cpp:130-138` 中：

| HDI 接口 | 旧实现（sysfs） | 新实现（HDF） |
| --- | --- | --- |
| `GetTechnology` | 有（读 sysfs `technology`） | `HDF_ERR_NOT_SUPPORT` |
| `GetCurrentAverage` | 有（`current_avg`） | `HDF_ERR_NOT_SUPPORT` |
| `GetTotalEnergy` | 有（`charge_full`） | `HDF_ERR_NOT_SUPPORT` |
| `GetRemainEnergy` | 有（`charge_now`） | `HDF_ERR_NOT_SUPPORT` |
| `GetChargeType` | 有（USB / AC） | `HDF_ERR_NOT_SUPPORT` |
| `SetChargingLimit` | 写 mock 文件（不生效但返回成功） | `HDF_ERR_NOT_SUPPORT` |

而电池服务确实依赖这些接口：

- `base/powermgr/battery_manager/services/native/src/battery_notify.cpp:130` → `GetChargeType()`，用于充电动画/通知的充电类型
- `base/powermgr/battery_manager/services/native/src/battery_dump.cpp:79,83,93` → `GetTechnology()` / `GetCurrentAverage()` / `GetChargeType()`

**后果**：启用 HDF 路径后，充电类型、电池类型、电流均值在 dump 与通知中全部丢失。

**修复**：在协议层补充 `technology` / `chargeType` / `currentAvg` 字段，由 psy source 从 `power_supply` 读出后随快照下发；未实现的接口先返回"沿用旧行为"而非 `NOT_SUPPORT`。

---

### F2. feature 默认关闭（现状安全），但需确认启用时机

`drivers/peripheral/battery/battery.gni` 中两个参数默认 `false`：

```gni
declare_args() {
  drivers_peripheral_battery_hdf_template_client = false
  drivers_peripheral_battery_hdf_backend = false
}
```

按《部件化编译最佳实践》的语义，bundle.json 中的 `"features"` 仅为**声明**，实际取值来自 `declare_args()` 默认值，产品配置可覆盖。当前产品 config 未开启，故**现状不影响现网**。

但需注意：一旦在产品配置中打开，即触发 F1 的功能回退。**开关必须保持可随时回退**，不要在交付前写死。

---

### F3. 充电压/限流能力在 HDF 路径下完全消失

现有实现中 `SetChargingLimit()` 写入 `/data/service/el0/battery/current_limit`，虽然内核收不到（BQ25890 驱动无任何可写 sysfs 属性），但至少接口存在。

HDF 路径返回 `HDF_ERR_NOT_SUPPORT`，意味着**充电限流能力连占位都没有了**。

**建议**：无论走哪条路径，都建议补齐内核侧可写 sysfs 属性（BQ25890 驱动加 `charge_current_limit` / `charge_voltage_limit`，内部调用已有的 `bq25890_charger_set_charge_current()` / `bq25890_charger_set_charge_voltage()`），并把 `battery_config.json` 中的 path 指向该 sysfs 路径。这是达成"限流生效"的最小改动（约 0.5 天）。

---

## 5. 并发与结构风险

### C1. 全局锁下调用芯片回调（死锁隐患）

`adapter/khdf/linux/model/battery/battery_device.c:142`：

```c
mutex_lock(&g_batteryLock);
...
slot->error = slot->ops->read(slot->context, &part);
```

`ops->read()` 在持有 `g_batteryLock` 的情况下执行。psy source 的 read 会调用 `power_supply_get_property()`，进而获取 rk817 驱动的内部 mutex。

当前不会死锁（power_supply 的 notifier 回调中未回调 BatteryTemplate），但这把锁序**固定为「HDF 全局锁 → power_supply 锁」**。未来任何人在 power_supply 回调路径中调用 `BatteryTemplate*` 都会死锁，且此类问题在真机上表现为随机挂死，极难定位。

`include/hdf_battery_device.h:16` 的注释已提示 "Never call registry APIs here"，但仅靠注释约束不够稳健。

**修复**：将 `ops->read()` 移至锁外执行，采样完成后重新加锁合并进 slot。

---

### C2. 持锁状态下回调 observer 并发送 IPC

`battery_device.c:222-230`：

```c
mutex_lock(&g_batteryLock);
if (event != NULL && g_device != NULL && ...) {
    HdfDeviceSendEvent(g_device, HDF_BATTERY_TEMPLATE_EVENT_CHANGED, event);
}
if (g_observer != NULL) {
    g_observer(g_observerContext);      /* 持锁调用 */
}
mutex_unlock(&g_batteryLock);
```

两个问题：

1. `HdfDeviceSendEvent` 是 IPC 调用，持锁执行会拉长临界区
2. `g_observer` 在持锁状态下被调用。注释要求 observer"只能排队"，但一旦有人写成直接调用 `GetSnapshot()`，就是 `DEFINE_MUTEX`（非递归）上的自死锁

**修复**：observer 回调移到锁外调用。

---

### C3. 单字段异常导致整份快照作废

`adapter/khdf/linux/model/battery/battery_psy_source.c:248`：

```c
if (!BatteryTemplateSnapshotValid(&result)) {
    return HDF_ERR_INVALID_PARAM;
}
```

`BatteryTemplateSnapshotValid()` 是**整体校验**。若 rk817 报出 `capacity = 101` 之类的越界值，整份快照被判定无效 → registry 清空该 role 的 sample → 快照只剩另一 role 的数据，**容量字段彻底消失**，而非仅丢失该字段。

**修复**：改为字段级降级——发现某字段越界时，仅清除该字段的 validMask 位，其余字段保留。

---

### C4. 两套定时器重复触发，且事件存在丢失窗口

1. **重复**：adapter 层 `BATTERY_SAMPLE_INTERVAL_MS = 2000`（`battery_device.c:22`）已周期性采样；psy source 又有独立的 `pollIntervalMs` 定时器（`battery_psy_source.c:264-266`）。两套定时器都会调用 `BatteryTemplateChanged()`，做重复工作。

2. **丢失**：`BatteryTemplateChanged()` 使用 `mod_delayed_work()`。当 work 正在运行时，`mod_delayed_work()` 返回 false 且**不会重新排队**，本次失效通知被丢弃。当前靠 2s 周期采样兜底，最坏延迟 2s，可接受；但当 `pollIntervalMs = 0`（注释定义为"关闭周期失效"）时，事件一旦丢失便再无更新途径。**该语义必须写入文档。**

3. **超时**：`BatteryTemplateGetSnapshot()` 中 `BATTERY_MAX_SAMPLE_AGE_MS = 10000`，超过 10s 的样本直接返回 `HDF_ERR_TIMEOUT`。CW2015 驱动在 suspend/resume 时会调用 `BatteryTemplateChanged()` 强制重采样（`cw2015.c:226,240`），但 **psy source 没有对应的 PM 回调**。

**修复**：

- 二选一保留轮询机制（建议保留 adapter 层的 2s 兜底，psy source 的 poll 设为 0 或删除）
- 为 psy source 增加 suspend/resume 处理，resume 时触发一次重采样
- 在文档中明确"事件是失效通知，不是数据源；最坏更新延迟 = 采样周期"

---

## 6. 值得保留的设计

以下几点实现质量高，建议在后续修改中保持：

1. **协议层字段化编码 + validMask**（`hdf_battery_protocol.h:41-112`）
   明确区分"字段不可用"与"字段值为 0"。电池驱动最容易在此处出错（0% SOC 与读不到 SOC 混淆），处理正确。编码逐字段写入，完全规避了编译器 padding 与指针宽度差异。

2. **版本号与 configVersion 双向校验**
   协议侧 `HDF_BATTERY_TEMPLATE_VERSION`、配置侧 `BATTERY_TEMPLATE_CONFIG_VERSION`，前后端各自校验，且版本不匹配时明确返回 `HDF_ERR_NOT_SUPPORT`。

3. **HCS 解析的边界检查扎实**（`hdf_battery_config.c`、`battery_psy_source.c:50-97`、`cw2015.c:45-79`）
   - I2C 总线号上限 0x7fff、从机地址限制 0x08~0x77（先读 uint32 再比较，避免截断成合法值）
   - profile 数组长度校验 + 逐字节范围校验 + 单调性校验
   - `versionMask` / `versionValue` 自洽性校验（`versionValue & ~versionMask == 0`）
   - `role` 用驱动期望值校验而非信任 HCS（`hdf_battery_config.h:19` 注释："expectedRole is supplied by the driver, not trusted from HCS"）

4. **CW2015 profile 写入后回读比对**（`cw2015.c:107-109`）
   电池 profile 写错会永久损坏电量计，写后 `memcmp` 回读是必要校验。

5. **不在 notifier 原子上下文读取属性**（`battery_psy_source.c:280` 注释）
   power_supply 的 notifier 是原子上下文，不能睡眠。此处改为投递延迟 work，是很多驱动会踩的坑。

6. **事件只做失效通知，不搬运数据**
   事件仅携带版本号，实际数据由上层主动拉取（`GetSnapshot`）。避免了在事件处理路径中触碰芯片状态。

7. **psy source 逐次查找、不缓存裸指针**（`battery_psy_source.c:169-170` 注释）
   `power_supply_get_by_name()` 每次查询时查找，避免缓存可能在驱动卸载后失效的指针。

8. **属性可用性检查**（`battery_psy_source.c:122-138`）
   针对本内核树 `power_supply_get_property()` 不校验属性列表的行为，驱动自行遍历 `psy->desc->properties` 做前置检查，并正确区分 `-EINVAL` / `-ENODATA` / `-EOPNOTSUPP`（不可用）与真正的 I/O 错误。

9. **UHDF 侧传输自恢复**（`hdf_battery_backend.cpp:52-88`）
   2s 心跳 + 断线重连 + 重连后强制首次投递 + sequence 去重 + `stopping_` 标志。

10. **回调死亡监测与重入保护**（`battery_interface_hdf_impl.cpp:144-165`、`hdf_battery_provider.cpp:103-132`）
    `DeathRecipient` 监测客户端死亡；`activeCallbacks_` + condition_variable 保证 `Close()` 等待在途回调结束。

11. **失败样本不返回陈旧数据**（`battery_device.c:151-152` 注释）
    采样失败即清空 slot 样本，避免上层读到上一次的成功值——对电量这种不能"卡在旧值"的场景是正确的取舍。

---

## 7. 修复优先级与行动清单

### 第 1 步：修到能编译、能启动（预计 0.5 天）

| # | 问题 | 动作 | 位置 | 状态 |
| --- | --- | --- | --- | --- |
| 1 | B1 | moduleName / serviceName 四处对齐 | `device_info.hcs:43,44,50,58` | 待做 |
| 2 | B2 | battery 设备节点移出 GPIO 设备，与之平级 | `device_info.hcs:35-60` | 待做 |
| 3 | B3 | 删除重复 include | `hdf.hcs` | ✅ 已解决 |
| 4 | B4 | 删除嵌套 .git，确认 .hcs 被主仓库跟踪 | `hdf_config/khdf/battery/.git` | 待做 |
| 5 | B5 | 各芯片 .hcs 不自包含 battery_common.hcs | `cw2015.hcs:1` | 待做（当前未触发） |
| 6 | B6 | 统一 HCS key 命名体系 | `cw2015.hcs` `meter.hcs` | 待做 |
| 7 | B7 | 建立真实 HCS 目录并启用一个设备 | `battery_template.hcs` + `khdf/Makefile` | 待做 |
| 8 | B8 | 清理非本板芯片配置（cw2015 已移出产品配置） | `hdf_config/khdf/battery/` | 部分完成 |

**建议第一个启用的设备是 mock**（`chipset/mock/battery_mock.c`），先打通"驱动加载 → 服务注册 → HDI 绑定 → 事件回调 → 快照读取"全链路，再切 psy source。

### 第 2 步：补齐功能回退（预计 1 天）

| # | 问题 | 动作 |
| --- | --- | --- |
| 9 | F1 | 协议层补 technology / chargeType / currentAvg 字段，psy source 同步读取 |
| 10 | F3 | BQ25890 驱动补可写 sysfs 属性（限流/限压），`battery_config.json` 指向该路径 |

### 第 3 步：消除并发隐患（预计 0.5 天）

| # | 问题 | 动作 |
| --- | --- | --- |
| 11 | C1 | `ops->read()` 移出 `g_batteryLock` |
| 12 | C2 | observer 回调移出锁 |
| 13 | C3 | 快照校验改为字段级降级 |
| 14 | C4 | 统一轮询机制；psy source 补 PM 回调；文档化事件语义 |

### 第 4 步：真机验证清单

至少覆盖以下场景（每项都要在真机确认，不能只看日志）：

- [ ] 开机首次读取快照（容量/电压/温度/状态全部有效）
- [ ] 插入充电器 → 状态变为 CHARGING，plugged 类型正确（USB / AC）
- [ ] 拔出充电器 → 状态变为 DISCHARGING
- [ ] 电池温度跨 0℃ —— 对应 `gkh.patch` 中修过的"0℃ 以下温度读数被当作错误码丢弃"问题
- [ ] SOC 充至 100%，充电动画正常结束
- [ ] suspend / resume 后首次读取不超时（C4）
- [ ] 内核侧服务重启后 UHDF 自动重连（HDF 传输自恢复）
- [ ] 电池服务 dump 中 technology / chargeType / currentAvg 非空（F1）
- [ ] 充电限流/限压下发后，内核侧实际生效（F3）

---

## 8. 附录：关键命名对照

### 8.1 HDF 侧标识符

| 常量 | 值 | 定义位置 |
| --- | --- | --- |
| `HDF_BATTERY_TEMPLATE_SERVICE` | `"hdf_battery_template"` | `include/hdf_battery_protocol.h:11` |
| `HDF_BATTERY_TEMPLATE_VERSION` | `2U` | `include/hdf_battery_protocol.h:12` |
| `HDF_BATTERY_TEMPLATE_GET_SNAPSHOT` | `1` | `include/hdf_battery_protocol.h:13` |
| `HDF_BATTERY_TEMPLATE_EVENT_CHANGED` | `1U` | `include/hdf_battery_protocol.h:14` |
| `BATTERY_TEMPLATE_CONFIG_VERSION` | `1U` | `include/hdf_battery_config.h:8` |

### 8.2 驱动 moduleName 对照

| 驱动 | moduleName | 定义位置 |
| --- | --- | --- |
| 电池管理器 | `HDF_BATTERY_TEMPLATE_MANAGER` | `src/hdf_battery_manager.c:62` |
| psy 数据源 | `HDF_BATTERY_TEMPLATE_PSY_SOURCE` | `adapter/.../battery_psy_source.c:348` |
| psy 导出桥 | `HDF_BATTERY_TEMPLATE_PSY` | `adapter/.../battery_power_supply.c:155` |
| CW2015 电量计 | `HDF_BATTERY_CW2015` | `driver/fuelgauge/cw2015.c:312` |
| mock 设备 | `HDF_BATTERY_TEMPLATE_MOCK` | `chipset/mock/battery_mock.c:83` |
| SGM41528 | `HDF_SGM41528_TEMPLATE` | `chipset/sgm41528/sgm41528_template.c:127` |

### 8.3 角色与字段掩码

| 角色 | 值 | 可提供字段 |
| --- | --- | --- |
| `BATTERY_TEMPLATE_GAUGE` | 0 | CAPACITY / VOLTAGE / CURRENT / TEMPERATURE / PRESENT / HEALTH（掩码 `0x3f`） |
| `BATTERY_TEMPLATE_CHARGER` | 1 | STATUS / PLUG（掩码 `0xc0`） |

### 8.4 现有 Linux 侧对应关系（本板）

| 职责 | 芯片 | DT 节点 | Linux 驱动 |
| --- | --- | --- | --- |
| 充电管理 | TI BQ25890 | `bq25890@6a` / `ti,bq25890`，i2c0 @ 0x6a | `drivers/power/supply/bq25890_charger.c` |
| 电量计量 + 电压电流采样 | RK817 PMIC 内置 FG | `battery` / `rk817,battery` | `drivers/power/supply/rk817_battery.c` |
| 电池温度 | BQ25890 TS 引脚 | `temperature-source = <&bq25890>` | `bq25890_charger.c` 读 TS，`rk817_battery.c` 取用 |

> 提醒：仓库内存在**两份** `rk817_battery.c`：
> - `device/soc/rockchip/common/vendor/drivers/power/rk817_battery.c` —— **未参与编译**（`CONFIG_VENDOR_RK3566_DRIVER_POWER_SUPPLY_RK817` 未启用，`vendor/drivers/power` 未进入内核树），且不含 gkh.patch 的任何定制
> - 内核树 `drivers/power/supply/rk817_battery.c` —— **实际生效**（`CONFIG_BATTERY_RK817=y`），由 `kernel/linux/patches/linux-5.10/rk3568_patch/gkh.patch` 维护
>
> 修改电量计逻辑请改后者。

---

*本文档 v2 基于 2026-11-10 复核时的代码状态（`hdf.hcs` 修正后）编写，后续修改后需同步更新各条状态标注。*
