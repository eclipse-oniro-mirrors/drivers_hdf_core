# HDF 电池驱动可运行示例

已有 Linux 电池驱动的产品可以先看 [PSY Adapter 接入示例](psy_adapter/README.md)，包含 Linux 双角色导入、混合接入、HDF 快照只读导出三种配置。

这里有两个可以一起运行的 HDF 驱动。充电器演示同步就绪和执行读回，电量计演示延迟准备、单位转换和部分采样。想接入真实芯片，可对照 [充电器与电量计移植指南](../doc/BATTERY_DRIVER_PORTING_GUIDE.md) 逐步替换。

**运行范围**　主机程序只访问内存中的虚拟寄存器。它使用框架本身的 HCS 解析、设备注册、管理策略、调度器、服务 Dispatch 和 SBuf 编解码。HDF 加载过程、时钟、工作队列、PM 通知和事件接收端由主机模拟。示例没有接入产品 Kbuild 或板级 HCS，运行时不访问 I2C、PMIC、HDI 进程或 BatteryService。

## 运行

在 Linux 上准备完整 OpenHarmony 源码、Python 3、GCC、pthread 和 GCC 配套的 ASan、UBSan 运行库。使用仓库内的 `hc-gen` 时，如尚未生成，还需要 Make 和支持 C++14 的 C++ 编译器。

在 OpenHarmony 根目录运行，已有 `hc-gen` 时可以跳过第一行。

```sh
make -C drivers/hdf_core/framework/tools/hc-gen
python3 drivers/hdf_core/framework/model/battery/examples/run.py
```

在 `drivers/hdf_core/framework/model/battery` 目录内可以选择单个场景，也可以一起运行。

```sh
python3 examples/run.py --mode observe
python3 examples/run.py --mode control
python3 examples/run.py --mode psy
python3 examples/run.py
```

[运行脚本](run.py) 优先使用环境变量 `HC_GEN` 指定的可执行文件，再查找 `framework/tools/hc-gen/build/hc-gen` 和 `PATH`。HCB、目标文件和可执行程序都放在临时目录，退出后自动清理。每个场景使用独立进程。成功时会输出 `PASS` 和场景名，任意断言失败都会使脚本以非零状态退出。

| 参数 | HCS 入口 | 预期行为 |
| --- | --- | --- |
| `observe` | [config/hdf.hcs](config/hdf.hcs) | 标准策略计算计划，全程断言充电器写次数为 0。满充候选期间电量保持 95%。 |
| `control` | [host/control_sim.hcs](host/control_sim.hcs) | 在相同配置上覆盖控制模式和档案确认位。只改内存寄存器，验证限流、停充、故障恢复和 95% 到 100% 满充校准。 |
| `both` | 依次加载上述两个入口 | 比较同一组输入在两种模式下的结果。 |
| `psy-source` | [source.hcs](psy_adapter/source.hcs) | 将 Linux 电池属性和 USB 在线状态导入 HDF。 |
| `psy-mixed` | [mixed.hcs](psy_adapter/mixed.hcs) | Linux FGU 与 HDF 充电器共用管理器。 |
| `psy-export` | [export.hcs](psy_adapter/export.hcs) | 将 HDF 快照导出为 Linux 只读电池。 |
| `psy` | 上述三个 PSY 场景 | 验证两个适配方向及混合接入。 |
| `all`（默认） | 全部五个场景 | 同时运行驱动模板与 PSY 示例。 |

> `host/control_sim.hcs` 只用于主机模拟。示例中的电池档案、地址、ID、电流、电压及温度阈值均为虚构测试值。不要将示例根节点、控制覆盖文件或虚拟驱动加入产品。

## 读一段输出

以下为 `control` 选取的几行。`next` 是调度器返回的模拟毫秒数，程序会推进时钟，无需实际等待。

```text
prepare            ready=1 next=1000ms plan=0 applied=off input=0uA
discharge          ready=2 next=5000ms plan=0 applied=off input=0uA
power not good     ready=2 next=300ms plan=0 applied=off input=0uA
USB attached       ready=2 next=300ms plan=1 applied=on input=500000uA
limit 375mA        ready=2 next=300ms plan=1 applied=on input=350000uA
gauge I/O error    ready=1 next=500ms plan=0 applied=off input=0uA
cell removed       ready=2 next=5000ms plan=0 applied=off input=0uA
real zero          ready=2 next=1000ms plan=1 applied=on input=500000uA
```

