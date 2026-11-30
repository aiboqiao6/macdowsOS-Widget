# Finder 集成来源与后续工作

来源：用户明确指定的相邻项目 `D:/DEV/macdowsOS Files`，2026-11-28当前工作区快照，基线提交 `7cf04c80e34ed99a0e18cb270bd049b9fb67cbf6`，包含该工作区已有的未提交文件信息窗口与玻璃适配改动。源项目保持原样。许可证为GPL-3.0，随附LICENSE。

导入位置：src/finder。导入C++文件模型、Windows文件操作/上下文菜单、图标提供器、QML界面与资源。未导入独立main.cpp、项目构建产物或rendering副本；Desktop直接链接其现有渲染后端、着色器与DesktopCapture。

Desktop适配：FinderHost延迟创建QML引擎和WindowManager；所有窗口在Desktop进程中打开；关闭最后一个Finder窗口不退出桌面；Finder窗口先于引擎销毁。Files原来的独立应用启动流程不参与Desktop启动。

主题：FinderTheme颜色与主要窗口尺寸迁入shell-theme.json；通过FinderAppearance桥接外观，WidgetGlass读取Desktop材质和用户参数、复用壁纸采样。原QML其余控件尺寸、颜色、动画和原生菜单样式仍需逐项迁移，不能宣称已完成全部参数化或macOS一致性。

Desktop 支持 --open 与位置参数，以及仅限当前用户的本地目录激活通道。第二实例转交路径后退出，首实例排队处理。Explorer 窗口接管默认启用，关闭后记住偏好。启动参数 `--no-finder-takeover` 可临时跳过。

待完成：Quick窗口与外壳窗口模型/菜单栏/关闭/最小化/运行标记的统一；已打开Finder激活策略；完整参数与材质迁移；Finder菜单命令联动；补齐原Files缺少的功能与真机差异。编译诊断不等于QML运行或功能验收，最终必要测试按主大纲集中执行。

## 初始集成记录

- 程序坞Finder：经ApplicationCatalog::finderRequested交给FinderHost；没有路径时优先激活已有Finder，独立的新建窗口使用finder:new；常用目录入口传真实路径打开。
- Qt Quick窗口：WindowManager标记desktopApplicationWindow/desktopApplicationId，WindowModel把这些QWindow纳入自身窗口枚举，并将Finder窗口关联到builtin:finder，避免误归到设置应用。
- 生命周期：关闭Finder只释放该窗口；退出Desktop先销毁窗口及原生玻璃，再释放QML引擎。菜单栏关闭命令识别QWindow。
- 构建：主工程增加Quick/QuickControls2依赖、Finder的MOC/RCC编译与QML导入部署；回归工程同步依赖。后续实测结果见「启动接管与文档预览」。

初始验证清单包括 QML 运行时加载、路径错误反馈、多个窗口、最小化/恢复、关闭最后一个窗口、Desktop退出、文件列表/搜索/排序/选择/预览/文件信息/原生菜单/重命名的真实操作、系统主题同步、后台捕获与统一材质状态、DPI/屏幕边缘、文件夹关联IPC。

## 目录激活与共享控件参数补全

FinderActivation使用用户范围的QLocalServer。协议只接受版本1的目录数组，不提供任意命令；路径在发送端按工作目录解析为绝对路径，接收端再次验证类型和路径形态。每条消息限制64KiB、每批32个目录、待处理批次及连接各限制16；不完整输入5秒断开。回执表示排队接受，实际目录不存在或打开失败由Finder现有错误反馈处理。发送端失败退出码为2，正常第二实例转交成功为0；无目录参数的第二实例保持原退出行为。

服务先于首次向导监听，打开请求待Desktop控制器准备好后交付；运行中请求先回执，再于事件循环中打开窗口，避免QML首次加载拖住IPC回执。退出时先解除处理器，后销毁窗口；通道不写配置文件或包含认证资料。

FinderAppearance现提供随外观通知更新的palette，以及motion偏好。共用GlassSurface/FinderButton/FinderMenu/FinderMenuItem/WindowControls的颜色与主要几何、提示延迟、悬停时长迁入shell-theme.json。红绿灯采用真机参考的14逻辑像素直径和9逻辑像素间距。按钮胶囊的现有渐变仍只是普通控件涂层，QML弹出菜单仍待接入真正的共享液态玻璃背景；不能把迁移颜色和尺寸视为材质一致性完成。

## 菜单统一渲染更新

