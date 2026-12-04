# Windows 通知服务逆向分析

分析日期：2026-12-03。范围：本机 x64 二进制、微软公开 PDB、COM 注册信息和只查询接口的运行时探针。

## 结论

本轮分析了 8 个模块、84,575 个公开符号，并还原主要通知控制器的 COM 方法顺序。接管 Windows Toast 的候选位置是每用户通知控制器与 Shell 最终展示入口；修改一个全局设置或注入系统级 WpnService 都不能直接证明已独占弹窗。

当前项目尚未实现服务注入。本轮没有注入系统进程、重启服务、修改系统注册表或读取用户通知内容。COM 探针仅创建对象、查询接口并释放引用。现有横幅设置方案存在已证实的覆盖缺口，不能承诺系统零弹窗。

## 1. 版本与证据

系统注册表报告 24H2 / 26100.1742。部分 DLL 的显示版本字符串为 28000.2113，但 PE 的 VS_FIXEDFILEINFO 固定版本为 26100.1591。因此不能仅凭显示字符串判断模块版本或认定混装。本轮按文件 SHA-256 和 PE RSDS 中的 PDB GUID/Age 获取符号。

| 模块 | PE 固定版本 | SHA-256 前缀 |
| --- | --- | --- |
| wpnservice.dll | 10.0.26100.1591 | 2b747d83ba7334be… |
| WpnUserService.dll | 10.0.26100.1591 | 5798a94850910799… |
| wpncore.dll | 10.0.26100.1591 | 060b057b6331fa55… |
| wpnapps.dll | 10.0.26100.1591 | 14e55cfd4692daa9… |
| wpnclient.dll | 10.0.26100.712 | 3e229c8dc979bf98… |
| NotificationController.dll | 10.0.26100.1591 | cdf5b3815d72dc70… |
| Windows.Internal.ShellCommon.dll | 10.0.26100.1591 | 5b0adcb82af92ab5… |
| Windows.UI.ActionCenter.dll | 10.0.26100.1591 | 78e59123cc195f07… |

完整路径、哈希、GUID/Age、导入和延迟导入见 [inventory.json](../../artifacts/notification-re/inventory.json)。下文地址为模块 RVA，仅适用于对应文件，不能跨版本硬编码。

## 2. 服务与展示分工

| 层 | 已获得的证据 | 接管意义 |
| --- | --- | --- |
| WpnService | LocalSystem；svchost netsvcs；wpnservice.dll 包含连接、传输管理的符号与源路径字符串 | 不是最终横幅 UI 入口。 |
| WpnUserService | 每用户实例；svchost UnistackSvcGroup；控制器 AppID 的 LocalService 指向它 | 每用户控制器的宿主。 |
| wpncore.dll / wpnapps.dll | 包含 PresentationEndpoint、投递事务及公开 WinRT 监听器实现 | 通知平台与应用访问层。 |
| NotificationController.dll | DataController、MasterToastController、SequencedController、ToastFilter、QuietHoursToastFilterSink | 过滤、排序、投递与回执的候选接管层。 |
| ShellExperienceHost / Windows.UI.ActionCenter.dll | 运行进程已加载该 DLL；含 ToastSink、ToastCenterViewModel、ToastSlotViewModel | 默认横幅展示入口。 |

以下为由注册信息、符号和局部调用关系支持的链路示意，不代表所有分支均已动态跟踪：

```mermaid
flowchart LR
    A[应用或推送输入] --> B[通知平台]
    B --> C[每用户 NotificationController]
    C --> D[数据与历史分支]
    C --> E[Toast 过滤与顺序投递]
    E --> F[ShellExperienceHost ToastSink]
    F --> G[ViewModel 与系统横幅]
```

已定位 MasterToastController::DeliverPrefilteredNotificationToNextSink → SequencedController::DeliverNotificationToNextSink；Shell 侧 ToastSink::NotificationToastSlotNew 会构造 NotificationDataModel 并调用 DispatchToHandler。完整事务提交及历史写入顺序尚未证明。

## 3. 已恢复的 COM 接口

