# Wukong100 HDF 电池 HDI 设备访问与事件记录

Wukong100 的电池 HDI 运行在 `power_host`。HDF 构建通过字符设备 `/dev/hdf_battery` 读取电池快照和订阅状态变化。设备节点需要同时满足属组访问权限和 SELinux 策略。[用户态 HDF 配置](../../../../../vendor/revoview/wukong100/hdf_config/uhdf/device_info.hcs) · [内核 HDF 配置](../../../../../vendor/revoview/wukong100/hdf_config/khdf/device_info/device_info.hcs)

## 设备节点与 SELinux 改动

Wukong100 上由 `ueventd` 处理内核设备创建事件，创建节点并应用权限。Linux 适配层的 `OsalRegisterCdev()` 忽略传入的 `mode`，因此这里用 `ueventd.config` 设置节点的属组和模式。[字符设备注册](../../../adapter/khdf/linux/osal/src/osal_cdev.c) · [设备节点创建](../../../../../base/startup/init/ueventd/ueventd_device_handler.c)

| 文件 | 改动及用途 |
| --- | --- |
| [ueventd/etc/ueventd.config](../../../../../base/startup/init/ueventd/etc/ueventd.config) | 增加单节点规则。由 `ueventd` 将属主设为 `root`，属组设为 `power_host`，权限设为 `0660`。 |
| [battery/public/file.te](../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/public/file.te) | 声明字符设备使用的 SELinux 类型 `dev_hdf_battery`，归入 `dev_attr`。 |
| [battery/public/file_contexts](../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/public/file_contexts) | 为 `/dev/hdf_battery` 配置专用标签 `u:object_r:dev_hdf_battery:s0`。 |
| [battery/vendor/power_host.te](../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/vendor/power_host.te) | 授权 `power_host` 域打开字符设备并执行快照读取和事件监听所需的 HDF ioctl。 |
| [battery/system/ueventd.te](../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/system/ueventd.te) | 新增文件，允许 `ueventd` 检查节点、设置属性、应用 SELinux 标签和删除节点。 |

`ueventd.config` 增加的设备权限规则。

```text
/dev/hdf_battery 0660 0 power_host
```

`public/file.te` 和 `public/file_contexts` 分别增加以下内容。

```text
type dev_hdf_battery, dev_attr;
```

```text
/dev/hdf_battery                                               u:object_r:dev_hdf_battery:s0
```

`vendor/power_host.te` 和 `system/ueventd.te` 分别增加以下授权。

```text
allow power_host dev_hdf_battery:chr_file { getattr ioctl open read write };
allowxperm power_host dev_hdf_battery:chr_file ioctl { 0x6201 0x6202 0x6203 0x6204 0x6205 0x6206 };
```

```text
allow ueventd dev_hdf_battery:chr_file { getattr relabelto setattr unlink };
```

HDF 通用传输层使用 `O_RDWR` 打开节点，因此需要字符设备的 `read` 和 `write` 权限。电池服务通过 `HDF_WRITE_READ` 分发快照、管理状态和设置充电限值请求。提交的限值由内核 HDF 管理回路执行。 [HDF 用户态传输](../../core/adapter/syscall/src/hdf_syscall_adapter.c) · [电池服务命令分发](src/hdf_battery_service.c)

| ioctl | HDF 命令 | 用途 |
| --- | --- | --- |
| `0x6201` | `HDF_WRITE_READ` | 发送服务请求并接收回复 |
| `0x6202` | `HDF_READ_DEV_EVENT` | 从队列读取设备事件 |
| `0x6203` | `HDF_LISTEN_EVENT_START` | 开始监听 |
| `0x6204` | `HDF_LISTEN_EVENT_STOP` | 停止监听 |
| `0x6205` | `HDF_LISTEN_EVENT_WAKEUP` | 唤醒事件等待 |
| `0x6206` | `HDF_LISTEN_EVENT_EXIT` | 通知事件监听退出 |

命令号来自 [hdf_io_service.h](../../../interfaces/inner_api/core/hdf_io_service.h)。

## HDI 构建与电池事件

- `BUILD.gn` 让两个构建共用 `battery_interface_impl.cpp`。`drivers_peripheral_battery_hdf_backend=true` 生成 `BATTERY_USE_HDF_BACKEND` 宏，并编入 `hdf_battery_provider.cpp` 和 `hdf_battery_backend.cpp`。默认构建使用原有 sysfs 和 Netlink uevent 路径。[BUILD.gn](../../../../peripheral/battery/interfaces/hdi_service/BUILD.gn) · [Linux 事件线程](../../../../peripheral/battery/interfaces/hdi_service/src/battery_thread.cpp)
- `battery_interface_impl.h` 和 `battery_interface_impl.cpp` 通过 HDF 快照实现基础 Getter、`GetBatteryInfo()` 和 `batteryCallback_->Update()`，接管回调的注册、注销及客户端退出处理。原独立实现文件 `battery_interface_hdf_impl.cpp` 的功能合并到共用实现文件。[共用头文件](../../../../peripheral/battery/interfaces/hdi_service/include/battery_interface_impl.h) · [共用实现](../../../../peripheral/battery/interfaces/hdi_service/src/battery_interface_impl.cpp)
- `hdf_battery_backend.h` 和 `hdf_battery_backend.cpp` 让回调接收端返回投递结果，投递失败可由后续事件或周期读取重试。Provider 通过 `/dev/hdf_battery` 注册内核事件监听，收到 `HDF_BATTERY_EVENT_CHANGED` 后由 Backend 重新读快照。[Provider](../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_provider.cpp) · [Backend](../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_backend.cpp)

