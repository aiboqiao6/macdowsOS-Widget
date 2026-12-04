# Dock、App 与聚焦搜索的原生依据

参考为 macOS 27.2.1（26B131），Apple Silicon。CLI 拉取使用附件说明的普通用户执行接口。采集和逆向阶段使用系统文件、ARM64e 指令、dyld 报告、AX 树和窗口元数据，未读取屏幕画面。

## 样本

| 归档 | 范围 | 文件条目 |
| --- | --- | ---: |
| `components.tar.gz` | Dock.app、DockUpdater、Spotlight.app、Search.bundle、Spotlight 资源和 Finder 相关共享框架的包与载入记录 | 914 |
| `search-cache.tar.gz` | SpotlightUIInternal、SpotlightUIShared、SpotlightUIServices、SpotlightUIRanking、SpotlightUICLI、SPFinder 和 SpotlightEmbedding 的缓存段和报告 | 44 |
| `apps.tar.gz` | 系统 `/System/Applications/Apps.app` | 9 |
| `campo-bundles.tar.gz` | 当前会话宿主 Siri AI.app 和 Campo 的 UI、服务框架报告 | 43 |

归档保存在 Git 忽略目录 `artifacts/macos-static/26B131/dock-search-20261202/`，与 Mac 端 SHA-256 一致。相邻 JSON 记录归档哈希和依赖清单。Dock、Spotlight、Search、Apps 的 Mach-O 哈希另与包内文件核对。应用构建读取项目自身资源。

## 调用与状态

- `Apps.app` 导入 `CoreDockSendNotification`。Dock 的 `-[Spotlight sendLaunchAppsBrowsing]` 位于 `0x10010156c`。SpotlightUIInternal 导出 `WindowTrigger.Target.appBrowser`、`files`、`actions` 和 `pasteboard`，并有现成的 `DockGestureClientDelegate.launchAppsBrowsing`。
- 参考机上 `IntelligenceFlow/Campo` 选择 `com.apple.campo` 用户代理，由 Siri AI 承载聚焦搜索。Command+Space 打开共用窗口，Command+1 到 Command+4 切换四个范围。Apps 图标和应用浏览快捷键进入同一个应用浏览视图。Windows 使用 Dock 的 App 图标、聚焦搜索入口和 Ctrl+1 到 Ctrl+4。见 `App-native-entry.txt`、`Dock-launchpad-trace.txt`、`spotlight-launch-agent.txt` 和 `native-campo-*-settled.json`。
- Finder 和聚焦搜索的载入表均包含 CoreSpotlight。Finder 有 `CSSearchQuery` 和 `CSSearchQueryContext` 导入，Finder 工具栏搜索属于其自身窗口。Windows 的聚焦文件结果和 Dock 文件夹菜单通过现有 Finder 入口打开目录或显示项目。Finder 工具栏查询接入同一个 Windows 搜索实现。Windows 提供者以系统应用目录、文件关联、配置目录和 Windows Search 索引为数据来源。

## 实测布局

按参考机单屏 1710×1112 点、2× 缩放记录。宽高为 AX 或 WindowServer 稳态值。

| 状态 | 窗口宽×高 | 内容依据 |
| --- | --- | --- |
| 折叠 | 640×57 | 56 点头部，四个快捷胶囊的主轴节距 64 点 |
| 普通查询，无本地命中 | 640×245 | 57 点头部、上下各 10 点、三行相关搜索，每行 56 点 |
| 普通查询，一个本地命中且无筛选栏 | 640×303 | 首行后隔 2 点，随后三行相关搜索 |
| 普通查询，结果较多 | 640×467 | 410 点结果区上限，筛选栏有 47 点，单行 56 点 |
| 应用浏览网格 | 844×577 | 7 列，边距 20 点，网格行高 92 点，行距 10 点，建议区与后续区另隔 15 点 |
| 应用浏览列表 | 640×547 | 建议区仍为 5 列网格，后续区为 56 点的列表行 |
| 文件浏览 | 640×547 | 默认 5 列，文件提供者筛选栏高 47 点 |
| 操作和剪贴板浏览 | 640×547 | 同一搜索头部，结果区自 y=57 开始，普通结果行高 56 点。「操作」空查询有 34 点分组表头和 2 点分组间距 |

应用网格分类为开发者工具、社交、效率与财务、工具、娱乐、创意、信息与阅读、其他。分类控件高度 26 点，间距 8 点。应用显示选项为网格和列表，已在参考机切换并恢复。各范围共用窗口顶部锚点。项目按显示器工作区限制大小，顶部锚点使用本次单屏样本的比例，横向在当前屏幕居中。采样见 `native-campo-query-term-settled.json`、`native-campo-apps-settled.json`、`native-apps-list-settled.json` 和 `native-apps-view-options.json`。

临时连接 1× 副屏后，指针位于副屏时可在该屏唤起 640×57 点的折叠聚焦，并在同一块屏上进入应用浏览。指针回到主屏后，下一次打开选中了主屏。Windows 在未固定显示器时以指针所在屏为唤起目标，并按目标屏重新绑定材质和布局。混合倍率下的精确顶部锚点和有焦点的前台窗口对选屏的影响仍待细查。见 `native-spotlight-mixed-displays.json`。

