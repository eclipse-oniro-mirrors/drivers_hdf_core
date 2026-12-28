# Wukong100 HDF 电池 HDI 设备访问与事件通知

Wukong100 的电池 HDI 运行在 `power_host`。HDF 构建通过字符设备 `/dev/hdf_battery` 读取电池快照和订阅状态变化。设备节点需要同时满足属组访问权限和 SELinux 策略。[用户态 HDF 配置](../../../../../../vendor/revoview/wukong100/hdf_config/uhdf/device_info.hcs) · [内核 HDF 配置](../../../../../../vendor/revoview/wukong100/hdf_config/khdf/device_info/device_info.hcs)

## 设备节点与 SELinux 改动

Wukong100 上由 `ueventd` 处理内核设备创建事件，创建节点并应用权限。Linux 适配层的 `OsalRegisterCdev()` 忽略传入的 `mode`，因此这里用 `ueventd.config` 设置节点的属组和模式。[字符设备注册](../../../../adapter/khdf/linux/osal/src/osal_cdev.c) · [设备节点创建](../../../../../../base/startup/init/ueventd/ueventd_device_handler.c)

| 文件 | 改动及用途 |
| --- | --- |
| [ueventd/etc/ueventd.config](../../../../../../base/startup/init/ueventd/etc/ueventd.config) | 增加单节点规则。由 `ueventd` 将属主设为 `root`，属组设为 `power_host`，权限设为 `0660`。 |
| [battery/public/file.te](../../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/public/file.te) | 声明字符设备使用的 SELinux 类型 `dev_hdf_battery`，归入 `dev_attr`。 |
| [battery/public/file_contexts](../../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/public/file_contexts) | 为 `/dev/hdf_battery` 配置专用标签 `u:object_r:dev_hdf_battery:s0`。 |
| [battery/vendor/power_host.te](../../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/vendor/power_host.te) | 授权 `power_host` 域打开字符设备并执行快照读取和事件监听所需的 HDF ioctl。 |
| [battery/system/ueventd.te](../../../../../../base/security/selinux_adapter/sepolicy/ohos_policy/drivers/peripheral/battery/system/ueventd.te) | 新增文件，允许 `ueventd` 检查节点、设置属性、应用 SELinux 标签和删除节点。 |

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

HDF 通用传输层使用 `O_RDWR` 打开节点，因此需要字符设备的 `read` 和 `write` 权限。电池服务通过 `HDF_WRITE_READ` 分发快照、管理状态和设置充电限值请求。提交的限值由内核 HDF 管理回路执行。 [HDF 用户态传输](../../../core/adapter/syscall/src/hdf_syscall_adapter.c) · [电池服务命令分发](../src/hdf_battery_service.c)

| ioctl | HDF 命令 | 用途 |
| --- | --- | --- |
| `0x6201` | `HDF_WRITE_READ` | 发送服务请求并接收回复 |
| `0x6202` | `HDF_READ_DEV_EVENT` | 从队列读取设备事件 |
| `0x6203` | `HDF_LISTEN_EVENT_START` | 开始监听 |
| `0x6204` | `HDF_LISTEN_EVENT_STOP` | 停止监听 |
| `0x6205` | `HDF_LISTEN_EVENT_WAKEUP` | 唤醒事件等待 |
| `0x6206` | `HDF_LISTEN_EVENT_EXIT` | 通知事件监听退出 |

命令号来自 [hdf_io_service.h](../../../../interfaces/inner_api/core/hdf_io_service.h)。

## HDI 构建与电池事件

- `BUILD.gn` 让两个构建共用 `battery_interface_impl.cpp`。`drivers_peripheral_battery_hdf_backend=true` 生成 `BATTERY_USE_HDF_BACKEND` 宏，并编入 `hdf_battery_provider.cpp`、`hdf_battery_backend.cpp` 和 `hdf_battery_data_adapter.cpp`。默认构建使用原有 sysfs 和 Netlink uevent 路径。[BUILD.gn](../../../../../peripheral/battery/interfaces/hdi_service/BUILD.gn) · [Linux 事件线程](../../../../../peripheral/battery/interfaces/hdi_service/src/battery_thread.cpp)
- `battery_interface_impl.h` 和 `battery_interface_impl.cpp` 通过 HDF 快照实现基础 Getter、`GetBatteryInfo()` 和 `batteryCallback_->Update()`，接管回调的注册、注销及客户端退出处理。[共用头文件](../../../../../peripheral/battery/interfaces/hdi_service/include/battery_interface_impl.h) · [共用实现](../../../../../peripheral/battery/interfaces/hdi_service/src/battery_interface_impl.cpp)
- `hdf_battery_backend.h` 和 `hdf_battery_backend.cpp` 让回调接收端返回投递结果，投递失败可由后续事件或周期读取重试。Provider 通过 `/dev/hdf_battery` 注册内核事件监听，收到 `HDF_BATTERY_EVENT_CHANGED` 后由 Backend 重新读快照。[Provider](../../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_provider.cpp) · [Backend](../../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_backend.cpp)