FinderMenu.qml/FinderMenuItem.qml现为动作描述对象，不创建独立QML弹窗。FinderHost.openMenu把条目交给同一LiquidGlassMenu，并异步激活对应QML动作。原生文件右键菜单也使用LiquidGlassMenu，Shell会话在弹层关闭后仍存活到选中命令结束；第三方自绘行经共享表面绘制。旧finder.menuCanvas/menuRim等独立背景字段已移除，真正材质由共用reloadMaterialFromSettings解析。

菜单的公共几何与动画参数改为menu.*和motion.popup*；finder.menuFont/menuWidth/menuAnchorGap仍控制Finder入口的排版和锚点。以上代码已编译，但QML加载、操作和第三方Shell兼容性尚待集中最终验证。历史“QML菜单仍待共享材质”的说明仅表示更新前的状态。

## 布局与选择模型更新

主窗口、侧栏、列表/网格、预览、简介窗口与分组的主要视觉参数已迁移至共享主题；深浅色状态和减少动态效果通过FinderAppearance通知。默认几何按本轮真机截图调整。NativeShell的DWM主题与Shell偏好同步；WidgetGlass继续使用唯一材质后端。完整视觉和功能验收仍待集中执行。

列表/网格共用多选和范围锚点；原生菜单接收完整选择集，构建同一父目录的多项IContextMenu。单项简介/重命名仍走自有界面，多项Shell命令由Windows执行，不再丢弃其余选择。资源上限4096项会明确报错。四视图、独立标签页、常见文件命令快捷键、新建目录和收藏编辑已完成首轮源码接入；完整撤销入口、分组、递归搜索及文件拖放仍待补全。运行和视觉证据均留到最终集中验收，源码接入不等于真机一致。


## 标签、视图与收藏

FinderTab 保留每页目录模型、导航历史、搜索、排序、选择与滚动。四视图共用项目操作；列视图拥有各层真实目录模型，画廊显示可读图像与文件图标。FileLocations 管理窗口间共享的收藏顺序，finder/sidebarFavorites 允许显式空列表；拖动及共享菜单编辑只改收藏配置。NativeShell::createFolder 使用系统文件操作及进度接收器取得最终路径，完成后再定位和命名。以上实现尚待最终集中验证；PDF/视频丰富预览、完整撤销与文件拖放等未完成。


## 后台搜索、跨目录命令和菜单栏

FileFilterModel 默认递归搜索真实目录，GUI 线程只发布结果；任务取消标记和身份比较防止旧查询覆盖新查询。命中资源上限时显示未完整搜索。Windows 文档将 BHID_SFUIObject 限制为同目录数组，跨父目录选择因此提供共享玻璃共同菜单与标准文件剪贴板/原生回收站操作，保留同目录原生扩展菜单。文件操作完成后共享通知刷新各窗口当前搜索。

Finder 主窗口向 MenuBarWindow 导出动作状态描述，选中动作对绑定的 Quick 窗口延后调用，编辑菜单遵循文本输入焦点。系统提供 undo/redo 时使用其真实动作名称与可用状态。本节是源码实施记录，完整功能/原生兼容/视觉验证仍未执行。


## 列表和图标分组

FileFilterModel 增加独立分组状态及 fileGroup 角色，按种类或修改日期排序；图标视图使用虚拟化标题/网格行，头部不属于文件模型。普通图标与分组图标共用 FileTile，选择和文件操作仍指向实际路径。分组切换恢复选择，日期标题在本地跨日更新。本轮 Release 编译通过，完整运行和真机视觉仍待集中最终验收。前文“分组尚未实现”属于历史实施记录。

## 启动接管与文档预览