参考机上从搜索头部左侧空白处拖动，窗口由 (569, 167) 移至 (625, 203)，快捷键重新打开后保留该位置。结果窗口可以从底边向下调整。空查询的「操作」从 547 点扩到 628 点，切换到「文件」后仍为 628 点，重新打开再进入「操作」恢复到 547 点。空结果的普通查询从 245 点扩到 326 点，快捷键收起后重新打开时保留输入和高度。Windows 按显示器保存窗口位置，普通查询的恢复内容仅保留在进程内。见 `native-search-window-interactions.json`、`native-search-resize-lifetime.json`、`native-search-reopened-height.json`、`native-sparse-query-resize.json` 与 `native-search-state-lifetime.json`。

「操作」原生 AX 样本的「建议」段有五个 56 点单元格，表头位于结果区顶部。下一组来自备忘录的快捷指令提供者。Windows 将现有的可执行系统操作放入相同的建议和系统操作分组布局。见 `native-search-window-interactions.json` 与 `SpotlightUIShared-layout-trace.txt`。

应用、普通查询和范围切换进入同一玻璃与前景光学合成路径。现有形状集合状态和弹簧负责搜索框、快捷胶囊与结果面板的变形。文件或应用可从结果拖出，剪贴板继续按 Windows 权限读取和恢复。

### 查询内容和高度

`ResultPlatterBehavior.defaultHeight` 在 `0x22f1014f0` 返回 410 点。真机使用 AX 读回确认输入后，在同一次查询记录 0.58 秒和 3.30 秒两个时点。`term`、`safari` 等在过渡阶段曾出现 417 点或旧高度，稳态为 467 点。无本地命中的三个相关搜索分别进入 iCloud 云盘、访达和网页。`displaycalibrator.app` 的一个本地命中与三个相关搜索之间有 2 点分节。应用浏览类型保持 844×577 网格尺寸，实测少结果时隐藏筛选栏。无应用命中时显示一条宽 840 点、56 点高的商店搜索建议。见 `dock-search-layout-20261202/Spotlight-platter-selection.txt`、`native-query-layout-sample.json` 和 `native-query-fallback.json`。

