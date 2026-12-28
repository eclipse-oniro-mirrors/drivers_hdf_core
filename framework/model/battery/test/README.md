# HDF 电池主机测试

所有命令在 `drivers/hdf_core/framework/model/battery` 目录执行。需要完整 OpenHarmony 源码、Python 3、GCC、G++、ASan 和 UBSan。若尚未编译仓库的 HCS 工具，先在源码根目录执行 `make -C drivers/hdf_core/framework/tools/hc-gen`。

## 运行与复测

```sh
python3 test/host/run.py
python3 test/host/run.py --module core
python3 test/host/run.py --module fgu --module devices
python3 test/host/run.py --list
python3 test/host/run.py --case fgu.CounterWrapUp --repeat 3
python3 test/host/run.py --module charger
python3 test/host/run.py --module config --module manager --module mock --module protocol --module scapi
python3 test/host/run.py --case mock.OccupiedCharger --repeat 3
python3 test/host/run.py --case mock.ObserverDrain --repeat 100
python3 test/host/run.py --module examples --example-mode psy
python3 test/host/run.py --report-dir /tmp/battery-results
```

[统一入口](host/run.py) 默认运行所有模块。可以多次指定 `--module`。独立 C 用例的名称由测试二进制枚举，因此列出这些用例也需要编译。每条新增用例单独启动一个进程，重复运行复用二进制和 HCB。断言失败后继续执行剩余进程，最终以非零状态退出。原有脚本仍按各自内部的断言和退出规则执行。

| 模块 | 粒度 | 内容 |
| --- | --- | --- |
| [algorithm](host/algorithm_test.c) | 10 条独立用例 | 容量全量程换算、OCV 插值与非法表、采样新鲜度、冷热迟滞、输入预算、预充退出和满充重充 |
| [fgu](host/ump9620_fgu_test.c) | 34 条独立用例 | 原生 UMP9620 驱动，覆盖启动校准、ADC、计数、保存、插拔、满充、休眠及恢复 |
| [devices](host/device_matrix_test.c) | 10 条独立用例 | 空槽、两种加载顺序、重复设备、依赖等待、单角色错误、设备移除和重绑 |
| [config](host/config_params_test.c) | 21 条独立用例 | HCS 身份、引用、总线、OCV、档案、控制权限及新旧策略校验 |
| [manager](host/manager_params_test.c) | 20 条独立用例 | 槽位、回调、查询、短缓冲区、过期数据、调度及事件参数 |
| [mock](host/mock_lifecycle_test.c) | 16 条独立用例 | 测试专用 Mock 驱动加载释放、分配失败、竞争回滚、双角色采样与观察者并发注销 |
| [protocol](host/protocol_negative_test.c) | 22 条独立用例 | 真实服务 Dispatch、V2 至 V6 逐字节截断、未来版本前缀兼容、越界字段及限流命令 |
| [scapi](host/sc8960x_api_test.c) | 23 条独立用例 | 芯片公开 API、探测回滚、故障锁存、限值与位域、写失败、休眠和看门狗 |
| [examples](../examples/README.md) | 1 个脚本套件 | 虚拟驱动观察与控制模式、PSY 导入及导出 |
| [management](host/management_test.c) | 1 个组合套件 | 管理、调度、PSY 兼容来源、HCS、Kbuild、观察者与服务并存时的投递重试 |
| [charger](host/sc8960x_test.c) | 1 个组合套件 | SC8960x，含普通和 Type-C 两种编译变体、CDP 弱输入、限流计划逐次 I2C 故障注入 |
| [transport](host/transport_test.cpp) | 1 个组合套件 | HDI 的 Provider、Backend、适配器、SBuf、事件和重连 |

`--report-dir` 生成 `index.html`、`results.json` 和 `junit.xml`。同一目录的同名报告会被覆盖。一次全量运行汇总 156 条独立用例和 4 个组合套件。每次重复单独计数。套件内的参数组合、故障注入点和日志中的 PASS 行不重复累计。源文件编译或 HCS 生成失败时先排查终端错误。