USB 插拔时，PMIC Type-C extcon 通知通过 `BatteryReportEvent()` 报告事件 并安排重新采样。SC8960x 通过 `VBUS_GD` 确认充电输入，电池服务通过 `HdfDeviceSendEvent()` 通知 HDI。HDI 读取最新快照，等到 SOC 等关键字段有效后调用 `Update()`。extcon 监听未建立时，电池管理器仍会周期采样。[Type-C 通知](../adapter/linux/sc8960x_typec.c) · [SC8960x 状态读取](../driver/charger/sc8960x-charger/sc8960x_hdf.c) · [采样调度](../adapter/linux/battery_platform.c) · [HDF 事件发布](../src/hdf_battery_service.c)

首版覆盖电量、充电状态和插入类型等电池快照字段。HDF 分支的 `BatteryInfo.uevent` 为空，依赖此字段的 `BATTERY_UNDER_VOLTAGE` 等厂商事件及其关机、重启动作仍由 Linux 分支解析。[HDI 快照转换](../../../../../peripheral/battery/interfaces/hdi_service/src/battery_interface_impl.cpp) · [Linux 事件配置](../../../../../peripheral/battery/interfaces/hdi_service/profile/battery_config.json)

## 协议兼容与发布

[共享协议头](../include/protocol/hdf_battery_protocol.h) 定义内核与 HDI 间的 SBuf 编码。原驱动头文件路径只转发到该文件。修改协议时需同步审查 [HDI Provider](../../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_provider.cpp)，在两个仓库的 PR 中互相注明依赖的提交版本，特别注意新增命令所需的最低内核版本。

| 请求版本前缀 | 回复扩展 |
| --- | --- |
| `2` | 基础快照、序列号和时间戳 |
| `2,3` | 平均电流、满容量和电池技术 |
| `2,3,4` | 剩余容量 |
| `2,3,4,5` | 输入电流和电压上限 |
| `2,3,4,5,6` | 每个外设槽位的 ID、状态和能力 |

客户端使用 `BatteryWriteSnapshotRequest()` 从 V2 按顺序写入支持的版本。服务端按双方共有的完整前缀编码回复，允许较新的客户端在已知前缀之后继续追加版本。缺少中间版本、顺序错误或已知版本字段截断均返回 `HDF_ERR_INVALID_PARAM`。服务端最多每 10 秒输出一次版本诊断，区分读取失败与版本不匹配。

已有命令号、字段位、枚举值、单位和编码顺序保持稳定。新增快照字段须同时更新版本列表、字段掩码、读写方法及旧版本测试。不要直接传输 C 结构体内存。控制命令单独校验参数，命令 20 无法使用时不能用命令 19 整包覆盖其他请求。

在电池模块目录运行 `python3 test/host/run.py --module protocol --module transport`，检查旧客户端请求、新客户端请求、无效包与服务重连。同步修改共享头与 HDI 后，应在配套源码版本上分别编译内核和 HDI 动态库。

## 空槽与默认数据

启动后，HDI 适配器持续 5 秒收到两个槽位均为 EMPTY 且无有效字段的 V6 快照，确认管理器处于观察模式后才合成默认数据。控制模式、接口断连、设备初始化中和明确的电池缺席都不能据此生成默认值。发现设备或真实字段后，同一适配器实例不会因硬件掉线退回默认数据。详见 [数据适配器](../../../../../peripheral/battery/interfaces/hdi_service/src/hdf_battery_data_adapter.cpp)。

## 验证

检查 `/dev/hdf_battery` 的实际属组、权限、SELinux 标签和 `power_host` 进程域。记录冷启动、USB 插拔及唤醒后的属性查询与回调结果。在 Enforcing 模式核对 AVC 日志。主机上的 [传输测试](../test/host/transport_test.cpp) 使用模拟服务，只覆盖协议、断连重试、默认数据和回调投递。