| 对象 / 接口 | GUID |
| --- | --- |
| CLSID_MainController | 1FFE4FFD-25B1-40B1-A1EA-EF633353BB4E |
| AppID，LocalService=WpnUserService | 0B789C73-D8DA-416D-B665-C1603676CEB1 |
| INotificationController | 2537D644-8C2F-4449-B8B6-10928822630C |
| INotificationController2 | 9DA9EFA7-88AF-4D5E-B04E-D2C0B19101A9 |
| INotificationControllerToastSink | 4A338128-9C2F-4567-9102-06C889E19C1D |
| INotificationControllerToastFilterSink | 2ECBA535-B4BF-42ED-86EE-93AC48802DA9 |
| INotificationControllerDataSink | 13C6456C-C8EB-4F83-91B8-9D425F546210 |
| CLSID_NotificationSettings | D18705BE-FC2F-44C8-AEFF-1CD49AEA8FC1 |
| INotificationSettings | 443B1739-3779-4ABA-953B-9E4FF84DD4B6 |

从 MainControllerImpl 的真实 vtable 还原了以下方法。slot 从 0 开始，包含 IUnknown 的三个方法：

| slot | 方法 | 实现 RVA |
| --- | --- | --- |
| 4 | RegisterDataSink | 0x97E10 |
| 5 | RegisterToastSink | 0x89850 |
| 6 | RegisterToastFilterSink | 0xB69B0 |
| 8 | UnregisterSink | 0x742D0 |
| 10 | ToastReportStatus | 0x56460 |

普通权限进程（Elevated=false）创建主控制器并查询 Controller、Controller2 和 Settings 均返回 S_OK。这只证明接口可获得，尚未证明 sink 注册权限、优先级、消费语义、回执或独占性。

证据：[COM 探针](../../artifacts/notification-re/com-probe.json)、[完整 vtable](../../artifacts/notification-re/controller-vtables.json)、[注册函数反汇编](../../artifacts/notification-re/controller-registration.asm.txt)。

## 4. 全局开关的覆盖缺口

NotificationSettingsImpl::GetGlobalSetting 的符号签名为 HRESULT GetGlobalSetting(enum, int*)，返回值使用 4 字节整数。设置表确认：

| index | 设置名 | 默认值 |
| --- | --- | --- |
| 0 | 表中无注册表值名，走平台端点的特殊分支 | 1 |
| 7 | NOC_GLOBAL_SETTING_TOASTS_ENABLED | 1 |
| 10 | NOC_GLOBAL_SETTING_ALLOW_HMD_NOTIFICATIONS | 1 |
| 12 | NOC_GLOBAL_SETTING_ALLOW_NOTIFICATION_SOUND | 1 |

现有项目修改的是 index 7，即 Toast 偏好，不是服务注入或独占展示接口。SetGlobalSettingWithRestriction 会写设置并发布 WNF 变更。原代码将该接口描述为勿扰模式的注释已纠正。

ToastFilter::CalculateSuppressionReason（RVA 0x38D38）先检查 scenario。GetNotificationScenarioTypeFromString 将 alarm 映射到 1；0x38D89 的分支直接跳到 0x38DE6，返回此时为 0 的通用抑制原因，绕过后续通用过滤。

这说明 alarm 在该过滤阶段有例外，不代表每个闹钟必然显示，但足以否定仅凭全局开关证明全部 Toast 已拦截的推断。同样，通用 ToastFilterSink 也不能自动视为覆盖全部特殊场景。

证据：[设置表](../../artifacts/notification-re/global-settings-table.json)、[过滤函数](../../artifacts/notification-re/toast-filter.asm.txt)、[scenario 映射](../../artifacts/notification-re/filter-exceptions.asm.txt)、[设置写入与初始化](../../artifacts/notification-re/settings-initialization.asm.txt)。

## 5. 最终展示入口及监听权限

Windows.UI.ActionCenter.dll 的 ActionCenter::ToastSink::NotificationToastSlotNew 位于 RVA 0x110730，符号函数长度 262 字节。它把 NOC_REFINED_NOTIFICATION 转为 NotificationDataModel，再调度给界面 handler。ToastCenterViewModel 的对应通知入口在 0xA5CCC，ToastSlotViewModel 的对应入口在 0x154CE0。