- `ready` 统计成功采样的外设槽位。电芯取走时电量计仍能检测在位信号，因此 `ready=2` 与 `present=0` 可以同时出现。
- `next` 受事件复查、正常周期、准备退避和异常重试共同影响。插线后的 300 ms 用于复查输入。
- `plan` 对应 `requested.enable`。`applied` 表示已确认的使能状态，`unknown` 表示没有确认值。观察模式下允许出现 `plan=1 applied=unknown`。
- `input` 取自 `applied.inputCurrentUa`，表示回读的输入电流限值。源端只允许 500 mA，用户再请求上限 375 mA，虚拟芯片按 50 mA 步进向下取整得到 350 mA。实际电池电流另见 `snapshot.currentUa`。

## 跟着代码走一遍

| 关注点 | 从这里开始 | 观察结果 |
| --- | --- | --- |
| HCS 与驱动关联 | [device_info.hcs](config/device_info.hcs)、[battery.hcs](config/battery.hcs)、`LoadDevice` | `moduleName` 选择入口，`deviceMatchAttr` 找到属性节点。重复注册相同角色返回 `HDF_ERR_DEVICE_BUSY`。 |
| 电量计 | [上下文](fuelgauge_template/fuelgauge_template.h)、[GaugeInit / GaugePrepare / GaugeRead](fuelgauge_template/fuelgauge_template.c) | 等待第一次转换期间仅有充电器字段。随后 653 千分比显示为 65%，剩余容量为 1959000 uAh。 |
| 充电器 | [上下文](charger_template/charger_template.h)、[ChargerRead / ChargerApply](charger_template/charger_template.c) | 已接 USB 但 power-good 无效时禁止充电。恢复后才获得可用输入能力。 |
| 采样与服务 | [Step / ReadService / SubmitLimit](host/example_test.c) | 一个调度周期读一次设备。请求快照读缓存，提交限值后等下一轮才能看执行结果。 |
| 字段缺失 | `invalid SOC`、`gauge I/O error`、`cell removed`、`real zero` | 分别验证无效容量、整轮电量计读失败、确认无电池、真实 0%。 |
| 故障与温度 | `fault`、`hot`、`hysteresis`、`cooled` | 芯片故障可否决计划。温度 46 °C 触发保护，44 °C 仍保持保护，25 °C 恢复。 |
| 停充读回 | `TestReadbackFailure`（仅控制场景） | 首次写入被忽略，框架发现读回不符，补发停充并锁定。解除用户请求后仍保持停充，拔出再接入后恢复。 |
| 休眠与满充 | `resume`、`full candidate`、`recheck`、`full confirmation` | 唤醒先清旧快照。短周期复查不会让满充提前确认。 |
| 资源释放 | `main` 末尾的 `Release` 和 `gauge only` | 管理退出后检查停充，卸载充电器后电量计仍有数据，最后一个设备退出后停止轮询。 |

## 扩展示例

[TestSamples](host/example_test.c) 中的 `source role` 和 `sink role` 演示如何增加一个场景。USB 仍连接时，本机先切到供电方向，下一轮恢复受电模式。修改寄存器和上报事件都发生在两次 `Step` 之间。

```c
charger->registers.sink = false;
assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_INPUT_CHANGED) == HDF_SUCCESS);
assert(!Step("source role").requested.enable);
assert(!charger->registers.enabled);
charger->registers.sink = true;
assert(BatteryReportEvent(BATTERY_CHARGER, charger, BATTERY_EVENT_INPUT_CHANGED) == HDF_SUCCESS);
assert(Step("sink role").requested.enable);
```

新增场景后同时运行两种模式。修改 HCS 时间、步进或设备 ID 时，也要对照测试里现有的精确断言。主机程序使用 `assert` 执行并验证接口调用，请保留脚本的断言设置。若要验证 HDI 对部分快照和 Mock 的处理，在模块目录运行 `python3 test/host/run.py`。完整入口还会运行管理、SC8960x 和 HDI 传输测试，需要 G++ 和仓库路径下的 `hc-gen`。
