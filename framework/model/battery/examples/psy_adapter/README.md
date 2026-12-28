# Linux power_supply 与 HDF 电池框架接入示例

PSY 是 Linux `power_supply` 子系统。现有 Linux 芯片驱动已经能提供属性时，可以让 HDF 通过内核接口读取它们。原生 HDF 驱动已接管芯片时，也可以将 HDF 快照作为只读电池提供给 Linux 消费者。

| 产品需求 | 参考配置 | 数据路径 |
| --- | --- | --- |
| 保留现有 Linux 电量计与充电驱动 | [source.hcs](source.hcs) | Linux `battery` 和 `usb` → HDF 两个角色 → 快照服务 |
| 先迁移充电器，保留 Linux 电量计 | [mixed.hcs](mixed.hcs) | Linux `sc27xx-fgu` + HDF 充电器 → 同一份快照 |
| Linux 组件需要继续访问电池属性 | [export.hcs](export.hcs) | 原生 HDF 设备 → HDF 快照 → Linux `hdf_battery` |

这三个示例都使用观察模式。导入端只读属性，不提供 `BatteryChargerOps.apply` 或 `setEnabled`。导出端没有写属性接口。原有 Linux 供电设备、充电控制者和硬件保护需要根据产品实际情况确认。

## 在主机上运行

在 OpenHarmony 根目录执行。已有 `hc-gen` 时可跳过第一行。

```sh
make -C drivers/hdf_core/framework/tools/hc-gen
python3 drivers/hdf_core/framework/model/battery/examples/run.py --mode psy
```

在电池模块目录可分别运行各场景。

```sh
python3 examples/run.py --mode psy-source
python3 examples/run.py --mode psy-mixed
python3 examples/run.py --mode psy-export
```

运行器编译真实的 [Linux 来源适配器](../../adapter/linux/battery_psy_source.c) 和 [只读导出适配器](../../adapter/linux/battery_power_supply.c)。[主机程序](host/psy_example.c) 模拟 Linux 设备、工作队列与通知，使用 HCB 加载 HDF 驱动，读取实际服务的 V6 快照。测试不会读写主机或开发板的 sysfs。成功时分别输出 `PASS psy-source`、`PASS psy-mixed`、`PASS psy-export`。

## 1. 从 Linux 读入 HDF

### 确认 Linux 设备和属性

在目标板 shell 查看实际提供者，以下命令只读。部分设备只实现部分属性。

```sh
ls /sys/class/power_supply
cat /sys/class/power_supply/battery/uevent
cat /sys/class/power_supply/usb/uevent
```

`supplyName` 使用厂家驱动注册的 `power_supply_desc.name`，例如 `battery`。`onlineSupplyName` 可指向另一个设备，例如 `usb`。适配器调用 `power_supply_get_by_name`、`power_supply_get_property` 和 `power_supply_put`。属性必须在对应的 `desc->properties` 中声明。若厂商只提供自定义 sysfs 文件，需要补充属性映射或编写专用驱动。

### 打开导入选项

```text
CONFIG_POWER_SUPPLY=y
CONFIG_DRIVERS_HDF_BATTERY=y
CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE=y
```

内核还需保留提供原始属性的 Linux 驱动及其设备树节点。构建依赖见 [Kconfig](../../../../../adapter/khdf/linux/model/battery/Kconfig) 与 [Makefile](../../../../../adapter/khdf/linux/model/battery/Makefile)。编译选项决定适配器是否可用，具体加载哪个角色由 HCS 决定。

### 绑定两个角色

[source.hcs](source.hcs) 复用 [示例设备模板](../config/device_info.hcs)。移植时把下列设备节点合入产品已有的 host，保留已有的 `HDF_BATTERY_MANAGER` 和 `HDF_BATTERY_MANAGEMENT`。后者的 `deviceMatchAttr` 应匹配电池档案节点的 `match_attr`。

```hcs
psy_fg :: device {
    device0 :: deviceNode {
        policy = 0;
        priority = 70;
        moduleName = "HDF_BATTERY_PSY_SOURCE";
        deviceMatchAttr = "psy_gauge";
    }
}
psy_chg :: device {
    device0 :: deviceNode {
        policy = 0;
        priority = 70;
        moduleName = "HDF_BATTERY_PSY_SOURCE";
        deviceMatchAttr = "psy_charger";
    }
}
```