[公共构建模块](host/host_build.py) 集中管理编译参数、头文件路径、HCS 编译与 SBuf 后端，编译产物在退出时自动清理。`HC_GEN` 可指定工具路径。原先的 `run_management.py`、`run_sc8960x.py`、`run_transport.py` 分别改用 `--module management`、`--module charger`、`--module transport`。示例入口 `examples/run.py` 转发到同一运行器。

## CI 与板级验证

仅对框架执行回归时，使用 `python3 test/host/run.py --module core --report-dir /tmp/battery-core`。该组包含算法、配置、管理器、Mock、协议和芯片 API 共 112 条独立用例，使用仓内测试 HCS 和真实驱动代码。需要 HDF 源码、主机工具和 `third_party/bounds_checking_function`，无需 Wukong100 产品仓或电池 HDI 仓。CI 可读取报告目录的 `junit.xml` 和进程退出码。

完整回归需要 Wukong100 产品 HCS、板级 defconfig、P7885 内核补丁和配套电池 HDI 源码。`management` 套件检查板级配置、产品曲线和 Kbuild 目标。若已生成内核配置，可在 OpenHarmony 根目录额外核对实际编译选项。

```sh
python3 drivers/hdf_core/framework/model/battery/test/host/run.py --module management \
    --kernel-config out/wukong100/kernel/OBJ/linux-6.6/.config
```

该检查针对 Wukong100 原生 HDF 方案。要求框架、UMP9620、SC8960x 和 VBUS 内建，并拒绝同时启用 Linux SC8960x 驱动。PSY 导入按需启用。

## 测试边界

- [主机测试桩](mock/include) 只定义测试使用的 Linux 和 HiLog 接口。它们仅由主机编译器引入，不参与内核编译。工作队列由测试显式触发，观察者并发测试用线程屏障同步，真实内核调度与硬件时序还需上板检查。
- `algorithm`、`config`、`manager`、`mock`、`protocol`、`scapi` 使用 [独立 HCS](host/fixtures.hcs)。其中故意包含能编译成 HCB 但应由驱动拒绝的节点。该文件仅供主机测试。分配失败通过测试二进制的链接选项 `--wrap=OsalMemCalloc` 注入。
- `mock` 链接 [测试专用 Mock 驱动](mock/battery_mock.c)。HDI 启动时空槽位的默认数据切换仍由 `transport` 测试。
- `scapi.LegacySelectorEdges` 记录兼容接口的当前编码。OVP 请求恰好 5500 或 6500 mV 时选择档位 3，单独设置 VREG 为 4440 mV 后软件解码为 4304 mV。此用例用于跟踪兼容行为，实际电气阈值需要结合芯片资料和实测确认。托管充电的整组限值另由 `scapi.BoardCeilings` 校验。
- [主机入口](host/native_test.c) 通过真实 HDF 入口初始化原生电量计，从 Wukong100 产品 HCB 取得设备属性，通过管理器读取样本。时钟由测试控制，`Advance` 手动触发一轮采样。休眠一小时等场景使用模拟时间。
- [模拟 PMIC](host/ump9620_mock.c) 以寄存器为边界，模拟 eFuse、RTC、在位检测、库仑计和用户区。测试使用已知校准值和 Wukong100 的 5108 mAh 档案。产品曲线、采样电阻或校准策略发生变化时，需要重新核对预期值。
- [充电器故障测试](host/sc8960x_test.c) 先测量一次正常限流变更的传输次数，再对采样后各次传输分别注入一次失败。检查充电位、系统供电路径、故障锁定、停充确认以及重新接入恢复。两种变体的注入点可能相同。
- 主机使用内存寄存器，不访问实物。保留 ASan、UBSan 和 C 断言，沿用原主机套件关闭 LeakSanitizer 的设置。实板 SOC 精度、实际充电电流、温度保护与长时间功耗需要单独测量。