- Desktop 在目录激活服务就绪且启动向导完成后默认接管已注册的 Explorer 窗口。文件夹、磁盘、主页和「此电脑」先由 Windows 打开，随后 Finder 迁移可识别的目录、标签页、活动标签和选中项。Finder 在后台准备接收窗口，再请求关闭 Explorer。原窗口消失后才显示 Finder。原窗口五秒后仍可见时丢弃后台准备的 Finder 窗口，等 Explorer 的目录或标签状态变化后再尝试。Finder 工具栏的更多菜单可关闭接管并记住选择。
- 升级时使用已有备份恢复旧版写入的 `Directory` 和 `Drive` 默认动词。Windows 11 上，旧版自定义动词会使 [SHOpenFolderAndSelectItems](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenfolderandselectitems) 返回 `0x80004004`。在同一台机器使用系统原生动词可成功定位文件。
- 接管范围是通过 [IShellWindows](https://learn.microsoft.com/en-us/windows/win32/api/exdisp/nn-exdisp-ishellwindows) 注册且能解析位置的 Explorer 窗口。无法解析的 Shell 命名空间由 Explorer 处理。第三方进程的[文件选择对话框](https://learn.microsoft.com/en-us/windows/win32/shell/common-file-dialog)由调用方创建，传输进度和冲突窗口由调用方的 [IFileOperation](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nn-shobjidl_core-ifileoperation) 实例控制。应用退出后 Windows 继续处理目录打开。
- Finder 的剪切、拷贝、粘贴和文件拖放，以及程序坞的文件夹拖放，共用复制和移动流程。编辑菜单的「将项目移到这里」支持 Ctrl+Alt+V。同名项目先询问停止或替换，实际传输在后台进行。进度窗口的停止、Esc 和关闭按钮请求取消当前传输，已经完成的项目保留。Finder 发起的拖放和粘贴传输会在各 Finder 窗口的图标视图中，为当前可见的源项目显示进度及停止控件，独立进度窗口仍可操作。Windows 回归覆盖从另一窗口的源图标取消真实复制，并验证两处进度与目标暂存文件清理。目标目录的普通与分组图标视图会显示当前正在传输的项目及停止控件。目标文件在传输完成后发布。Windows 回归验证了普通与分组图标视图中的目标占位、从目标停止复制及取消后的清理。进行中的暂存目录使用 Windows 隐藏属性，保留供人工恢复时会取消隐藏。
- 空格、文件菜单和右键菜单的快速查看使用实际选中文件。画廊、列视图、简介和预览侧栏复用同一后台读取组件。文本和 Markdown 以原文显示，表格显示 XLSX 首张工作表的缓存值，预览区限制加载量。
- 新窗口默认打开「最近使用」。后台解析 Windows 最近文件快捷方式，显示现存文件，合并相同目标，并按快捷方式更新时间提供上次打开日期。右键可定位原文件或拷贝实际路径。
- 快速查看使用文档和标题的首选尺寸，以当前窗口所在屏幕的可用区域约束大小与位置。间距、边框、纸面与字色等出自共享主题，内容超出可用空间时滚动显示。
- 接管普通 Explorer 窗口时，沿用其显示器、可见边框的位置与尺寸，并按该屏幕的 DPI 转换为 Qt 坐标。窗口尺寸与位置受 Finder 最小尺寸和屏幕可用区域约束。已最大化或最小化的源窗口在 Finder 中沿用相同显示状态。Finder 显示最小化窗口时不主动请求激活。最大化和最小化的窗口从系统窗口放置记录读取还原位置和尺寸，并转换到源显示器的 Qt 坐标。读取窗口边框或放置记录失败时，使用居中或层叠规则。申请关闭 Explorer 前再次核对其显示状态。[Qt 高 DPI 屏幕坐标说明](https://doc.qt.io/qt-6/highdpi.html#device-independent-screen-geometry)
- 多选迁移在部分文件先进入列表时恢复已出现的项目。列表后续更新时继续恢复其余项目。用户手动修改选择后以新选择为准。独立回归覆盖延迟载入的两个文件、跨视图和键盘选择、列视图的父目录选择、标签页分离和合并，以及 Windows Shell 多文件定位。

Windows 11 26100 实机验证覆盖启动迁移、普通 Explorer 文件夹和 Shell API 定位。定位后可在 Finder 看见文件高亮，按空格能读取同一个 Markdown 文件。Shell 窗口查询移至后台线程后，显式启动 Explorer 与 Shell 默认目录动词的独立回归通过。定位文件曾在 Shell 返回成功后等待交接超时。交接现在优先使用 Explorer 活动视图的目录标识，定位回归显式传入父目录和选中项；独立复跑验证了原窗口关闭及实际文件选中。Windows Shell API 一次传入两个选中项的结果也已验证，首次超时，独立复跑确认 Finder 保留完整选择并关闭原窗口。另已通过真实 `explorer.exe /select` 命令测试，覆盖含空格路径、选中文件迁移和原窗口关闭。Win+E、「此电脑」和多标签页曾通过实机回归，多标签页复跑存在焦点波动。文件拷贝、移动、冲突和取消已通过独立回归。任务栏固定的 File Explorer.lnk 已在 Windows 11 上用 ShellExecuteExW 实测，Finder 接收新窗口后关闭原 Explorer。项目测试 integratedFinderRoutesPinnedExplorerShortcut 通过 WIDGET_REGRESSION_EXPLORER_SHORTCUT 指定实际快捷方式。复跑任务栏快捷方式时曾观察到前台仍为已有 Explorer，且没有新增 Shell 注册。独立回归已验证在接管开始前打开的 Explorer 文件夹窗口可以迁移和关闭。任务栏按钮点击与已有窗口复用的端到端交接仍待验证。

单显示器 Windows 11 回归验证 Finder 与原 Explorer 的显示器句柄一致，交接后的窗口位于该显示器的可用区域内。覆盖显式启动、启动前已经存在的 Explorer 窗口，以及添加 1.5 倍 Qt 缩放后的 /select 定位。跨显示器和混合 DPI 摆放待实机验证。此次 Shell 多文件定位在批次中等待交接超时，随后用同一构建独立复跑通过。

## 本轮目录接管、菜单和文件操作

以 26B131 的已归档 Finder 菜单和列表归组反汇编为参考。右击文件夹内空白处可直接新建文件夹，沿用同一文件操作和错误提示。新建和重命名按 Shell 的单项结果判断成功，简介窗口使用 Shell 回报的实际新路径。列表归组在文件移动成功且列表定位后播放，使用共享主题和动效偏好。

通过 `--no-finder-takeover` 启动时，运行期间仍可通过 Finder 菜单手动启用接管。禁用接管时停止扫描定时器。接管适用于能解析目录与标签状态的 Explorer 窗口。Finder 的右键及文件操作提示在自身窗口中处理。第三方应用的打开和保存对话框、Windows 系统级提示及 Finder 窗口之外的右键菜单仍由各自宿主控制。

组件范围、原版动画静态证据及其局限见 [macOS 真机静态组件分析](../../docs/desktop/macOS真机静态组件分析.md)。

## Finder 列表归组与 Windows 目录入口

列表归组采用从 Finder arm64e 二进制恢复的两段时序。第一段横移 150 逻辑像素，第二段按选中项目次序错峰移动至目标目录，并分别缩放与淡出。详细位置、时长及原生合成差异见 [真机静态组件分析](../../docs/desktop/macOS真机静态组件分析.md)。

Finder 的文件操作错误沿用项目共用的玻璃提示框，使用单一确认按钮及窗口模态。提示与触发的 Finder 窗口关联，关闭父窗口时清理。

拷贝或移动遇到同名项目时，Finder 提供保留两者、停止和替换。按住 Alt 时可跳过当前项目。多个待处理冲突可用「全部应用」。剪切粘贴后，跳过的项目保留在剪贴板。冲突发生在文件开始传输前，确认替换继续使用原项目暂存及恢复机制。

Finder 菜单、Ctrl+Shift+Backspace 和 Dock 的清倒废纸篓入口使用同一确认框。Finder 入口的提示属于发起操作的窗口，菜单在回收站为空或已有清倒请求时禁用。确认后在后台清理 Windows 回收站。Finder 窗口内的 Ctrl+Alt+Shift+Backspace 直接启动同一清理流程。长操作显示项目自身的进度窗口，清理失败通过同一文件操作提示报告。[Windows 回收站接口](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shemptyrecyclebinw)

Finder 工具栏的更多菜单可为当前 Windows 用户启用右键命令。文件夹项目、文件夹内空白处和驱动器提供「在访达中打开」，普通文件的经典右键菜单提供「在访达中显示」。后者通过同用户的激活通道打开父目录、选中并滚动到该文件。隐藏文件会在该标签页显示，找不到文件时由 Finder 的文件操作提示报告。旧版已开启的安装在常规启动时补齐入口。关闭开关时按安装路径匹配并移除当前安装的命令。Windows 11 一级右键菜单、第三方应用对话框和系统弹窗仍待接管。[Microsoft Shell 快捷菜单扩展](https://learn.microsoft.com/en-us/windows/win32/shell/context)


## Finder 废纸篓浏览与放回原处

Dock 的废纸篓入口和接管的 Explorer 回收站窗口进入 Finder 的废纸篓列表。后台枚举 Windows 回收站，使用 Shell 项目标识区分同名条目并保留接管时的选中项。文件菜单和右键菜单均提供「放回原处」，由 Windows Shell 执行恢复并处理目标位置冲突。顶部横幅的「清倒」使用已有的窗口模态确认流程。

macOS 26B131 Finder 的 TBannerViewController 和 handleMoveToTrashOrPutBackCommand: 反汇编归档在 artifacts/finder-motion/macos-static-26B131/Finder-trash-browser-arm64e.txt。废纸篓目前使用列表视图。Release 已构建，回收站恢复和窗口交接尚无实机验证结果。