同一模块加载两次，通过两个不同的 `deviceMatchAttr` 获取配置。档案使用 `configVersion = 2`，两个 PSY 来源节点使用 `configVersion = 1`。

```hcs
battery {
    match_attr = "example_cell";
    configVersion = 2;
    deviceId = 101;
    gaugeRef = &root.psy_gauge;
    chargerRef = &root.psy_charger;
}
psy_gauge {
    match_attr = "psy_gauge";
    configVersion = 1;
    deviceId = 102;
    role = 0;
    batteryRef = &root.battery;
    fieldMask = 0x3f;
    supplyName = "battery";
    capacityScale = 100;
    invertCurrent = 0;
    pollIntervalMs = 0;
}
psy_charger {
    match_attr = "psy_charger";
    configVersion = 1;
    deviceId = 103;
    role = 1;
    fieldMask = 0xc0;
    supplyName = "battery";
    onlineSupplyName = "usb";
    pluggedType = 2;
    pollIntervalMs = 0;
}
```

电量计读取 `battery` 的六项数据，充电器从 `battery` 取得充电状态，从 `usb` 取得在线状态。状态和连接类型可独立变化，比如 USB 已接入但充电暂停。这里省略充电策略，管理器使用观察模式。

### 如何选择 fieldMask

按位或组合下表中的值。`fieldMask` 必须非零且属于本角色的允许集合。来源适配器当前只支持表内属性，完整协议的其他有效位不能直接填入。

| 位 | Linux 属性 | HDF 字段与单位 | 可用角色 |
| --- | --- | --- | --- |
| `0x01` | `CAPACITY` | `capacityPercent`，0 至 100 | gauge |
| `0x02` | `VOLTAGE_NOW` | `voltageUv`，uV | gauge |
| `0x04` | `CURRENT_NOW` | `currentUa`，uA，充入电池为正 | gauge |
| `0x08` | `TEMP` | `temperatureDeciC`，0.1 °C | gauge 或 charger |
| `0x10` | `PRESENT` | `present`，0 或 1 | gauge |
| `0x20` | `HEALTH` | `health`，经枚举转换 | gauge 或 charger |
| `0x40` | `STATUS` | `status`，经枚举转换 | charger |
| `0x80` | `ONLINE` | `plugged`，离线为 NONE，在线为配置的 `pluggedType` | charger |

- `0x3f` 读取电量计全部六项。`0x17` 只读容量、电压、电流和在位。若电池 NTC 接在充电器，可由充电器提供 `TEMP`，对应 `0xc8` 包含温度、状态与插头类型。
- `0x40` 仅读取 `STATUS`。`0x80` 只读 `ONLINE`，仍需提供非空 `supplyName`，可与 `onlineSupplyName` 同名。
- `pluggedType` 在选中 `0x80` 时必填。`1` 为 AC、`2` 为 USB、`3` 为无线。单一 `ONLINE` 只能映射到一个固定类型，无法推导 SDP、CDP、DCP 或输入电流预算。
- `capacityScale` 默认为 100，部分厂商 FGU 返回千分比时设为 1000。`invertCurrent` 对 gauge 必填，正常符号填 0，放电为正的来源填 1。应实测插拔前后的符号。
- `pollIntervalMs` 必填。0 关闭此适配器的额外定时通知，框架仍按 `battery.samplingPolicy` 采样。非零范围为 1000 至 3600000 ms。通常先用 0，只有确实需要额外刷新时再开启。

### 数据变化与异常

1. 驱动先注册槽位。`prepare` 检查所有需要的 Linux 名称，依赖未就绪时返回 `HDF_ERR_DEVICE_BUSY`，框架按退避策略重试。
2. 收到 `PSY_EVENT_PROP_CHANGED` 时，通知回调只安排工作。工作线程通知框架刷新，无需额外读取芯片。
3. 单属性返回 `-EINVAL`、`-ENODATA` 或 `-EOPNOTSUPP` 时跳过该字段。其他读取错误会让该角色本轮失败。全部字段缺失时本轮返回 `HDF_ERR_NOT_SUPPORT`。
4. 示例模拟延迟注册、重复通知、USB 上线和温度缺失。最后容量为真实的 0%，`validMask = 0xf7`，只缺温度。HDF 单字段查询仍可读取容量，HDI 整包查询和回调还需满足其必需字段要求。

