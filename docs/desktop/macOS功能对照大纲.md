# 当前实现及 macOS 功能对照大纲

基线为 2026-11-30 工作树和实体 Mac macOS 27.2.1（26B131）。根据 Release 工程的 C++ 编译项、QML 与 Qt 资源入口、应用控制器及回归源码盘点。表中的「现有实现」表示工作树中存在 常规入口和实现，功能一致性另行验收。

## 已有功能

| 模块 | 现有实现及入口 | macOS 参考和待核对行为 |
| --- | --- | --- |
| 启动与配置 | `src/app/main.cpp` 创建 Qt 应用、解析目录打开及定位参数、处理单实例和启动转交、初次设置、恢复布局、启动外壳。`appsettings.*`、`desktopbranding.*`、`shellpreferences.*` 维护偏好与迁移。`updatechecker.*` 提供更新检查。 | macOS 登录启动、外壳偏好及窗口恢复各有独立服务。Windows 保留自身配置和启动入口。 |
| 桌面组件 | `src/widgets/desktopwidget*` 管理电池、天气、时钟、词典、音乐、倒数日、自定义组件，支持卡片规格、桌面摆放、拖动、尺寸与组件库预览、托盘、配置恢复。数据源包括网络请求、设备电量和 Windows 媒体会话。 | NotificationCenter、WidgetKit、WidgetRenderer 与组件扩展提供编辑、尺寸和放置逻辑。系统组件供给、编辑态状态机、组件宿主生命周期及不同桌面状态的响应仍需逐项对应。 |
| 自定义组件 | `customwidget.*`、`widgeteditordialog.*`、`htmlwidgetview.*` 支持定义、预览、导入导出及 WebView2 内容交互。 | 保留项目组件协议。WidgetKit 运行时与发布机制需独立分析。 |
| 程序坞与文件夹堆栈 | `dockwindow.*`、`dockfolderstack.*`、`applicationcatalog.*` 实现三边停靠、固定与拖拽、运行和最小化项、窗口与文件投放、自动隐藏、悬停、启动弹跳、文件夹扇形/网格/列表、堆栈预览和真实文件传输。 | Dock 可对应放大、台面几何、显隐、弹跳、Genie 与堆栈路径。静态证据覆盖部分常数和算法，堆栈完整开合状态与渲染采样待定位。 |
| 菜单栏 | `menubarwindow.*`、`notificationarea.*` 按应用和窗口路由菜单、显示时钟和状态项，桥接已注册 Windows 通知区域图标，并提供搜索、控制中心和通知入口。菜单栏已有四档自动隐藏、边缘停留与普通反转。 | Finder 菜单资源、MenuBarAgent、SkyLight、SystemUIServer 及 Menu Extras。已定位 WindowServer 的普通显隐曲线、应用与 Space 中断、显示器可见性覆盖时长和平铺全屏的更新合并。中断与覆盖的上游交互、Windows 窗口状态和原版平铺全屏的对应方式，以及菜单激活、层级、焦点和系统动作仍待核对。 |
| Finder | `src/finder/FinderHost.cpp`、`WindowManager.cpp` 和 QML 提供多个窗口及标签页、列表/图标/分栏/画廊、导航、搜索、收藏与最近文件夹、分组排序、Go To、文件信息和 Quick Look。支持可识别 Explorer 文件夹的转交，并迁移标签与选中项。 | Finder.app 与相关框架。前往路径工作表、标签拖拽、菜单验证、文件传输和预览存在部分静态对照，剩余见分析文档。 |
| 文件操作 | `finder/NativeShell.cpp`、`shellfileoperations.cpp` 接入 Shell 文件操作和上下文命令，覆盖创建、复制、移动、重命名、删除、替身/链接、回收站、文件冲突与进度。 | Finder、DesktopServices、FileProvider 和 Quick Look。文件操作执行由 Windows Shell 提供，项目适配可证实的动作参数与 UI。 |
| 聚焦搜索和启动台 | `searchpanel.*`、`applicationcatalog.*` 提供应用、文件、系统操作筛选和启动台，使用 Windows 剪贴板历史 API 读取和还原记录。已有剪贴板授权、三档保留筛选、设置入口以及聚焦窗口打开、收起和结果区尺寸变化。 | SpotlightUIInternal、SpotlightUIShared、SpotlightUIServices 分担布局、状态和搜索。普通分支的若干宽高和弹簧已对应。剪贴板过期按 Windows 记录时间适配，原版使用上次使用时间。Campo、手势、实时合成、动画中断和搜索排序待定位。 |
| 控制中心 | `controlcenter.*`、`systemcontrols.*` 提供控制磁贴、详情展开与返回、编辑、Wi-Fi、蓝牙、音量、显示、电池、媒体和相关 Windows 设置入口。 | ControlCenter、DesignLibrary 及设置扩展。已取得显示、声效、蓝牙设置扩展的加载依赖，定位亮度、默认音频设备和蓝牙配对的分析入口。需继续核对控件、视图布局、动画和系统能力交接。 |
| 通知中心与专注 | `notificationpanel.*`、`notificationstore.*`、`desktopcontroller.*` 处理应用事件、横幅、分组、摘要、清除、专注与小组件侧栏。用户可授权读取及清除 Windows 通知，并可打开原生通知中心。 | NotificationCenter、UserNotifications、WidgetKit。已核对每来源三档分组、线程回退与单条身份语义。Windows 读取接口中无可用线程时，自动分组按来源回退。通知面板与项目横幅已使用「始终 / 解锁时 / 永不」预览策略，解锁状态由 Windows 提供。原版按应用和类别的预览覆盖、展示上下文、布局及动画仍有待核对项。 |
| 窗口与桌面输入 | `windowmodel.*`、`windowmotion.*`、`windowoverview.*`、`desktopinput.*` 提供真实窗口列表、激活与还原、DWM 缩略图、平铺、窗口概览、台前调度、快捷键、触发角、显示桌面、正反向 Genie 与缩放效果。 | Dock、WindowManager、SkyLight 和系统设置。当前台前调度与概览依赖 Windows 窗口模型，原版窗口编组、Spaces 和多屏协调仍须独立分析。 |
| 设置、提示与材质 | `src/ui`、`src/rendering` 提供设置、首次向导、组件库/编辑器、日期与城市、文件/颜色/确认弹窗、菜单、字体、主题、液态玻璃、窗口过渡。外壳参数位于 `src/shell/assets/shell-theme.json`。 | 对应 AppKit、SwiftUI、QuartzCore、CoreMaterial 等。原版 Metal/AIR、Windows GLSL、背景采样、输入层和合成接口采用不同平台，按来源记录可对应的几何、材质参数、曲线和生命周期。 |