这是保留投递和历史、接管默认横幅时更有针对性的候选边界。仍需验证未显示时的状态回报与 slot 释放，不能简单跳过回调就宣称生命周期正确，也不能把单一宿主入口当作覆盖全部路径的证明。

WinRT 监听器注册指向 wpnapps.dll。GetAccessStatus（0x9EDB0）使用调用进程身份；add_NotificationChanged（0xA1B20）先执行 VerifyAccess；RegisterFeedbackWithPlatform（0xA0C14）还涉及调用者 AUMID、AppEndpoint 和 IWpnAppEndpoint2。因此获得设置 COM 接口与具备通知监听权限、反馈端点是不同条件。

微软文档同样要求 User Notification Listener capability、用户授权，并持续检查权限状态：[Notification listener](https://learn.microsoft.com/en-us/windows/apps/develop/notifications/app-notifications/notification-listener)。

本轮按类型名查询公开 PDB 未得到完整 NOC_REFINED_NOTIFICATION 定义，不能猜测结构大小或将临时回调指针直接放进 Qt 异步队列。完整布局、数据拷贝、激活参数、回执枚举仍需继续核对。

证据：[Shell 回调](../../artifacts/notification-re/shell-toast-receive.asm.txt)、[监听访问检查](../../artifacts/notification-re/listener-access.asm.txt)、[权限与反馈注册](../../artifacts/notification-re/listener-security.asm.txt)。

## 6. 项目进度与后续实现边界

本轮已完成：默认随 Finder 的 Explorer 接管启用通知路由；先确定 Finder 状态再启动路由；已有权限时同步接管和释放横幅设置；统一权限丢失及销毁时的恢复路径；保留用户显式选择。

Release 主程序和测试工程均已构建成功。9 项定向用例通过，其中 4 项为新增；QtTest 总计 11 passed（包含初始化和清理）。用例使用替代后端验证状态和调用顺序，不等于真实系统端无弹窗验收。[测试输出](../../artifacts/notification-takeover-tests.txt)。

后续应补齐 sink ABI、回执与特殊场景投递，再选择控制器 Toast sink 或最终 Shell 回调层的接管实现。验收需覆盖普通通知、alarm、incomingCall、urgent、更新/删除、Shell 重启、接管启停、权限撤销、异常退出及突发通知，并确认历史可读取、没有重复或漏发。

目前尚未交付注入模块，也未验证系统零弹窗。以上是已证实的接口、入口和覆盖缺口。

## 7. 复现

[分析工具和执行步骤](../../tests/notification_re/README.md)。原始输出在 artifacts/notification-re，符号来自微软公开符号服务器。符号机制参考 [Microsoft: Debugging with Symbols](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/debugging-with-symbols)。

## 通知正文点击

在 Windows 11 24H2 26100.1742，`NotificationCenterView::OnItemClick`（RVA `0x28f930`）经 `FlexibleItemView::Activate` 或 `ItemView::Activate` 进入系统动作。通知控制器的 `INotificationController::ActivateNotification` 位于 vtable 槽 13（RVA `0x968a0`）。传入空的动作覆盖结构时，控制器自行查找原始通知并运行默认正文动作。控制器端 `NotificationItem::GetRawId` 在 RVA `0x5794` 将该条目的 UTF-16 ID 转为数字。

在本机发布一条仅保留在原生历史中的合成通知，默认动作为 `ms-settings:about`。探针从 `UserNotificationListener` 取得发送方 AUMID 和数字通知 ID，用 AUMID 以及 ID 的十进制字符串激活对应条目，返回 `S_OK`，随后观察到之前未运行的 `SystemSettings.exe` 启动。探针只处理自己的测试通知。

通知面板正文与转发横幅使用同一控制器调用，参数由 Windows 自行读取。应用仍可通过右键菜单中的独立「打开来源应用」入口访问。项目保留激活失败的通知，方便从 Windows 通知中心继续处理。控制器接口属于系统内部 ABI，已经在上述版本实测，其他 Windows 构建仍需验证。[微软通知激活接口](https://learn.microsoft.com/windows/win32/api/notificationactivationcallback/nf-notificationactivationcallback-inotificationactivationcallback-activate) · [通知内容定义](https://learn.microsoft.com/windows/apps/design/shell/tiles-and-notifications/toast-schema)