## 2. 混合接入

[mixed.hcs](mixed.hcs) 保留模板中的 HDF USB 充电器，将电量计的加载节点换成 `HDF_BATTERY_PSY_SOURCE`，同时更新 `battery.gaugeRef`。示例中的 `legacy_fgu` 使用 ID 104，原模板电量计的配置没有被加载。产品中可以直接移除不再使用的设备配置。

示例假设 `sc27xx-fgu` 的 `CAPACITY` 为千分比，653 转为 65%。`fieldMask = 0x17` 排除了温度和健康状态。原生充电器提供 USB 类型和输入预算。`plan=1 applied=unknown` 表示观察策略计算出了计划，充电器写次数仍为零。

`pollIntervalMs = 30000` 用于演示额外刷新。测试显式触发一次定时回调，检查重排定时任务并验证属性读取发生在下一次统一采样。主机不会实际等待 30 秒。

如果产品需要反过来保留原生 HDF 电量计并使用 Linux 充电器，可保留原生 gauge 加载节点，仅选用 `source.hcs` 中的 `psy_charger` 和对应引用。PSY 充电器不能提供可写执行后端，应由已有的控制者继续管理充电。

## 3. 向 Linux 导出 HDF 快照

[export.hcs](export.hcs) 在现有 HDF 电量计和充电器基础上增加一个导出节点。产品需启用下列选项，并保留实际采样设备。

```text
CONFIG_POWER_SUPPLY=y
CONFIG_DRIVERS_HDF_BATTERY=y
CONFIG_DRIVERS_HDF_BATTERY_PSY=y
```

```hcs
psy_export :: device {
    device0 :: deviceNode {
        policy = 0;
        priority = 90;
        moduleName = "HDF_BATTERY_PSY";
    }
}
```

导出模块不占 gauge 或 charger 槽位，无需 `deviceId` 和 `deviceMatchAttr`。它注册名为 `hdf_battery` 的只读 Linux 电池，向管理器注册一名观察者。快照变化后，工作队列调用 `power_supply_changed`。

```sh
cat /sys/class/power_supply/hdf_battery/uevent
cat /sys/class/power_supply/hdf_battery/capacity
cat /sys/class/power_supply/hdf_battery/current_now
cat /sys/class/power_supply/hdf_battery/status
```

导出支持 `CAPACITY`、`VOLTAGE_NOW`、`CURRENT_NOW`、`TEMP`、`PRESENT`、`HEALTH` 和 `STATUS`。读取走缓存。缺字段返回 `-ENODATA`，不支持的属性返回 `-EINVAL`，快照过期等其他读取错误映射为 `-EIO`。导出没有 `ONLINE`、控制写入或自定义属性。

## 4. 产品核对

- 每个角色只有一个所有者。若已加载原生 UMP9620，不要再加载 PSY gauge。编译了 `PSY_SOURCE` 并不表示已经加载对应设备。
- 两个方向可按需选择，但 `supplyName` 和 `onlineSupplyName` 禁止设置为 `hdf_battery`，也要排查经过其他聚合电源形成的间接回环。导出模块只应加载一次。
- `HDF_BATTERY_PSY` 提供整份电池快照的只读兼容视图。SC8960x 自己的 Linux 充电器兼容接口有独立的控制权约束，见 [SC8960x 接入说明](../../driver/charger/sc8960x-charger/SC8960X_PORTING.md)。
- HDI 走 HDF 服务时，产品还要单独启用 `drivers_peripheral_battery_hdf_backend`。HDI 不需要先导出 Linux 电池。现有 HDF 后端的整包数据要求见 [battery_interface_impl.cpp](../../../../../../peripheral/battery/interfaces/hdi_service/src/battery_interface_impl.cpp)。
- 这些 HCS 入口用于独立演示。合入产品时复用已有的 host 和管理节点，按实际设备名称和属性修改。不要把模板充电上限、模拟驱动和 [主机测试桩](../../test/mock/include/linux) 加入实板镜像。