## Windows 原生操作分工

| 功能 | 当前路径 | 待核对 |
| --- | --- | --- |
| 文件/文件夹与回收站 | Finder 和堆栈使用 Windows Shell、`IFileOperation`、Shell 上下文命令；Explorer 转交由 `WindowsIntegration` 管理，可关闭。 | 可转交的虚拟目录、网络盘、Explorer 标签状态、操作失败后恢复。 |
| 窗口与任务 | Win32 枚举、激活、窗口几何与系统命令，DWM 为缩略图提供合成。 | 系统 Snap 与自定义平铺的边界，系统任务视图/虚拟桌面入口，外部窗口最小化代理在不同进程的可用性。 |
| 快速控制 | WLAN、蓝牙、Core Audio、电源和显示接口。声音输出行按端点 ID 打开 Windows 设备属性，并在 Core Audio 设备通知到达时重读输出列表、音量和静音。亮度滑块绑定显示器实例，WMI 通过同一实例设置并读回亮度。能力缺失时打开对应 Windows 设置。 | 原生能力可见性、异步错误、状态订阅及硬件限制。 |
| 通知与剪贴板 | Windows 通知中心处理系统事件，项目使用 WinRT 按需读取和清除系统通知。搜索面板用 WinRT 读取和还原剪贴板历史。 | 入口、失败路径、隐私设置与原生功能关闭时的提示。 |
| 媒体和设备 | Windows 全局媒体会话、系统电池和配对设备数据。 | 外设数据覆盖、缺失状态、会话切换和媒体操作。 |

## 静态证据与实施顺序

1. 保留 [真机静态分析](macOS真机静态组件分析.md) 作为证据索引。系统二进制和资源以版本、路径、散列、函数或字段锚定。语义、常数和状态路径分别标记证据覆盖。
2. 已实现 UI 与动画优先逐项比较。每项将原版入口、使用参数、输入/中断条件、项目位置和待验证差异放在同一记录中。对项目可移植的常数、几何和时序做定向性测试。
3. 完成上述项目后自同一功能表补齐剩余动作、状态和系统能力交接。Windows 原生接口承担对应的实际系统操作。
4. 测试只使用构建、事件、状态、几何与数值记录。历史上的截图、录屏与取帧用例不纳入本轮验收。Apple 原始源码未随系统组件分发，符号和反汇编也可能缺少运行时行为证据，因此按功能记录相符程度。

实施状态见 [macOS 一致性待办](macOS一致性待办.md)。

