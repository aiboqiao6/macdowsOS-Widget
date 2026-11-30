# macOS 一致性待办

参考机为 macOS 27.2.1（26B131）。本轮于 2026-11-30 启动。旧文档中的画面证据和测试步骤仅作历史记录。本轮取证和验收使用系统组件、反汇编、项目源码、构建、数值断言和文字日志，禁止截图和录屏。

- [x] 确认实体机和现有归档的构建号一致。
- [x] 盘点实际参与构建的模块、何处接入及 Windows 原生能力，见 [功能对照大纲](macOS功能对照大纲.md)。
- [x] 通过 CLI 补采并校验 6 个系统设置扩展可执行文件。对 4 个系统根目录生成 243 项候选的元数据。
- [x] 在[真机静态分析](macOS真机静态组件分析.md)追加菜单栏四档策略、调用链、聚焦剪贴板保留时长和通知分组证据。
- [x] 接入菜单栏「仅在桌面上」，保留旧配置编号并适配现有每屏全屏判断。
- [x] 编译 Release x64 应用。
- [x] Release x64 回归工程构建通过。菜单栏四档策略的单项无画面回归通过，含普通窗口、同屏全屏、其他显示器全屏和无活动窗口。日志位于 artifacts/macos-static/26B131/windows-menubar-auto-hide-regression.log。
- [x] 将 243 项候选与现有归档建立可复核对应，记录盘上 Mach-O、缓存代码、dyld 报告、包资源和初筛条目。
- [x] 补采专注、台前调度引导、鼠标、触控板四个可执行文件，以及 DoNotDisturb、FocusSettingsUI、UserNotificationsSettings 三个缓存框架。用 SHA-256 核对真机与本地。
- [x] 沿已取得的加载命令追踪候选范围内的直接及后续依赖，补采 33 项框架候选并校验代码段。共 70 项候选有加载记录。
- [x] 通过 CLI 补采显示、声音、蓝牙的 5 个设置及 Intents 扩展。核对真机 SHA-256 与 ARM64e 加载依赖，覆盖索引已更新。
- [x] 定位原版控制中心提交声音输出设备的选择器调用，Windows 声音输出行已按端点交接给系统设备属性。Release x64 应用和回归工程构建通过，定向测试覆盖两条设备行和回退入口。
- [x] 追踪原版声音输出完成回调的状态分支，以及 AVRouting 通知合并后重读输出设备的路径。Windows 已接入 Core Audio 设备通知和异步状态刷新。Release x64 两项构建和定向回归通过。
- [ ] 核对原版列表交互与各完成状态的对应，验证 Windows 实体端点变化触发刷新，以及交互会话中的目标端点设置页与实际设备切换。
- [x] 核对原版亮度通过同一 `DisplayDevice` 读取、跟踪和写入。Windows 已按显示器实例绑定滑块和排队写入，Release x64 两项构建、定向回归和本机 WMI 只读核对通过。
- [ ] 核对原版多屏选取及下游亮度后端，验证 Windows 多屏及镜像情况下的物理亮度写入。
- [ ] 按功能核对静态报告以外的按需加载、跨进程服务与扩展。对 126 项仅有初筛信息的候选记录关联依据。
- [x] 定位 MenuBarAgent 显隐触发、阻断状态和停留计时分支，核对 SkyLight 的分 Space 动画记录布局。
- [x] 定位鼠标边缘 50 ms 停留分支并接入 Windows 菜单栏。
- [x] 菜单栏边缘停留的 Release x64 应用及回归工程构建通过。无画面测试覆盖开始计时、离开取消、到期复查和策略切换，见 artifacts/macos-static/26B131/windows-menubar-edge-dwell-regression.log。
- [x] 查证光标移出定时的几何与截止时刻更新条件，已接入 Windows 菜单栏。
- [x] 菜单栏移出定时的 Release x64 应用及回归工程构建通过。单次无画面回归覆盖距离边界、计时缩短、返回撤销和方向核对，见 artifacts/macos-static/26B131/windows-menubar-hide-dwell-regression.log。
- [x] 确认 MenuBarAgent 的 150 ms 时长写入 SkyLight 事务，已更新 Windows 基础时长。Release x64 应用和回归工程构建通过，无画面定向测试覆盖时长、反转位置和减少动态效果。日志为 windows-menubar-duration-regression.log。
- [x] 定位 WindowServer 的 SetMenuBars 解码表项、时长字段及写入目标记录的路径。
- [x] 定位 WindowServer 普通显隐曲线及反转路径并移植求值。Release x64 应用与回归工程构建通过，定向数值回归覆盖 15、30、60 ms、反转和减少动态效果，见 windows-menubar-curve-regression.log。
- [x] 定位 WindowServer 的分 Space 中断入口、应用状态显隐分支以及类型 4 的独立更新路径。
- [x] 查明 Space 类型 4 为平铺全屏，并修正 Windows 菜单栏显隐期间的显示器身份判定。Release x64 两项构建和定向策略测试通过，见 windows-menubar-display-regression.log。
- [x] 确认平铺全屏合并待处理显隐请求、在几何回调归零后补发最新值的路径。
- [x] 核对 `SLSInterruptMenuBarReveal` 的服务消息和本地 Space 路径，以及 SetMenuBars 在后续事务中对部分显现请求的处理。
- [x] 核对 `SLSSetMenuBarVisibilityOverrideOnDisplay` 触发、消费并清除 150 ms 基础时长覆盖的路径。
- [ ] 对齐现有 UI 与动画。菜单栏仍需核对原版调用中断和可见性覆盖的上游交互，以及平铺全屏更新和 Windows 窗口状态的对应方式。
- [x] 确认通知分组按来源持有设置，并定位自动、按来源、关闭三档的原始值。
- [x] 定位自动分组选择应用加线程或回退到应用组的分支。
- [x] 定位 `DisplayNotification` 和 `RemoteNotificationListItem` 的线程字段及 Windows 通知读取接口的字段边界。
- [x] 确认线程缺失时的原生回退分支，以及关闭分组按单条 UUID 或 `opaqueID` 生成组键的路径。
- [x] 接入按来源保存的三档分组；自动模式使用可用的线程标识，关闭时每条独立。定向无画面测试覆盖设置重载、选中组清除、现有批量清除与异步队列。两个 Release x64 工程构建通过，日志为 `windows-notification-grouping-regression.log`。
- [x] 将聚焦剪贴板时长偏好连到原版的过期收集器，确认上次使用时间和下一次到期调度路径。
- [x] 接入聚焦剪贴板三档时间筛选、打开期间到期更新，以及选中记录前的截止复查。两个 Release x64 工程构建通过，三档和边界的无画面测试见 `windows-spotlight-clipboard-retention-regression.log`。
- [x] 修正线程组关闭按钮的悬停与键盘识别，验证实际组关闭动作只清除选中线程。Release x64 两项构建和无画面回归通过，日志为 `windows-notification-thread-dismiss-regression.log`。
- [x] 定位通知预览设置的原始值转换、两个模型的可见性分支，以及台前调度引导的启用、退出写入点。
- [x] 通过 CLI 拉取并校验通知设置本地化表。确认预览三档简中名称，定位两个上下文取值的直接调用点。
- [x] 按三档设置接入已有通知中心和项目横幅，按「永不」兼容旧隐藏开关，接入 Windows 当前会话解锁状态和现有系统通知设置入口。
- [ ] 核对通知预览各展示上下文的完整对应、每应用策略及类别部分可见字段，并验证实际锁屏和解锁消息。
- [ ] 分析专注服务、窗口分组与桌面调度的剩余路径，补齐对照与实现在正常入口的定向验证。
- [ ] 核对交付范围和剩余差异，更新持续目标。