USB 插拔时，PMIC Type-C extcon 通知触发 `BatteryChanged()` 并安排重新采样。SC8960x 通过 `VBUS_GD` 确认充电输入，电池服务通过 `HdfDeviceSendEvent()` 通知 HDI。HDI 读取最新快照，等到 SOC 等关键字段有效后调用 `Update()`。extcon 监听未建立时，电池管理器仍会周期采样。[Type-C 通知](adapter/linux/sc8960x_typec.c) · [SC8960x 状态读取](driver/charger/sc8960x-charger/sc8960x_hdf.c) · [采样调度](adapter/linux/battery_platform.c) · [HDF 事件发布](src/hdf_battery_service.c)

首版覆盖电量、充电状态和插入类型等电池快照字段。HDF 分支的 `BatteryInfo.uevent` 为空，依赖此字段的 `BATTERY_UNDER_VOLTAGE` 等厂商事件及其关机、重启动作仍由 Linux 分支解析。[HDI 快照转换](../../../../peripheral/battery/interfaces/hdi_service/src/battery_interface_impl.cpp) · [Linux 事件配置](../../../../peripheral/battery/interfaces/hdi_service/profile/battery_config.json)

## 内核 HDF 模块与目标架构

HDI 通过内核电池服务读取快照和订阅事件。设备管理器负责调用已注册的采样操作，充电管理模块通过 SC8960x 执行后端下发充电计划。

| 图中模块 | 当前实现 | 待改造事项 |
| --- | --- | --- |
| BatteryDriverService | [hdf_battery_service.c](src/hdf_battery_service.c) 校验请求版本，分发快照查询、管理状态查询和限值设置，并发布 HDF 变化事件。[hdf_battery_manager.c](src/hdf_battery_manager.c) 调度采样、合成和缓存快照。 | 充电限值通过内核 HDF 服务提交。 |
| BatteryDeviceManager | [battery_device_manager.c](src/battery_device_manager.c) 按角色维护一个计量器和一个充电器。充电器的采样、反馈和执行能力都绑定到同一个充电器槽位，设备就绪后由同一注册上下文提交能力。 | 仅槽位所有者可以注册其充电能力。控制模式下，注销会在移除执行回调前尝试停充。 |
| BatteryConfigParser 与 HDF Battery Config | Wukong100 的 HCS 声明 `battery`、`fgu`、`charger`，由解析器读取共享电池档案和设备实例参数。 | 私有校准和充电策略由对应的头文件提供，硬件资源继续由 Linux 平台适配获取。 [HCS 解析器](config/battery_config_parser.c) · [产品 HCS](../../../../../vendor/revoview/wukong100/hdf_config/khdf/battery/battery.hcs) |
| DeviceDriver | [SC8960x](driver/charger/sc8960x-charger/sc8960x_hdf.c) 与 [UMP9620](driver/fuelgauge/ump9620_fgu_hdf.c) 分别注册 `BATTERY_CHARGER` 和 `BATTERY_GAUGE`。SC8960x 通过 HDF I²C 访问充电芯片。UMP9620 计量驱动通过 [平台适配](adapter/linux/ump9620_fgu_platform.c) 获得设备树参数、电池检测 GPIO、eFuse 和 PMIC 寄存器访问。 | 真机核对 FGU 上电、首次 SOC 和插拔。 |
| BatteryPsyAdapter | [battery_psy_source.c](adapter/linux/battery_psy_source.c) 可将 Linux power_supply 数据读入 HDF 快照。SC8960x 的 [PSY 兼容入口](adapter/linux/sc8960x_psy.c) 属于 Linux 适配层。 | Wukong100 启用 `managedCharging=1`，由 HDF 充电后端写入充电策略。配置 `0` 或省略该属性时，SC8960x 注册 Linux 兼容入口，HDF 管理层可读取反馈。 |
| BatteryExpansion | [battery_expansion.c](src/battery_expansion.c) 接收采样快照，向设备管理器读取充电器反馈，调用 [battery_charge_controller.c](src/battery_charge_controller.c) 计算计划，再经设备管理器调用 SC8960x。 | Wukong100 使用 UMP9620 SOC 和固定 20 ℃。实际电池过热检测需要有效的温度采样源。 |

Wukong100 的编译时配置启用 `managedCharging`，要求编入电池管理。此模式跳过 SC8960x PSY 注册，`hdf_sc8960x` 诊断服务拒绝直接设置限值、充电使能、电源路径和喂狗。驱动初始化成功后打印 `SC8960x charge control=HDF`。[SC8960x 配置](driver/charger/sc8960x-charger/sc8960x_config.h) · [SC8960x 入口](driver/charger/sc8960x-charger/sc8960x_hdf.c)

## 验证状态

主机传输测试覆盖回调投递失败后重试。HDI 单测中的两个 Linux 实现内部用例增加了编译条件。[传输测试](test/host/transport_test.cpp) · [HDI 单测](../../../../peripheral/battery/interfaces/hdi_service/test/unittest/src/hdi_interface_test.cpp)

两种 HDI 分支已通过 Wukong100 ARM64 编译链接，主机快照和事件传输测试通过。`ueventd.config`、SELinux 策略和文件标签已通过构建。真机待核对的结果包括 `ls -lZ /dev/hdf_battery` 显示属主和属组为 `root:power_host`、模式为 `0660`、标签为 `u:object_r:dev_hdf_battery:s0`，以及 USB 插拔后 HDI 回调收到新的插入类型和充电状态。