Windows 按当前查询的行和筛选栏计算窗口高度。访达搜索通过项目已有的搜索状态打开，网盘入口使用默认同步目录，目录缺失时该行呈不可用状态。网页入口通过默认浏览器打开 Bing，Apps 的商店建议通过 Microsoft Store 打开。Windows 的聚焦及访达工具栏共用 `DesktopSearch::Query`。文件正文使用 Windows Search 的已索引内容，并对未索引的本地纯文本作限量补查。搜索继续遵循各入口的目录范围和文件类型，Finder 保留当前视图的排序方式。索引请求使用 AQS 的文件名、正文和标签字段。文件名边界和引号由共用匹配器核对。未索引的纯文本最多读取 256 KiB，显式标签和否定条件按需读取文件属性。[Windows Search AQS](https://learn.microsoft.com/en-us/windows/win32/search/-search-3x-advancedquerysyntax) · [Windows Search 标签字段](https://learn.microsoft.com/en-us/windows/win32/properties/props-system-keywords)

受控样本 `emberquay` 在参考机的聚焦搜索中依次命中完整名称、名称开头、其他词首和仅正文。位于单词内部的 `berquay` 无命中。`emberquay atlas` 返回名称和正文各一项，首项和后续两个分节相隔各 2 点，稳态高度为 361 点。单一文稿来源没有筛选栏。Apps 的键盘输入样本 `term` 和 `terminal` 均显示本地化的终端图标，`erminal` 显示商店搜索。Windows 按应用显示名称和可执行文件的别名匹配。见 `native-query-ranking.json` 和 `native-app-key-ranking.json`。

真机聚焦以两个可拆分的词核对同一文件的文件名与正文。闭合双引号要求名称中的连续完整词组，`content:` 加引号可在正文中命中。显式 `name:`、`content:` 和 `tag:` 分别命中其字段。另一组有独立左右词的样本确认 `OR` 的并集，`AND` 要求两词都出现，`NOT` 和前置减号可排除命中，括号控制分组。连接词中的连字符和下划线按字面区分。Windows 共用表达式求值和文件匹配，在聚焦的未闭合引号与访达采用的元数据查询语法之间保留差异。原生 `mdfind -interpret` 在这些样本里对未闭合引号和带引号的正文条件产生不同结果。Windows 对正文引号采用聚焦真机行为。见 `native-spotlight-query-operators.json`、`native-spotlight-operator-boundaries.json`、`native-spotlight-logical-union.json`、`native-shared-search-operators.json` 与 `native-shared-search-operator-boundaries.json`。

`kind:` 的验证样本覆盖文稿、文本、PDF、图片、音频、影片、演示文稿、表格、文件夹和应用。Windows 对照已采样的扩展名，并以 Windows 程序清单匹配应用条件。原生聚焦的 `kind:application terminal`、`kind:app terminal` 和 `kind:applications terminal` 均命中本地化的终端，`kind:text terminal` 不含应用结果。见 `native-file-kinds.json` 与 `native-spotlight-application-kind.json`。

原生聚焦的 AX 结果确认，`modified:2026-12-02` 包含当天零点和次日零点的样本，`created:2026-12-02` 返回独立结果集，`kind:zip` 只返回 ZIP 样本。Finder 两条解析路径生成的类型谓词分别在原生索引命中 ZIP 与 PNG。Windows 用文件创建时间和最后写入时间实现 `created:` 与 `modified:`，接受 `YYYY-MM-DD` 和 `YYYY/MM/DD`，按本地日历取两个包含的零点。亚秒样本进一步确认，`mdfind -interpret` 保留零点整和范围内 500 毫秒的样本，排除起点前与终点后 500 毫秒的样本。见 `native-spotlight-file-qualifiers-hid.json`、`native-spotlight-subsecond-date-bounds.json` 和 `native-finder-parser-fixture-results.json`。

Windows Structured Query 解析器将 AQS 的包含上界转换为晚一秒的排除上界，且实测的带毫秒 ISO 时间写法无法生成日期比较。索引候选条件在偶数层否定下保留包含上界，在奇数层否定下使用排除上界，使次日零点后不足一秒的文件仍有机会按正文匹配。候选文件再按实际时间戳核对。简体中文和英语解析器均验证了 UTC 的 `FILETIME` 条件、单层否定与嵌套否定。见 `windows-date-aqs-filter-verification.txt`。[Windows Structured Query 日期解析](https://learn.microsoft.com/en-us/windows/win32/api/structuredquery/nf-structuredquery-iconditionfactory-resolve)

Finder 的工具栏事件和元数据规则构建分支分别定位到 `0x100169970` 和 `0x1004b9270`。临时纯文本文件在探针运行前已被 `mdfind` 检索到。隔离窗口中，读取当前焦点元素后确认 Finder 搜索框分别收到正文词和文件名前缀。探针临时切换到 ASCII 输入源并在结束时恢复。两条查询均未在 AX 树中定位到样本文件，文件名查询也未通过正对照。后续探针用「前往文件夹」在隔离窗口中打开临时样本目录，并读取窗口标题确认路径。Finder 搜索界面出现以样本目录命名的 AX 单选按钮，AXPress 返回成功。切换范围后焦点窗口发生变化，尚未在同一搜索窗口同时读回选中的范围、查询内容和结果行。Finder 的 ARM64e 反汇编在 `queryStringForSearchField`（`0x1000fb6e4`）确认两条输入路径。启用建议时调用 `queryStringForSuggestions:`，另一条路径读取 `stringValue` 并去除首尾空白。生成范围查询的 `generateQueryStringForScope:filteredSavedSearch:`（`0x1000fad94`）调用该入口，另读取筛选器和查询节点。该证据区分了 Finder 的界面条件构建与共用检索层，正文匹配仍需结果行证实。建议分支之外，传统入口调用 `MDQueryCreateQueryStringToMatchDisplayName`，规则构建的另一分支调用 `MDQueryCreateQueryString`。通过「新建访达窗口」菜单与 `NSWorkspace` 打开样本目录后，AX 确认文件在目录中，并确认「查找」会另开搜索窗口。文件名正对照已读回搜索框文本，在该窗口中还未读到同时具备样本范围和结果行的记录。见 `Finder-query-parser-binding.txt`、`Finder-toolbar-suggestion-route.txt`、`Finder-shared-search-call-sites.txt` 与 `native-finder-search-window.json`。新一轮使用物理键码的探针找到了隔离窗口内的焦点搜索框，未能读回预期输入，返回键分支未执行。见 `native-finder-keyboard-search.json`。

静态调用与原生索引样本进一步核对了回退解析器和 `SGTSuggestion`。回退路径的普通词使用 `kMDItemDisplayName`，建议路径的普通词使用跨字段谓词并命中文件名与正文。两条路径的显式 `content:` 均使用 `kMDItemTextContent`，只命中词出现在正文的样本。随后用独立文件名、正文和无关样本重试 AX 探针。三个文件的索引正对照均成立，Finder 的 AX 新建窗口动作报告成功，探针未取得可隔离的窗口。工具栏提交后实际展示的文件名和正文结果仍待验证。见 `Finder-toolbar-suggestion-route.txt`、`native-finder-parser-fixture-results.json` 和 `native-finder-toolbar-events.json`。

[Microsoft Store 搜索 URI](https://learn.microsoft.com/en-us/windows/apps/develop/launch/launch-store-app) · [iCloud 云盘的默认同步路径](https://support.apple.com/en-gb/guide/icloud-windows/icw0144825a5/icloud)


## Dock 细节

- `-[DockBarMouseEventHandler _menuPopupDelay]` 在 `0x100083794` 与 `0x1000837b8` 给出默认 0.5 秒。`_handleTileClickEvent:type:` 在 `0x100083cf4` 取延迟，回调在 `0x100083f28` 调用 `showMenu:options:`。Windows 已将这个计时接到左键按住。抬键、拖动、移出、隐藏与其他菜单入口取消挂起的计时。
- `DOCKLabelLayer._updateLabelImage:orientation:` 在 `0x10003f638` 将提示标签的最小高度设为 26 点。`DockBar.blendAwayLabel` 从 `0x1002583f0` 读取 300 毫秒，在自动隐藏分支使用隐退时钟。Windows 用已有悬停和隐藏状态驱动该透明度变化。
- 分隔线菜单的 AX 记录为 5 个 24 点操作行和一个 11 点分组间隔。Windows 菜单中的操作继续由已有 Dock 设置、堆栈、窗口模型和回收站接口执行。见 `native-dock-divider-native-menu.json`、`Dock-press-menu-binding.txt` 和 `Dock-press-transaction.txt`。

### Dock 底板光学

Dock 在 `0x1000e9ee0` 调用配置构造器，`0x10011a534` 取 `Configuration.dock`，随后设置 `.medium`。实际状态链在 `0x1000bc5e8` 构建 `Material.StatefulContext`，通过 `0x1000d9d94` 补入 `.mac`、显示倍率、外观、对比度、辅助显示、漫射和显示亮度范围。`0x1001e5600` 读取 `NSGlassTintAmount`，缺省值为 0.5。探针以同组环境执行 `initialState`、`updateState`、`resolveMaterial` 与 `resolveLayers`，直接读取返回的材质层及滤镜字段。证据保存在 `dock-search-layout-20261202/Dock-floor-material-call-sites.txt`、`Dock-floor-environment-values.txt`、`native-dock-provider-mac.json` 和 `native-dock-provider-margin.json`。

| 环境 | 背景倍率 | DesignLibrary 半径 / CAFilter 半径 | 内侧折射高度与位移 | 表面黑点、白点、饱和度 |
| --- | ---: | ---: | --- | --- |
| 标准浅色 | 0.5 | 3 / 1.5 | 13.28，−29.88 | 0.15，0.90，1.25 |
| 标准深色 | 0.5 | 3 / 1.5 | 同上 | 0.05，0.92，1.25 |
| 提高对比度，浅色 | 0.5 | 3 / 1.5 | 同上 | 0.125，0.70，0.8 |
| 提高对比度，深色 | 0.5 | 3 / 1.5 | 同上 | 0.10，0.65，0.8 |
| 减少透明度，浅色 | 0.5 | 100 / 50 | 0，0 | 0.40，0.92，0.9 |
| 减少透明度，深色 | 0.5 | 100 / 50 | 0，0 | 0.05，0.00，0.7 |

探针进一步实例化了 `BackgroundFilter` 生成的 `CAFilter`，在 `native-dock-filter-values.json` 中记录八组实际输入。QuartzCore 在 `0x18debcca4` 把采样空间比例乘以 1.6，在 `0x18debd050` 将换算后的系数乘到滤镜半径。Windows 以实际采集纹理每点的像素数代入该换算。在单屏原生材质探针中传入 1、1.25、1.5、1.75、2 和 3 倍率，正常和减少透明度时的 CAFilter 半径分别保持 1.5 点和 50 点。显示器物理边界与 Qt 逻辑边界之间的映射按各显示器单独取整，并在屏幕边缘裁到实际物理像素范围。多物理显示器上的合成输出仍待核对。见 `QuartzCore-Dock-Glass-bindings.txt` 与 `native-dock-filter-scale.json`。

两个辅助选项并用时使用提高对比度的表面和减少透明度的光学。正常模糊断点为 −83、−1、0、0 点，权重为 1、0.5、0.5、1。外侧折射高度和位移均为零，仍在 −1 到 0 点把原坐标样本以最高 0.2 的权重与内侧样本混合。QuartzCore AIR 对两个坐标分别计算分段模糊。标准环境下滤镜报告的几何外扩为 0.5 点，漫射 1 时为 16 点。该值是图层外扩。Windows 从桌面取得背景纹理，额外像素按多级模糊核所需邻域计算。

Windows 台面已采用半倍率背景、连续圆角、分段 mip 采样、内外样本混合、表面黑白点和饱和度及暗部镜面合成。Windows 的高对比度进入对应的材质状态。自定义材质滑块调节底板的折射、模糊和表面参数。

Dock 还有独立的 `CASDFKeyFillHighlightEffect` 层。标准台面的双方向高光各为 1 点高，强度 0.5，曲率 0.75，散射高度倍率 8。提高对比度时，探针记录的两束光颜色透明度为 0.75。运行时定位到 `configureLayer:transaction:`，其渲染记录类型为 8。QuartzCore AIR 的 `sdf_key_fill_highlight` 与 `sdf_diffuse_kf_highlight` 记录了两束光的轮廓权重。台面的高光扩散范围为 1.52352699 弧度，标签为 1.3962634 弧度。Windows 在深色镜面计算后合成这层白光，使用同一轮廓、1 点亮边、漫射曲线与对比度透明度。探针记录见 `native-dock-rim.json`。

提高对比度的 Windows 设置依据见 [Microsoft 的设置项说明](https://learn.microsoft.com/en-us/windows/apps/develop/settings/settings-common)。

### Dock 标签

玻璃底边标签在 `0x100186898` 取得 `Configuration.cartouchePopover`，侧边标签在 `0x1000ba19c` 取得 `Configuration.regular`。两条调用链都为这个入口采用 `.minimum` 和 `adaptive(false)`。窗口最小内容高度为 26 点，13 点圆角。底边标签向 Dock 一侧预留 8 点，由主体和旋转 45 度的 16 点圆角方形融合，方形圆角为 2.5 点、中心在主体边线内 4 点，原生融合参数为 25 点。左右标签为单独的连续圆角胶囊。见 `Dock-tooltip-swift-bindings.txt` 与 `Dock-tooltip-controllers.txt`。

两种标签在 macOS 标准外观下以 0.5 倍率采集背景，减少透明度时变为 0.125。标准滤镜半径为 5 点，辅助分支为 35 点，模糊填充半径为 8 点。底边和侧边标准内侧折射高度分别为 5 和 12 点，内侧位移均为 −24 点。Windows 已接入轮廓、折射、填充、亮暗和高对比度状态。标签触及屏幕边界时，底边凸起继续指向图标，并限制在主体直边允许的位置。原生标签的外部阴影透明度为 0.04、半径 4 点，向下偏移 8 点。环形阴影透明度为 0.06、半径 5 点、线宽 4 点，由标签轮廓遮罩，减少透明度时关闭该环形层。Windows 以同一轮廓求值，并预留滤镜报告的 16 点边界。亮边在阴影及玻璃之后合成。

### 提醒与输入

- `DockBarMouseEventHandler._handleMoveEvent:type:` 在 `0x100084528` 检查修饰键，`0x1000847a8` 按当前放大偏好选择反向覆盖。真机 `CGSInputModifierKeyState` 的 1、2、3、4 分别为 Shift、Control、Option、Command。Windows 按住 Control+Shift 时临时反转放大偏好，使用原有主轴变形与动画。见 `Dock-input-paths.txt` 和 `native-dock-modifiers.json`。
- 显式弹跳分支在 `Tile.updateBouncing` 的 0x10002dc70–0x10002dd98 使用 500、326、212 毫秒抛物线，归一化峰值依次是 1、0.5、0.25。普通应用启动走 0x10002dbbc–0x10002dc0c，半周期为 350 ms，完整周期为 700 ms，启动完成后于下一个落点结束。Windows 用匹配到应用窗口作为启动完成事件。普通启动的峰高、超时和入口地址见《Dock 与小组件真机核对》。
- `DockGlobals` 在 `0x1001a673c` 至 `0x1001a67f4` 设置提醒的 60 秒首次时长、3 秒后续时长及 60 秒间隔。参考机使用默认值。`Tile.updateBouncing` 的提醒支路使用 2000 毫秒半周期的抛物线。Windows 将闪烁消息转换为此动画，窗口获得焦点时结束提醒。见 `Dock-attention-defaults.txt`、`Dock-attention-flow.txt` 和 `Dock-motion-arm64e.txt`。[Windows Shell 窗口事件](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registershellhookwindow)
- `DockBar.updateTouchMagnificationState` 在 `0x1000784cc` 给触控所有者开启禁止放大的覆盖并调用 `stopFishing`。`Tile.beginPressScale` 与 `endPressScale` 分别将缩放目标设为 1.2 与 1.0，使用 250 毫秒时钟。Windows 将直接触屏的按下、抬起和取消接入这一状态，按住时保留初始磁贴，避免放大收回导致触屏释放落到相邻图标。支持鼠标的独立放大路径。见 `Dock-touch-scale-and-window-boundary.txt` 和 `Dock-touch-callers.txt`。
- Dock 文件夹菜单可通过已有的访达入口定位目录。窗口管理器在 `PressSystemGesture` 的 `active` 阶段把位置交给 Dock。Dock 在弹层监控有效且位置位于 Dock 区域外时，转发给 `ECModalEventController.handleTouchDownOutsideAtLocation:`。磁贴另有直接触摸缩放路径。参考机上的物理压力输入仍待验证。见 `WindowManager-press-kind.txt`、`Dock-pressure-import-paths.txt` 与 `Dock-native-press-gesture-dispatch.txt`。

- 文件夹网格将触摸位移大于 10 点作为滚动起点，未进入滚动时移动大于 8 点重启 500 毫秒长按计时。长按调用 `CoreDragGestureChanged`，滑动时清除条目高亮。用于惯性的位移取最近 0.1 秒内的至多五个样本。惯性在 20 点每秒以下结束，速度按每毫秒 0.998 的系数衰减。超出边缘的位移按二十分之一计算，回弹使用指数衰减。Windows 接入触屏生成的鼠标消息、连续网格位移和已有文件拖动入口。合成触屏用例覆盖 10 点阈值、分数点滚动、长按计时清除与取消后的边界恢复。见 `Dock-grid-touch-native.txt`。

### 跨显示器切换

在 2× 参考屏右侧临时接入 1280×800、1× 的进程所有虚拟屏，并将两屏底边对齐。原生 Dock 的主窗口 ID 保持 20，光标进入副屏内部、触边后静止 483 毫秒或沿底边斜向移动时，主窗口仍在参考屏。持续向底边推送后，同一主窗口迁至副屏，反向操作可迁回。迁移后原屏另有一个同层级窗口保留约 100 毫秒，两个窗口的全局透明度都为 1。采集使用鼠标事件和窗口元数据。退出探针后系统恢复单屏。见 `native-dock-mixed-displays.json`、`native-dock-display-edge-timing.json` 和 `native-dock-mixed-display-cleanup.json`。

`DockBarMouseEventHandler` 的计时参数为 250 毫秒，最大事件间隔为 100 毫秒，方向阈值为 25。方向使用累计切向位移与法向位移之比乘以 180/π。处理函数读取实际鼠标增量，计时到期时检查最近事件的时间。Windows 使用相对 Raw Input 读取光标已被屏边夹住时的移动，并以物理屏幕边界匹配目标屏。设置保留填写显示器名称即可固定 Dock 的行为，留空时启用切换。绝对坐标设备没有可用的屏外相对增量。见 `Dock-native-display-switch-init.txt` 和 `Dock-native-display-switch-branches.txt`。[Windows Raw Input 注册](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerrawinputdevices)、[WM_INPUT](https://learn.microsoft.com/en-us/windows/win32/inputdev/wm-input)

`DockBar.startAutoShow` 在跨屏分支重置自动隐藏位移，时长按 `floor(1 + ln(1 + distance / 2)) × 60 毫秒` 计算。此分支的静态距离由磁贴上下间距之和给出，32 点磁贴对应 12 点和 120 毫秒。动画对象的曲线值为 1，使用余弦插值。原屏 `DockWindowCopy` 保留源屏像素倍率并沿边缘平移合成内容，目标屏重建材质并滑入。Windows 在原屏保留本进程绘制帧及 DWM 窗口磁贴，目标屏按新倍率重新布局，以目标屏壁纸填充后接续实时材质。对独立缩略图，Windows 的短时保留层使用 DWM 表面。见 `Dock-native-display-transition.txt`、`Dock-native-display-animation-schedule.txt`、`Dock-native-display-animation-geometry.txt` 和 `Dock-native-display-window-copy.txt`。

### Genie 窗口变形

最小化的 `0x100053e58` 和还原的 `0x100054710` 都将 Dock 目标矩形四边内缩 4 点，再调用 `WAWindow.genieTo:direction:genie:`。帧更新将两列变形顶点交给 `SLSTransactionSetWindowWarp`。最小化的完成回调在 `0x1000577f0` 撤下窗口，然后在 `0x1000577f8` 清除变形。Windows 将四边内缩应用到 Dock 落点和还原起点，变形期间使用源图像本身的透明度。见 `Dock-genie-frame-boundaries.txt` 和 `Dock-genie-tile-transaction.txt`。

Windows 样本的可调整边框窗口外框为 720×480，DWM 可见边框与缩略图均为 702×471。最大化样本的两组尺寸分别为 3862×2122 和 3840×2100。最小化后，窗口系统报告的当前可见边框变为 219×39，DWM 保留的纹理仍是 3840×2100。Genie 使用普通可见窗口的 DWM 边界，最小化时从窗口模型取同一窗口的最近可见矩形。首次发现时已最小化的窗口按系统放置记录定位。见 `windows-genie-dwm-bounds.json`。

真机隔离窗口在 `minimize-to-application` 开启时采集窗口生命周期元数据。公开记录提供原始窗口边界和可见状态，没有返回变形网格。原生合成器的插值、Windows DWM 条带和混合缩放跨屏过渡仍待核对。见 `native-dock-genie-window-metadata.json`。

### 独立最小化磁贴

原生 `DOCKWindowTile` 在 `0x1000254bc` 读取窗口边界。随后将最长边缩放至 120 点并按原比例居中放入 128 点画布。`0x1000255fc` 获取窗口内容，`0x10002594c` 将父应用图标绘制到 Core Graphics 坐标 (78, 2)，边长 48 点。换算为从左上角起算的画布坐标后，图标起点为 (78, 78)。`0x100025904` 在透明图标混合分支跳过角标。见 `Dock-window-tile-render.txt` 和 `Dock-window-tile-geometry.txt`。

单窗口分支在 `0x1000904b8` 计算磁贴数减一，并在 `0x1000904cc` 插入独立磁贴。批量分支从同一末尾位置逐项增加插入索引。Windows 按同一顺序把新窗口排在废纸篓之前，并保留现有窗口磁贴的相对位置。Genie 最小化预先按插入后的磁贴数计算底板和放大位置，还原使用磁贴上当前的窗口内容矩形。见 `Dock-minimized-tile-insertion.txt`。

Windows 以 DWM 保留的窗口表面绘制缩略图，用透明且不接收输入的属主窗口叠加应用角标。自动隐藏使缩略图越过宿主边界时，缩略图裁切会同步映射到源区域。动画启动后将窗口加入 Dock 布局，过渡窗口显示期间暂时收起磁贴内容，结束后在同一槽位接回缩略图和角标。原生 `0x100033b90` 在最小化分支临时移除磁贴图像，`0x100027064` 在完成时解除遮罩。DWM 无法登记或读取来源时使用应用图标。跨显示器、DWM 合成效果及并发最小化的交接仍待运行核对。见 `Dock-genie-tile-transaction.txt`。

### 废纸篓

Dock 的背景组名为 `dock-bar`。除底板的 `0x1000ea458` 外，`DOCKTrashTile.initWithDock:` 在 `0x100070e08` 的条件通过后，将 `requiresGlassBackground` 设为真，并经 `0x100070e24` 至 `0x100070e38` 给废纸篓磁贴设置同一个默认组名。磁贴的材质控制器还分别配置图像和 SDF 元素。已将 Windows 空、满废纸篓图像换为 Dock.app 默认图标样式分支使用的原生 2× 资源。原生渲染的样式 2、3 满状态另选 clear 图像，样式 4、5 满状态另加载背景和前景图像。原生随后从 `s-trashempty-sdf` 读取磁贴蒙版。Windows 深色样式已接入原生空、满图像，透明样式的满状态已接入原生 clear 图像，绘制时保留这几组原始像素。色调满状态已接入原生灰度背景和前景。反汇编显示背景先经过颜色矩阵，之后在独立图层叠加原始前景。QuartzCore 矩阵探针确认，可见灰度背景的通道变换化简为 `tint + (1 - tint) × (1.5 × gray - 1)`。Windows 使用系统强调色及 SDR 通道范围，强调色变化会刷新磁贴。色调空状态仍用现有着色。

原生 SDF 图像为 384×384 的 16 位 RGBA，alpha 恒为 1。`DOCKTrashTile.render` 在 `0x1000094a0` 与 `0x1000094b0` 将距离端点设为 −128 与 +128，在 `0x1000094c0` 将 padding 设为 152。`DOCKTileLayer` 在 `0x10007ff8c` 用该 padding 向外扩张 SDF 元素几何。资源数值显示红通道的 0.5 等值线包围废纸篓轮廓，绿、蓝分量解码为 `(G - 127.5, 127.5 - B) / 127.5` 时，与图像坐标下的红通道归一化梯度在近轮廓样本上的平均点积为 0.9833。QuartzCore 的 `_contentsAreNonColorData` 在 `0x18de2d464` 返回真。在参考机上用原始 PNG 配置隔离的 `CASDFElementLayer`，图像读取为每通道 16 位，`contentsGravity` 为 `resize`，`contentsRect` 为 (0, 0, 1, 1)。见 `QuartzCore-trash-sdf-layer.txt` 与 `native-dock-trash-sdf-layer.json`。

废纸篓在 `0x1000094f0` 将偏好玻璃样式 2、`kCAFilterNormalBlendMode` 与 SDF 内容传给磁贴。在 `0x1000800c8` 至 `0x1000800e4`，磁贴将背景组名和色调环境交给玻璃材质控制器，然后设置根图层变换。废纸篓变体 2 在 `0x100135b5c` 进入 `0x10011a8c0`。它使用和底板相同的 `Configuration.dock`、medium 尺寸和 adaptive 条件，并在 `0x10011aa04` 加入 `excludeForegroundEffects`。真机探针以 56 点尺寸、2× 缩放核对浅色、深色及两者的减少透明度分支，废纸篓与底板返回的非颜色 CAFilter 字段完全相同。见 `native-dock-trash-filter.json`。见 `native-dock-trash-sdf-channels.json` 与 `Dock-trash-glass-provider.txt`。见 `Dock-trash-tint-composition.txt` 与 `native-dock-trash-matrix.json`。资源尺寸和文件哈希记录在 `native-dock-trash-assets.json`。见 `Dock-backdrop-group-callers.txt` 与 `Dock-trash-material-branches.txt`。

原生磁贴布局在 `0x10000c5e4` 调用材质控制器。`_shouldTransformMaterial:` 只对样式 1 返回真，废纸篓的样式 2 进入 `0x10007fe94`。该分支将 128 点素材居中，以当前图像尺寸除以 128 缩放根图层，四边再计入 SDF 的 152 点 padding。Windows 按 432∶128 的比例把完整纹理映射到已布局的图标方框，并以设备像素计算距离。当前渲染直接用原始纹理的红通道计算覆盖率、绿蓝通道计算法线。图标在后续前景层绘制。变体排除独立的白色高光叠层，背景滤镜的边缘高光仍按原生滤镜参数计算。废纸篓随同一图标方框放大、按压和隐藏，并与底板共用背景纹理和模糊层级。QuartzCore 合成器的最终取样与跨显示器运行时仍待核对。见 `Dock-trash-shape-layout.txt`。

### 待验证的原生条件

参考机的常驻显示器为 2×，采集时 EDR 为 1，潜在范围为 2。临时 1× 输出已用于确认跨屏位置与过渡窗口，两个输出的活动 EDR 均为 1。在常驻屏显示请求 EDR 的浮点 Metal 图层并提交 1.6 的线性颜色后，完成的绘制期间系统仍报告活动 EDR 为 1，潜在范围为 2。见 `native-active-edr-surface.json`。独立的 HDR 参数探针将输入上限设为 1.7，三个材质返回的滤镜上限均为 1.2。Windows 当前桌面取样路径是 SDR。实际 HDR 取样与呈现、混合倍率下的光学输出和原生组纹理裁切仍待核对。

空间切换的窗口裁切走独立的 SkyLight 事务，调用来自 `0x1000c4f68`、`0x1000c51b0` 和 `0x1000c5f14`。写入和清理分支均检查 `clipWindowsForSpaces`，逐个取窗口 ID。第一处将 `CGRectOffset` 的结果与原矩形求交，再构造 `CoreGraphics.Region` 并提交至 `SLSTransactionSetWindowGlobalClipShape`。第二处在清理分支提交空 Region，解除全局裁切。见 `Dock-genie-modifier-and-callers.txt`。见 `Dock-window-clip-binding.txt`。

QuartzCore 的 `CABackdropLayer` 在渲染对象中分别保存标准化后的 `backdropRect`（偏移 `0x60`）、`marginWidth`（`0x24`）、组名对象（`0x18`）和命名空间标识（`0x80`）。参照机上以 260×56 点图层构造实例，设置 `dock-bar` 前后，命名空间都为 `owningContext`，`backdropRect` 和边距都保持零，`allowsInPlaceFiltering` 为 false。这证实组名本身不改写这些采样边界参数。渲染端 `0x18df30b34` 优先使用双轴尺寸均为正数的 `backdropRect`，否则回退到图层几何，再应用 `marginWidth`。组复用路径在 `0x18dd98090` 比较组对象，且在 `0x18df32414` 比较七个 64 位字段。找到匹配记录后，`0x18dd98118` 至 `0x18dd98138` 将请求矩形与记录中的矩形求交，交集无面积时进入空区域分支。这一交集只覆盖已找到组记录的路径。见 `QuartzCore-backdrop-group-key.txt`、`QuartzCore-backdrop-render-layer.txt`、`QuartzCore-backdrop-sample-extent.txt` 和 `native-backdrop-group-defaults.json`。

首次组记录由 `0x18ded43ac` 调用向量扩容函数，为 0xE8 字节记录申请存储。新记录的 `+0x48` 矩形初始为零。组更新在 `0x18ded465c` 至 `0x18ded4684` 将该字段作为虚调用的输出。解出的 `CABackdropLayer` 渲染虚表槽位 `+0xc0` 指向 `0x18df30bf4`，当标志掩码 0x500 非零时调用上述 `backdropRect` 解析器。复用路径从同一字段读回取样范围。直接路径在 `0x18dd8f494` 先与当前渲染范围求交，再在 `0x18dd9b32c` 检查取样坐标对齐。首次 GPU 纹理分配和最终合成裁切仍待运行核对。见 `QuartzCore-backdrop-group-record-flow.txt`。

滤镜收集器在 `0x18dee5b38` 调用玻璃支持范围函数，在 `0x18dee5bec` 存入候选的 `+0x40`。后续遍历在 `0x18dee6170` 至 `0x18dee618c` 排除无面积交集的候选，再取剩余候选的最大值。玻璃范围计算对内外折射量取绝对值，Dock 标准底板的内折射量为 −29.88。Windows 已按较大的绝对位移扩展背景采样，并按物理显示器边界裁切。见 `QuartzCore-backdrop-group-sample-envelope.txt` 与 `QuartzCore-backdrop-group-record-flow.txt`。

物理压力输入、活动 HDR、混合缩放跨屏及多个窗口同时最小化的合成交接仍待实测。应用建议、快捷指令及线上结果依赖各平台的索引和服务，Apple 专属提供者和排序仍待验证。

## Windows 集中验证

跨显示器改动前，桌面和测试工程的 Release x64 构建通过。集中运行记录 60 项通过、1 项失败、0 项跳过，耗时 46.4 秒。旧断言要求废纸篓图标为 512×512。归档的原生空、满图标均为 256×256，且各自的 SHA-256 与项目资源一致。保留原批次日志 `windows-dock-search-release-regression.txt` 和用例清单 `windows-dock-search-release-cases.txt`。

修正废纸篓尺寸断言并接入跨屏调度、日期与类型条件和玻璃采样外扩后，集中回归记录 61 项通过、0 项失败、0 项跳过，耗时 45.626 秒。见 `windows-search-backdrop-release-regression.txt`。

修正 AQS 日期否定的上界后，桌面与测试工程再次通过 Release x64 构建。同一组 55 个测试函数的集中运行记录 61 项通过、0 项失败、0 项跳过，耗时 45.329 秒。新增断言覆盖次日零点后 500 毫秒的正文结果及嵌套否定生成的日期比较。运行出现一次剪贴板占用告警，相关用例通过。Windows 主机只有一块显示器，Windows Search 服务处于停用状态。文件回归验证了本地检索，AQS 探针验证了索引查询的解析。索引结果及混合缩放跨屏还需在具备条件的主机上实测。索引独有的正文或标签与日期组成复合条件时，仍需检验终点前后不足一秒的结果。见 `windows-date-filter-app-build.log`、`windows-date-filter-tests-build.log` 和 `windows-date-filter-release-regression.txt`。

Windows 视觉参考 `windows-date-filter-release-reference.png` 展示受控渐变背景上的 Dock 与应用浏览。macOS 采集使用 CLI、反汇编、AX 和窗口元数据。
