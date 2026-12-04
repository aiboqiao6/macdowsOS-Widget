# macOS 27.2.1 静态组件分析

本轮参考机为 arm64 实体 Mac，系统构建号为 26B131。采集依据为系统包、资源、可执行文件、Mach-O 元数据和 dyld 缓存段。真机未截图或录屏。项目范围与模块验收项见 [macOS 真机一致性开发大纲](macOS真机一致性开发大纲.md)。

## 采集与校验

原始证据在项目本地的 `artifacts/macos-static/26B131/`。22 个归档共有 5,902 个常规文件条目，压缩后共 291,434,171 字节。每个归档均与 Mac 端 SHA-256 一致。缓存归档含 68 个映像的 385 个原始段，逐段复核了 SHA-256。共享的 `__LINKEDIT` 未纳入，缓存归档无法作为独立 dylib 使用。归档和派生报告位于 Git 忽略目录，应用构建未引入这些资源。

| 范围 | 证据 | Windows 实现入口 |
| --- | --- | --- |
| Dock 与菜单栏 | `dock-menus` 和 `cache-dock-menus` 包含 Dock、菜单相关包和缓存段 | `src/shell/dockwindow.cpp`、`dockfolderstack.cpp`、`menubarwindow.cpp` |
| Finder 与快速查看 | `finder-quick-look` 和对应缓存归档包含 Finder 与 Quick Look；导入和 Objective-C 报告在 `executables/` | `src/finder/FinderHost.cpp`、`main.qml`、`FinderQuickLook.qml` |
| 搜索 | `search` 和对应缓存归档覆盖 Spotlight；SpotlightUIInternal 中可见 `_glassBackdropLayer` | `src/shell/searchpanel.cpp` |
| 控制中心、通知中心与小组件 | `control-notifications-widgets` 及对应缓存归档；UserNotificationsKit 含四份 macOS 通知摘要演示 `.ca` 动画 | `src/shell/controlcenter.cpp`、`notificationpanel.cpp`、`src/widgets/` |
| 窗口合成与管理 | `windowing` 与对应缓存归档；WindowServer 可执行文件位于 `SkyLight.framework/Versions/A/Resources/WindowServer`，见 `material.tar.gz` | `src/shell/windowoverview.cpp`、`windowmotion.h`、`src/ui/windowtransitions.cpp` |
| 材质 | `material-recipes.json` 整理 68 份材质与样式配方；材质归档含 CoreMaterial3D、SkyLight、QuartzCore 的 Metal 库 | `src/rendering/qtglassflowscene.*`、`liquidglassstyle.h`、`shaders/scene_fragment.glsl` |

补采了二进制导入表中的文件管理、搜索、通知、组件、壁纸与窗口管理依赖。新增归档包括 `DesktopServicesPriv`、`DesktopServicesUI`、`SpotlightServices`、`ChronoCore`、`ChronoServices`、`UserNotificationsUI`、`WindowManager` 和壁纸服务。`cache-additional-dependencies` 还补齐了此前只采集包和元数据的 Quick Look 生成、图标服务、通知偏好及 Spotlight 索引等缓存段。

## 2026-11-29 Dock 专项采集

通过 `lanuse` CLI 从同一构建的 macOS 实体机读取系统组件。文件位于 Git 忽略目录 `artifacts/macos-static/dock-acquisition-20261129-164953/`。真机操作限于读取系统文件和依赖表、生成临时归档、传输和清理本次临时文件。

- `dock-components.tar.gz` 含 591 个普通文件，其中 378 个属于完整的 `Dock.app`。另有 `com.apple.Dock` 启动代理、`Dock.prefPane`、`SystemUIServer.app` 和 QuartzCore、SkyLight、DesignLibrary 等框架资源。归档及 Dock 主程序的 SHA-256 均与真机一致。主程序散列与前一轮的 26B131 样本一致。
- `dock-cache-and-extensions.tar.gz` 含 90 个 dyld 映像的 485 个已校验段，以及 `SettingsDockTilePlugin`、`DockUpdater`、`DesktopSettings` 和 `DesktopSettingsIntents` 四个包。Dock 的 81 项直接导入中，79 项匹配当前共享缓存映像。安装名 `/usr/appleinternal/lib/liblinkguard.dylib`（弱链接）和 `/usr/lib/libLaunchServicesSupport.dylib` 在真机上未找到独立文件或同名映像。归档保留映像自己的程序和数据段。共用的 `__LINKEDIT` 仍在系统缓存中。
- 在 Windows 对新提取的 Mach-O 做 ARM64e 反汇编。`Dock-motion-arm64e.txt` 的 `0x10002d9f4` 读取当前 Tile 的弹跳标志，`0x10002dd9c` 将位移写回同一 Tile。Windows 将启动动效计时移入各 Dock 图标，刷新和排序按图标 ID 保留计时，同时清理过期或被关闭的动效。普通应用启动与显式弹跳请求走不同的原生调用路径。
- `Dock-stack-and-magnification-selectors.txt` 定位了放大覆盖状态和文件夹磁贴初始化入口。`Dock-stack-animation-arm64e.txt` 记录了网格和扇状的展开、收起入口。扇状两条路径在 `0x100064300` 和 `0x100065020` 读取同一绑定，解析为 `kCAMediaTimingFunctionEaseInEaseOut`，对应项目现有扇状贝塞尔曲线。堆栈各层的独立时间线和 Windows 下的玻璃合成仍有待核对。Windows 堆栈开关共用 Dock 的自动隐藏设置，关闭自动隐藏时将 Dock 保持在展开位置。
- `Dock-stack-type-ahead-arm64e.txt` 记录了文件名键入定位。`DOCKStack keyDown:` 在 `0x100068aec` 至 `0x100068b0c` 以 1,000,000,000 纳秒重置计时，`DOCKFolder indexForStackTypeAhead:` 从显示名称起点截取与输入等长的范围，在 `0x10009b85c` 使用本地化、忽略大小写和数字比较。Windows 网格与扇状堆栈使用同样的输入间隔和前缀选择规则。网格匹配项在可见区外时滚动到该项。字符串比较由 Qt 与 Windows 区域设置提供。
- `Dock-press-scale-arm64e.txt` 的 `Tile.beginPressScale` 和 `Tile.endPressScale` 向同一插值器分别传入 1.2 和 1.0，两条路径都从 `0x100258078` 读取 250 毫秒。输入触发条件仍待绑定，Windows 本轮未接入此动效。

Windows 应用和回归程序均通过 Release x64 构建。此次未执行真机交互、截图、外观检查或运行回归测试。

## Dock 悬停放大

`Dock-magnification-arm64e.txt` 来自本轮提取的 Dock 主程序。`0x100011a30` 至 `0x100011ad0` 将半径设为基础尺寸的 3 倍，并计算振幅。`0x100011c2c` 至 `0x100011d2c` 分别把每个图标的左右边界沿 Dock 主轴映射，在半径外饱和至正负最大位移。使用 `R = 3 × 基础尺寸`、`A = 当前放大量 ÷ (2 × sin(π/12))` 时，边界位移为 `A × sin(π/2 × clamp((边界 − 指针中心)/R, −1, 1))`。对称置于中心的图标因此达到设定的最大尺寸。

`0x10005bf60` 至 `0x10005bfcc` 计算普通进出场时长 `floor(1 + 42 × ln(1 + 距离/2))` 毫秒。该距离是当前与目标图标尺寸差，内部拖动分支读取 270 毫秒。初始化在 `0x1001bb6a4` 选择余弦插值模式。Windows 已将两侧变换、分隔线及台面统一到同一主轴映射，进入和离开时使用该进度公式。Windows 仍使用自身屏幕空间约束、分组间距和输入层，触控板临时放大覆盖分支仍待接入。

悬停放大改动的 Windows 应用和回归程序通过 Release x64 构建，回归程序未运行。

## Dock 堆栈开合与网格布局

`Dock-stack-animation-arm64e.txt` 补充了网格展开和收起的事务绑定。两条路径都读取 `0x100258060` 的双精度值 0.00001，写入独立的图层变换。展开在 `0x10001fb34` 将初始透明度设为 0，在 `0x10001fc2c` 设为 1。收起在 `0x100021848` 读入 `0x1002580c0` 的单精度值 0.2 作为结束透明度，再提交事务，完成回调负责后续清理。显式设置 5 秒的路径同时要求 `slowMotionAllowed` 和 Shift 键按下。Windows 已应用网格两端的缩放及不透明度。在收起过程中，缩放趋近 0.00001，不透明度趋近 0.2，过渡完成后隐藏窗口。开到一半时收起，从已显示的缩放和不透明度起步。

同一构建的 QuartzCore 缓存中，`CATransaction.animationDuration` 在 `0x18dd0a9b8` 将时长初始化为 0.25 秒，随后查看事务栈是否有覆盖值。`CALayer.addAnimation:forKey:` 在 `0x18dd0966c` 同样回退到 0.25 秒。QuartzCore 的标准隐式动作在 `0x18dd3e31c` 至 `0x18dd3e324` 取名为 `default` 的计时函数，`0x18dd3e3d0` 将其赋给动画。该名称对应曲线 `(0.25, 0.10, 0.25, 1)`。Dock 网格开合修改 `position`、`transform` 和 `opacity`，常规路径沿用这套事务参数。显式的单项动作屏蔽作用于 `contents`。扇状展开把事务时长传给视觉动画。收起的图标位移和变换仍使用 `EaseInEaseOut`，默认事务时长为 0.25 秒。Windows 四条常规路径的基础时长均为 250 毫秒，网格保持双向 `default` 曲线，扇状保持双向 `EaseInEaseOut` 曲线。代码继续按剩余进度缩短中途反向时长。参考证据见 `QuartzCore-CATransaction-methods-arm64e.txt`、`QuartzCore-stack-timing-arm64e.txt` 和 `Dock-stack-animation-arm64e.txt`。扇状开合分别在 `0x100064984` 与 `0x10006547c` 用半径 3,000 点构建 `CGPathAddArc` 路径，再经 `CGPathApply` 复制到图标位置关键帧。扇状收起在 `0x100064f98` 读取预览数量，并在 `0x100065178` 查询 `displayAsStack`。显示为堆栈且预览非空时，归入预览的图标保持完全不透明。其他图标的 `imageLayer` 在位移结束前 50 毫秒开始淡出，持续 100 毫秒。其余分支在 `0x1000651dc` 和 `0x100065204` 设定延时为事务时长的三分之一、持续时长为三分之二，并从不透明度 1 降至 0。两条路径都在 `0x1000653e8` 添加图标的不透明度动画。Windows 用同一计时器分别驱动缓动位移和线性透明度变化。Windows 在合成磁贴预览时记录实际绘入的文件，扇状收起开始时使用该快照决定保留的图标，有待淡出的图标时，通常在 250 毫秒停止位移，300 毫秒结束绘制。Dock 磁贴上的预览图仍由现有绘制逻辑处理，文字、玻璃及 Finder 入口的独立时间线仍待核对。见 `Dock-stack-fan-layer-timing-arm64e.txt`。

`Dock-stack-position-arm64e.txt` 记录了展开网格的定位逻辑。原版先把磁贴图层的 frame 换算到窗口坐标，再在沿 Dock 的轴上以磁贴中心对齐网格。底部 Dock 在 `0x10001bdb8` 和 `0x10001bdd4` 读取 30 点的左右边距，侧边 Dock 在 `0x10001be28`、`0x10001be44`、`0x10001be90` 和 `0x10001bea8` 使用相同数值约束上下位置。Windows 将这条边距用于网格的可用尺寸和最终位置，扇状视图因空间不足回退到网格时重新计算。垂直于 Dock 的定位从磁贴图层面向网格的边缘起算。在首次展开的调用路径中，`0x10001a2a4` 至 `0x10001a2f0` 按 Dock 方位选取该边缘并传给网格布局。布局在关闭放大时使用 11 点间距，开启放大时使用 5 点间距。Windows 将 5 和 11 应用于三种方位的网格窗口位置及可用空间，左侧 Dock 转为 Qt 矩形的外边缘后再计算间距。Windows 网格窗口内另有玻璃和箭头留白，这些留白与原生图层边界的对应仍待核对。原版网格在 `0x10001a254` 加入磁贴显示图层，并将磁贴的 `imageLayer` 设为布局参考。网格展开和收起分别在 `0x10001fae4` 与 `0x100021800` 读取父级的 bounds，把宽高的一半传给 `setPosition:` 作为折叠位置。Windows 将磁贴矩形的中心用作折叠坐标，网格的玻璃、箭头和内容共享同一变换。透明绘制窗口覆盖磁贴中心至展开网格的轨迹，网格点击和外部关闭仍以展开窗口范围为准。本次布局改动通过 Windows Release x64 应用构建。

## 液态玻璃

- Dock 的 arm64e 代码在 `0x10011a534` 直接调用 `DesignLibrary.GlassMaterialProvider.Configuration.dock`，接着将尺寸设为 `medium`，在一条条件分支上关闭自适应。已归档 `DesignLibrary` 的资源和缓存段，导入绑定与调用点记录在 `executables/Dock-glass-bindings.txt`、`Dock-glass-callers.txt` 及 `Dock-glass-provider-disassembly.txt`。需要在材质解析器中继续确定环境、变体和旧的 CoreMaterial 配方如何组合。
- DesignLibrary 在 `0x195e5ae9c`、`0x195e5b4c0`、`0x195e5b4f8` 为 Dock、控制中心、通知中心分别构造不同的 `Configuration.base`，低位编码为 `0x10`、`0x38`、`0x40`。默认选项解析函数 `0x195e79748` 按基础变体和设置切换分支，其中一条路径读取 `SolariumUseDisplayAngle`。`adaptive(_:)` 在 `0x195e5bf38` 独立修改 `0x4000` 选项位。证据见 `Dock-DesignLibrary-provider-configuration.txt` 和 `DesignLibrary-glass-variant-options.txt`。已确认变体与选项的入口，模糊、折射和背景合成权重仍待追踪。
- `DockRecipe` 的 Swift 关联类型将 `ClearSpec` 作为基础，并组合 `Phone`、`Other`、降低透明度和提高对比度分支。参数阶段包含 `ApplyLegacySubvariant` 与后处理。`Other` 的 `0x195f0dcbc` 实现使用 `Spec.refraction` 的字段偏移确认两组归一化参数，内侧高度和强度分别为 `(0.08, −0.18)` 或约 `(0.127, −0.42)`，两组外侧高度为 `0.13`、强度为 `0.42`、不透明度为 `0.20`。证据见 `DesignLibrary-DockRecipe-schema.txt`、`DesignLibrary-DockRecipe-platform.txt` 和 `DesignLibrary-DockRecipe-platform-offsets.txt`。仍需确认分支状态、归一化参数到实际采样距离的映射，以及 Dock 程序所用变体抵达该配方的路径。
- Dock 深浅配方均声明背景降采样倍率 0.25、模糊半径 30 和 `blurAtEnd`，饱和度分别为 1.6 和 1.8。`platformContentGlass` 与 `platformContentGlassLighter` 都含半径 45 和相同的颜色矩阵。
- DesignLibrary 在 `0x195ee966c` 将 `Spec.refraction` 交给 `0x195eec41c`。该函数将归一化高度、强度乘以各自使用的尺度，再按配方各字段的下限和上限裁剪。内侧使用 `Environment.dimensions.minimumDistance`，外侧优先使用 `minimumDistanceOfLargestArea`，可用时回退到 `minimumDistance`。两侧缺少各自尺度时使用 48，外侧不透明度直接从配方读取。解析器同时写入两个距离，首个为 −1，第二个受上下文条件控制，可取 0 或 `pixelLength - 1`。解析阶段证据见 `executables/DesignLibrary-refraction-resolution.txt`。
- `BackgroundFilter` 将解析后折射结构放在 `+0xc0`。DesignLibrary 在 `0x195e9b40c` 用 QuartzCore 的 `kCAFilterGlassBackground` 初始化 `CAFilter` 子类，随后在 `0x195e9bbc4` 至 `0x195e9bc9c` 经键表和 `setValue:forKey:` 写入内侧和外侧各自的强度、高度，以及两个折射距离和不透明度。QuartzCore 的 `CASDFGlassDisplacementEffect` 另有 `height`、`curvature`、`angle` 和 `maskOffset` 四个访问器，`configureLayer:transaction:` 将这组值写入 SDF 配置，其中曲率限制在 0 到 1。证据见 `executables/DesignLibrary-QuartzCore-glass-refraction-bindings.txt` 和 `executables/Dock-glass-cache-slices.json`。Dock 台面抵达该配方的具体路径、窗体尺寸输入与滤镜内部采样仍待核实。
- QuartzCore 的通用 Metal 切片中已提取 32 个背景片段程序，覆盖 SDF 和非 SDF 路径的八个变体以及两种精度。提取脚本核对了 Metal 函数表中每个模块的 SHA-256，AIR 与反汇编保存在 `metal-air/`。`glass_background_sdf_r_lpf` 的参数表将内外侧强度、倒数高度、折射阈值和不透明度作为独立字段。
- 在 `glass_background_sdf_r_lpf` 中，设 SDF 有符号距离为 `d`，`t = clamp(-d × invHeight, 0, 1)`，内外侧各自用 `amount × (1 − sqrt(t × (2 − t)))` 计算偏移。偏移经 `displacement_mat` 变换后的 SDF 梯度应用于背景采样坐标。两次采样各以移动后的距离计算分段模糊权重。有效半径 `r` 为 `blur_radius` 乘以 `blur_alpha0` 减去三个分段权重之和后的结果。当 `r < 2` 时，mip 层级为 `max(0, log2(1 + r/2))`，其余情况为 `log2(r)`。外侧样本按 `refractionOpacity × clamp((d − threshold0) / (threshold1 − threshold0), 0, 1)` 混合到内侧样本，接下来进入表面颜色处理。证据见该 AIR 的 `glass_background_base` 中的 `%73`、`%157` 和 `%215` 基本块。QuartzCore 的静态管线表在 `0x18df5a8b8` 读取渲染描述符中的类型码，`0x46` 至 `0x55` 映射到这组背景着色器的名称，见 `executables/QuartzCore-glass-background-pipeline-table.txt`。Dock 的具体类型码及对应的表面和采样坐标仍待核对。
- Dock 台面由 `ModernFloorLayer` 持有的玻璃控制器绘制。其构造函数在 `0x1000e9ee0` 获取 Dock 配置，创建 DesignLibrary 提供者，将控制器的根层加入台面。布局在 `0x1000ea4a4` 调用共享材质更新，依次进入 SwiftUICore 的 `updateState`、`resolveMaterial` 和 `resolveLayers`。台面提供一个 `SDFElement`。半径按基础图标尺寸分档，尺寸 ≤31、≤47、≤63、≤127 和 >127 点分别使用 12、15、22、28 和 48 点。台面元素使用连续圆角。Windows 已接入分档半径，按屏幕空间调整后的基础图标尺寸计算，并继续通过 `dock.radius` 支持自定义比例。Windows 共享玻璃场景的 Dock 台面现使用 QuartzCore 等半径连续圆角的距离方程、窄尺寸混合和线性边缘覆盖率。QuartzCore 的几何函数在 `0x18dfc9654` 为等半径轮廓写入 SDF 模式 4，并按半径与各轴可用尺寸计算连续曲线与圆弧的混合。Windows 使用 GLSL 浮点计算，原生 AIR 会在距离计算中将中间值转为 half。Release x64 应用和测试构建通过。按 100% 与 125% 缩放各运行 12 个回归数据项，包括台面圆角覆盖率、半径分档、菜单材质、放大、命中、自动隐藏、三向拖放与普通窗口还原。两档均通过，日志为 `windows-dock-continuous-corners-final-1.log` 和 `windows-dock-continuous-corners-final-1.25.log`。台面源纹理绑定和像素级一致性仍待核实。见 `executables/Dock-floor-material-layout.txt` 和 `executables/QuartzCore-glass-continuous-corners.txt`。
- Dock 台面布局在 `0x1000ea458` 读取 `DockBar.defaultBackdropGroupName`。该方法构造 `dock-bar` 字符串，布局把它写入共享材质控制器的上下文。控制器的两条背景层配置分支都调用 `setGroupName:`。SDF 背景层分支还从 SwiftUICore 解析的材料层读取 `scale`、`captureOnly` 与 `tracksLuminance`，并将亮度跟踪值传给 `dock_setAllowsFilteredLuma:`。证据见 `executables/Dock-floor-backdrop-group.txt`。实际命中的材质分支、组纹理尺寸和合成器读取范围仍需核对。
- DesignLibrary 的 `ClearSpec` 在 `0x195ef8f08` 将常量 0.25 写入 `Spec.backdropScale`，该字段的常量分支在 `0x195ee9b68` 直接传递比例。解析器还支持感知和分辨率两条估算分支。Windows Dock 的实时背景采集、首帧及回退背景和模糊缓冲均采用 0.25 倍率。指定背景范围时以采集倍率一次取整，避免小数 DPI 下在采集与缓冲间出现一像素差。切换材质后，返回倍率与当前倍率不同的异步帧会被丢弃并重新采集。最终窗口仍按原生像素尺寸绘制。证据见 `executables/DesignLibrary-Dock-backdrop-scale.txt`。
- QuartzCore 的 `glass_background_sdf_r_lpf` 沿经矩阵变换的轮廓法线位移背景 UV。内侧和外侧分别按距边缘的距离、强度和高度求位移，再各自计算显式 mip 层级。外侧结果按距离阈值与不透明度混合。公式和 IR 位置见 `executables/QuartzCore-glass-refraction-sampling.txt`。Windows 此前使用单次折射采样和共享高斯模糊，Dock 的实际特性位与纹理边界仍待核实。
- 补采并校验了 79 个 dyld 小范围静态切片，恢复 `CABackdropLayer` 的方法表和渲染层属性调用。 `_copyRenderLayer:layerFlags:commitFlags:` 于 `0x18dd25338` 将 `scale` 以 float 写入渲染层偏移 `+0x20`，于 `0x18dd253dc` 将 `marginWidth` 写入 `+0x24`，并将 `backdropRect` 写入 `+0x60` 至 `+0x7f`。这些字段开启了从应用属性继续追踪实际取样区域的路径。证据见 `executables/QuartzCore-backdrop-render-layer.txt` 与 `QuartzCore-backdrop-class-cache-slices.json`。
- Dock 的滤镜构造器调用 `sdfBackdropMargin`，将结果与滤镜配对返回。Dock 取各滤镜所需的最大外扩量并存入 `DLView.margins`，随后通过 `CGRectInset(rect, −margins, −margins)` 扩大矩形。对应分支把扩大的尺寸写入图层 bounds，并按 anchor point 调整 position。已从 Dock 的 Swift 类型和跳表确认，`CABackdropLayer` 与 `CASDFLayer` 使用外扩矩形，SDF 的容器或 portal 源图层使用向内扣回外扩量后的矩形。DesignLibrary 的 getter 已追到 `BackgroundFilter` 的实际计算入口。该函数取阴影、模糊与折射之和、边缘渗色、填充模糊及暗部镜面偏移五项的最大值。已从 Swift 元数据和指令确认各项字段及部分开关，见 `executables/DesignLibrary-sdf-margin-terms.txt`。Windows Dock 液态玻璃已用独立背景矩形采样，四分之一倍率的离屏纹理保留宿主边界外的可用像素，再将台面坐标映射到对应的背景 UV。台面覆盖范围、命中区和最终帧分辨率沿用宿主布局。当前 Windows 外扩量按现有高斯模糊核和线性采样的范围计算，向外扩展至 Dock 所在显示器边缘。macOS 各状态下解析出的外扩量和最终合成裁切仍待确认。见 `executables/Dock-sdf-backdrop-margin.txt` 和 `executables/DesignLibrary-sdf-margin-cache-slices.json`。
- Dock 背景缓冲改动后，Windows Release x64 应用和回归程序均构建通过。100% 与 125% 缩放各通过 14 个定向回归数据项。新增测试读取实际 FBO，验证画质调整与材质切换后，Dock 液态玻璃缓冲仍采用 1/4 比例且输出仍为原生分辨率。日志见 `windows-dock-backdrop-scale-final-1.log` 和 `windows-dock-backdrop-scale-final-1.25.log`。
- QuartzCore 的原子表把 `glassBackground` 映射为 `0x127`。对应滤镜的虚表槽 `+0x60` 指向 `0x18debc054`。该函数按 SDF 资源有无选择基码 `0x4e` 或 `0x46`，再按渲染器处理后的参数增加 1、2、4 三个特性位。其中折射或启用分段可变模糊会设置值为 2 的位。可变模糊分支要求半径非零，且至少一对相邻的模糊不透明度不同。该选择逻辑意味着需要逐表面核对实际输入才能判定管线。见 `executables/QuartzCore-glass-cpu-bindings.txt`。
- 已提取两种精度的 `sdf_filter_vert` 顶点程序。它对位置应用 MVP 矩阵，并分别直传 `sdf_uv` 和 `src_uv`。QuartzCore 在 `0x18debda0c` 至 `0x18debda28` 为矩形四个顶点写入两套坐标，背景坐标按缩放后的坐标减去源纹理原点，再除以源纹理宽高。SDF 几何辅助函数在 `0x18dfca004` 至 `0x18dfca030` 同样计算并写入源 UV。片段程序通过纹理槽 3 读取背景。Dock 台面使用的具体源纹理、原点和材质特性位仍待核实。
- QuartzCore 的 `0x18df63050` 在保护选项检查通过后调用 Metal 的 `generateMipmapsForTexture:`。另有按模糊参数构造的计算路径。渲染器通过虚表偏移 `0x3e0` 进入 `0x18df6be08`，管线选择码 6、7、8 分别查到 `variable_blur_downsample_compute`、`variable_blur_downsample_compute_agx2`、`variable_blur_copy_base_mip_compute`。降采样分支绑定同一 Metal 纹理的读取和写入槽，AIR 通过独立的输入和输出 mip 参数读取上一级并写目标级。核保留中心、距离 1 的四个轴向和四个对角样本，以及距离 2 的四个轴向样本，权重依次为 0.10546875、0.09020996、0.07708740、0.05633545。已把这三份计算程序和八份相关顶点、片段程序加入 AIR 归档。见 `executables/QuartzCore-glass-mip-pipeline.txt` 与 `metal-air/manifest.json`。Dock 等具体玻璃表面如何选择 mip 生成分支，以及该表面传入的采样变换仍待核实。
- Windows 共享场景现支持在主题确定后重载材质，外壳、菜单、Finder 和提示框均调用该入口。菜单显隐透明度独立于材质透明度，着色时将两者相乘。Finder 会订阅系统主题变化。
- 设置选择器使用一份共享场景生成玻璃帧，沿用弹层的弹簧和命中逻辑。设置侧栏及弹层投影仍使用各自的普通模糊。

静态证据尚无法确定所有状态下的配方绑定、模糊半径与 GLSL sigma 的换算、跨表面采样和合成顺序，以及每段动画的运行时时间线。因此保留现有 Windows 光学参数。功能覆盖、视觉与动效一致性仍待进一步验收。

### Windows 背景采样与 Dock 折射

通过 DesignLibrary 的 Swift 一致性描述符核对了模糊分支。`V2Condition` 的 witness 调用 `0x195ef4da8`，返回 `0x195ed53f0` 的判定，`V1Condition` 的 `0x195ef4d7c` 对同一结果取反。Dock 的 `Other` 使用同一判定。V2 两个分支将 `Spec.blur + 0x38` 设为常量 1.5，V1 两个分支则用插值，48 至 160 点对应数值 2 至 3。`0x195ee932c` 解析字段并在 `0x195ee9330` 乘二。V2 的 `ClearDiffusionAmount` 另会依环境调整模糊半径或填充，入口为 `0x195efeb9c`。每个版本内的两个子分支按 `Environment.colorScheme` 分流，比较值从共享缓存槽 `0x1e017dd58` 读取。本次通过 lanuse 在 26B131 真机读取该静态槽，解码得到 `0x19140c8c4`。SwiftUICore 的 `__TEXT` 起址为 `0x190404000`，`dyld_info -exports` 把 `ColorScheme.dark` 标记在 `0x010088c4`。由此确认两个版本中深色的内侧参数均为 0.08 和 −0.18，浅色为 0.127 和 −0.42。缓存切片和 SHA-256 保存在 `Dock-material-remote-bindings.json` 和 `Dock-material-theme-slices.json`，未使用截图或录屏。V1/V2 的运行时环境値仍待确认。

折射解析使用 `ClearSpec` 的限值。内侧高度上限 20 点，内侧负位移下限 −60 点。这两个字段分别来自 DesignLibrary 的 `0x195faa4e0` 与 `0x195faa4f0`。Windows 将解析后的参数以设备像素传给着色器，并将最大折射位移计入取样外扩。

Dock 台面使用 `glass_background_sdf_r_lpf` 中内外两次背景取样的球面位移公式。Windows 按主题选择 `DockRecipe.Other` 的折射参数，并从台面短边换算，使用 −1 至 0 设备像素的外侧混合区间。原版在各状态下的参数分支、分段 mip 模糊、颜色处理与高光仍待核实。Windows 现有高斯模糊与着色参数继续用于这些阶段。

扩大后的背景矩形在目标窗口之下重建，包含窗口边界外的显示器像素。后台保留已注册玻璃窗口下方的有效像素，界面线程按原生层级叠加玻璃的可见区域。首次运行向导始终实时取样，小组件和添加窗口仍受小组件的实时背景设置控制。

### Dock、Finder、搜索、控制中心、菜单与通知中心的材质参数核对

参考系统为 macOS 27.2.1（26B131，arm64e）。通过 lanuse 读取 Mach-O 绑定和本机 SDK 头文件，再用本地归档核对调用参数。Windows 对照包括液态玻璃宿主、背景来源、表面类型和实际着色参数。本次范围不含小组件，也未进行外观检查。

| 页面 | macOS 静态证据 | Windows 当前实现与差异 |
| --- | --- | --- |
| Dock | 台面走 `Configuration.dock`，尺寸为 `medium`，背景分组名为 `dock-bar`。连续圆角依图标尺寸分为 12、15、22、28、48 点。深色内侧折射高度和位移系数为 0.08、−0.18，浅色为 0.127、−0.42，两者共用外侧 0.13、0.42 和混合权重 0.20。背景倍率为 0.25。V2 分支把模糊字段设为 1.5，V1 按 48–160 点插值 2–3，解析器随后乘二。V2 还有依环境变化的扩散处理。 | `DockWindow` 已接入分档圆角、四分之一背景缓冲和双次折射。折射按短边换算，沿用现有高斯模糊和着色，不同运行环境对应的有效半径、分段 mip 参数及高光仍未绑定。归档中的 CoreMaterial 深浅 Dock 文件均为半径 30 和 `blurAtEnd`，饱和度分别为 1.6 和 1.8，浅色亮度额外加 0.08。这是文件配方的值，台面当前调用点走 DesignLibrary。 |
| Finder／文件管理器 | `FIVisualEffectView.initCommon` 在 `0x1003cee18` 给 `setMaterial:` 传 18，在 `0x1003cee24` 给 `setBlendingMode:` 传 1。真机 AppKit SDK 分别将它们定义为 `ContentBackground` 和 `WithinWindow`。状态栏的 `updateSeamlessBackgroundMaterial` 还读取分隔线样式、标签页组、活动外观、滚动条样式和路径栏可见性，再决定底部阴影和视图是否显示。 | Finder 与文件管理器共用 Finder 宿主。当前 `WidgetGlass` 为侧栏取样 Finder 下方的桌面窗口，普通和全屏状态的默认内在玻璃半径均为 0，QML 再叠加主题色。其背景来源与上述内容区 AppKit 路径不同。工具栏和快速查看按钮使用 QML 渐变与描边。侧栏自身的原生配方、滚动时的材质边界、工具栏与快速查看的绑定仍需分别确认。 |
| 搜索（Spotlight） | `0x2aded4264` 调用 `_glassBackdropLayer(smoothness:enabled:)`，把布尔值低位传给 `enabled`；`smoothness` 来自 `0x2aded4128` 的对象方法返回值。Swift 字段表显示 `GlassEffect` 同时持有元素集合、平滑度、启用状态与显示缩放；元素各有圆角、样式、锚点和启用状态。 | `SearchPanel` 继承共享 `ContextMenu`。紧凑主面板半径按高度计算，展开插值到 24。主面板在液态玻璃模式下使用 QuartzCore 等半径连续圆角距离函数，快捷按钮使用连续圆角 Capsule，半径为短边的一半。原版的形状集合平滑和光学参数仍待接入。 |
| 控制中心 | `0x10027ed30` 明确使用 `regular.subvariant("menu")`，随后关闭 adaptive。另两条路径在 `0x10027ef00` 和 `0x1004ad02c` 使用 `controlCenter`。实时活动滑块把 `slider` 与 `identity` 混合，追踪时权重为 0，空闲时为 1。其 DesignLibrary 配方还有按 idiom 选择的回退修饰。 | `ControlCenter` 的模块、详情和编辑按钮仍共用 `ContextMenu`。详情圆角过渡到 24，模块按宽度和 73 点行高计算半径。CoreMaterial 的 `modulesBackground` 另记录模糊 25、饱和度 1.6、缩放 0.04；目前未将它绑定到这些 DesignLibrary 调用。 |
| 菜单栏 | MenuBarAgent 在 `0x100114834` 调用 `clear`。另一条路径在 `0x1001168b4` 取 `regular`，并依次调用 `adaptive(false)` 和 `excludingShadow(true)`。`0x100116a28` 另以真值调用 `forceScrim`。底层另有 `CABackdropLayer` 和 `glassBackground` 滤镜。 | `MenuBarWindow` 的整条背景是半径 0 的 `ContextMenu` 表面。宏分支采用固定饱和度 1.354 和背景乘数 0.6433。仍需确定原版不同栏项目及弹出状态分别使用哪一条路径，以及独立背景滤镜的完整输入。 |
| 弹出菜单 | AppKit 的 NSMenuWindowManager 背景绑定材质 24／5，选中行绑定 35／36。CoreUI 背景的饱和度、填充与 darken／lighten 层已分别从原生组件读取；DesignLibrary MenuRecipe 不能直接替代这条 AppKit 路径。 | 选中行使用独立对象、4 点连续圆角、原生线性覆盖率、默认 #007aff 与白色前景。背景按普通／菜单栏入口分别使用材质 24／5 的颜色合成，移除模拟折射与高光。原生模糊核、桌面色调层、外轮廓遮罩、强调色切换及中间缓冲格式仍待对齐。 |
| 通知中心 | `0x10005f978` 取 `notificationCenter`，紧随的调用传 `forceSubdued(true)`；这条路径旁边的 24 和 10 出现在按钮形状构建中。通知背景修饰器在 `0x10011a240` 设置 20 点连续圆角，在 `0x10011a4f8` 取同一材质，`forceSubdued` 取 `isObscured`，`identity` 权重为 `reduceMotion ? 1 - bannerSlideProgress : 0`。 | `NotificationPanel` 隐藏宿主的整窗玻璃，为可见通知分别创建 `ContextMenu` 对象。通知卡片已改为 20 点连续轮廓，覆盖率使用原生线性解析公式；小组件保留原有几何。尚未对接原版的通知专用光学配方和按状态变化的 subdued／identity 混合。 |

新取证保存在 `artifacts/macos-static/26B131/executables/` 下的 `*-material-audit-bindings.txt` 与 `*-material-audit-callers.txt`。目前可直接追到数值和调用点的是 Dock 折射与分档圆角、Finder 内容区材料编号和混合模式，以及部分组件的变体选项。搜索的动态平滑度、菜单的调用绑定和各表面的最终滤镜输入仍待追踪。


#### Dock 轮廓与材质参数追踪

- QuartzCore 的 `supercircle_sdf` 在 AIR SSA %67–78 将归一化角部距离转换为 binary16，再乘角部范围。SSA %69–85 用正象限角部坐标产生折射用的轮廓法线，内部直边按最近轴选择方向。Windows Dock 已接入这两段，并将局部法线转回采样坐标。AIR 的后续径向法线混合还依赖 SDF uniform 的 w 分量，Dock 路径目前沿用轮廓方向。见 [Dock 着色器](../../src/rendering/shaders/scene_fragment.glsl)。
- DesignLibrary 的 V2 扩散处理在 `0x195efeb9c` 检查环境是否提供 diffusion。小于 0.5 时，常量模糊字段按 `2 × diffusion` 缩放。等于 0.5 时保留原值。大于 0.5 时写入 16 点的模糊填充字段，并将其强度设为 `2 × (diffusion − 0.5)`。实际 Dock 环境的 diffusion 值和 QuartzCore 的分段采样输入仍待确认。

- 同一 AIR 的 SSA %143–153 和 %195–214 对两次背景采样使用不同的 alpha 处理。两次采样都将绝对值小于 1e-6 的颜色分量归零，内侧 RGB 再除以 max(alpha, 1e-6)，内侧样本重建后的 alpha 为 1，外侧样本保留预乘 RGB 和原始 alpha。Windows Dock 在液态玻璃模式下对四个通道使用同一混合权重，将混合 alpha 乘入轮廓覆盖率，并把颜色转为 Qt 混合状态所需的直通 RGB。后续的原生着色、阴影及附加覆盖阶段仍待对齐。

- `ClearSpec` 的 `Blur` 初始化在 `0x195ef8fc0` 写入总不透明度 1、四段不透明度 (1, 0.5, 0.5, 1) 和原始距离 (−1, 0, 0, 0)。`DockRecipe.Other` 的深浅分支重写半径字段。解析器 `0x195ee9368` 根据半径与外侧折射模糊半径重新加权四段不透明度，并在 `0x195ee93e0` 至 `0x195ee9440` 逐段解析距离。这些值对应配方输入，QuartzCore 中最终的 mip 权重仍需从转换后的 uniform 确认。

- QuartzCore 在 `0x18debd1e0` 至 `0x18debd1fc` 写入模糊曲线字段。四个输入不透明度记为 (a0, a1, a2, a3)，shader 中的四个权重是 (a0, a0 − a1, a1 − a2, a2 − a3)，四个距离按输入顺序传入。若直接代入 ClearSpec 初值，权重为 (1, 0.5, 0, −0.5)。仍须先应用 DesignLibrary 的距离解析和条件加权，再确定实际 Dock 使用的曲线。

#### Finder 侧栏入口

- `TSidebarSplitViewController.addSidebarColumn:containerLayoutManager:` 在 `0x100128ae8` 调用 `sidebarWithViewController:` 创建 AppKit 侧栏项，`0x100128b38` 传入真值启用 `_setHasBaseVibrancyEffect:`，随后把它插入 split view 的第 0 项。AppKit 的相对方法表将构造器绑定到 `0x18a466624`，该方法设置 view controller 并传 `setBehavior: 1`。基础 vibrancy setter 在 `0x18a466674` 更新实例偏移 `0x98` 的 `0x800` 位。侧栏的后续材质解析由 AppKit 管理，独立于前面确认的 `FIVisualEffectView` 内容区路径。

- AppKit 的 `_configureAsFullScreenSidebarView` 在 `0x18ac45778` 调用 `_addSidebarGlass`。后者读取类引用槽 `0x1e0772bb8`，解析到 `NSGlassEffectView` 的类地址 `0x1ed8cc518`，按容器 bounds 初始化，设置 `_variant: 18` 和 `cornerRadius: 0`。用 `0x18b305e18` 的跳转表及真机导出核对，18 对应 DesignLibrary `Configuration.abuttedSidebar`，13 对应 `identity`，14 对应 `regular`。Windows 已对齐全屏侧栏的零圆角和上下边界，并同步移除全屏窗口的圆角遮罩。材质管线仍需实现 `abuttedSidebar` 的最终参数。
- AppKit 的 `refreshSidebarEffectBackdrop` 在 `0x18ae98680` 和 `0x18ae986c4` 更新两个背景视图的混合模式。窗口显式启用 within-window blending 时传 1，其他情况用 `isSidebarOverlaid` 的返回值。两个视图的 material 取自窗口的 `_fullScreenSidebarToolbarMaterial`。此处涉及另一组背景视图，需继续确认与侧栏玻璃视图的层级和启用条件。

- DesignLibrary 的 `SidebarRecipe` 一致性描述符为 `0x195fae700`，其类型引用 `0x195fd5b3d` 包含 `RegularBase`、`SidebarDiffusionAmount`、`Shadow`、`Planar`、`FaceEffect` 和辅助功能条件。后处理类型引用 `0x195fd5baf` 包含非活动状态的高光、暗色镜面和表面效果。解析后的 `Sidebar` 类型元数据包含 `abuttedEdge`，该字段如何从 AppKit 环境传递并作用于背景滤镜仍待核实。
- `Planar` 的 witness 入口为 `0x195f2c24c`。走处理分支时，它清零外侧折射不透明度（`Spec + 0x200`）和若干阴影／高光字段。该分支读取的是 `ParametersContext.base`。类型访问器 `0x195ed0900` 对应描述符 `0x195fbe41c`，字段偏移表从元数据第 2 个机器字开始，`+0x1c` 对应第 4 个字段 `base`。枚举写入函数 `0x195f5a278` 将带载荷标签左移 5 位，因此测试到的 `0x20` 对应带载荷枚举的第 1 项 `sidebar`，编号从 0 开始。仅当标签为 `sidebar` 且载荷首字节不为 2 时执行清零。载荷 `Sidebar.abuttedEdge` 的类型引用解析到 SwiftUICore `HorizontalEdge?`，其真机描述符 `0x19141996c` 列出 `leading` 和 `trailing`。全屏变体如何给该可选字段赋值仍待与 AppKit 到 DesignLibrary 的转换调用核对。侧栏扩散入口 `0x195f2cbac` 会检查 V2 与可选扩散值，且在扩散值约等于 0.5 时跳过调整。
- `Configuration.abuttedSidebar` 的 getter 经 `0x195e5b888` 把 `0x8000000000000070` 传给构造器，后者在 `0x195e5ae0c` 写入配置的首字段。配置枚举 witness `0x195e6176c` 将无载荷项编码为最高位置 1、其余位为 `(tag − 4) << 3`，因此该值确认为配置枚举项 18。下游 `GlassMaterialProvider.Properties` 另有 `abuttedHorizontalEdge` 字段。默认构造在 `0x195e63544` 将该字段写成 2，哈希实现 `0x195e656dc` 至 `0x195e65708` 将 2 作为无值处理，其余值作为有值并哈希具体边缘。配置转换在 `0x195e68ad8` 分派，表项 14（配置枚举项 18）跳至 `0x195e6a550`。该路径在 `0x195e6a5c8` 将内部属性 `abuttedHorizontalEdge` 也设为 2，并在 `0x195e6a75c` 写入内部 `Role` 编码 14。该 `Role` 只有一个带载荷项 `mix`，因此编码 14 对应内部枚举第 15 项 `sidebar`。全屏配置进入内部侧栏路径时，边缘属性为空。两个角色解析入口的表项 14 分别跳到 `0x195f4b154` 和 `0x195f4ca40`。它们把 `Properties.abuttedHorizontalEdge` 的字节原样复制为配方输入 `ParametersContext.base.sidebar` 所用的载荷首字节（分别见 `0x195f4b720` 和 `0x195f4cfec`），并写入标签 `0x20`。因此初始边缘值为 2 的这条路径会跳过 `Planar` 的清零操作。仍需确认调用链在生成属性后是否有覆盖写入，以及原版最终的折射和阴影值。
- AppKit 全屏侧栏玻璃的实例变量偏移槽为 `0x1ed8c0230`。侧栏布局在 `0x18ac46198` 调用 `setFrame:`，将视图更新为容器 bounds。随后的自定义曲线路径只在 `_variant == 17` 时执行，入口 `0x18ac461a4`，最终在 `0x18ac462b8` 调用 `_setPath:`。创建全屏侧栏时传入的 18 会跳过该路径。对 AppKit `__text` 中该偏移槽的相邻指令引用扫描找到创建、释放和布局三处，没有发现布局向该玻璃视图写入边缘值。后续需核对 `NSGlassEffectView` 自身的配置更新路径。
- `NSGlassEffectView` 的配置构建入口 `0x18b309074` 在 `0x18b3095f0` 选择基础配置，其后经绑定表核对的 DesignLibrary 调用设置子变体、交互、内容效果、选项、mesh、自适应和外部亮度。该构建路径没有直接调用贴边属性 setter。调用方在 `0x18b30b1b8` 构建材质上下文，并在 `0x18b30b1d0` 通过 `set_glassMaterialContext:` 安装。上下文构建调用了 `GlassMaterialProvider.resolvedStyle(in:)`。这个 AppKit 可见的接口返回的是另一种 `ResolvedStyle.base`（类型描述符 `0x195fbd438`），getter `0x195f5fc3c` 在 `0x195f5fcc8` 写入无贴边载荷的角色值。带贴边字节的配方输入应继续在另一条解析路径追踪，不能把 AppKit 可见的角色描述当作最终滤镜参数。
- 配方分派在 `0x195ee6f98` 读取 `base` 的标签，侧栏项 1 经 `0x195ee70f4` 进入 `0x195ee608c`。该函数的类型引用 `0x195fa7718 → 0x195fd3326` 解析为 `_Recipe<SidebarRecipe>`，将侧栏角色绑定到具体配方。除 `Planar` 外，`FaceEffect`（检查点 `0x195f2d0bc`）和 `Shadow`（检查点 `0x195f2db2c`）也使用相同的侧栏标签与边缘载荷判断。边缘为空时，这两步同样跳过专用改写，实际值需继续追踪 `RegularBase` 和后处理。
- `RegularBase` 的 witness `0x195f88018` 进入 `0x195f8939c`，先构造基础 `Spec`，再调用 `0x195f22008` 处理适应性，并按 idiom 和环境标志选择后续改写。V2 基础构造在 `0x195f204c4` 和 `0x195f20550` 按主题进入两个折射分支，最终在 `0x195f216dc–0x195f21738` 写入 `Spec.refraction`。从写入参数解出深色的内侧归一化高度、位移系数为 0.25、−0.8，外侧为 0.125、0.2，外侧混合权重为 0.3；浅色对应 0.25、−0.5，外侧 0.2、0.25，混合权重为 0.6。两个分支的内侧高度上限均为 20。浅色还根据环境量调整内侧位移上下限。上述是 V2 基础折射输入，侧栏最终统一参数仍取决于版本、状态和后处理。
- 基础配方在 `0x195f21494` 至 `0x195f214d4` 可选择常量背景倍率 0.25，或选用 resolution-adequacy 分支。两张候选倍率表分别为 (0.125, 0.25, 0.5) 与 (0.125, 0.25, 1/3, 0.5)，地址为 `0x1e3f14a90` 和 `0x1e3f14ac0`。常量分支在构造中的另外两个入口也写入 0.25。仍需确认全屏侧栏最终使用哪条分支。

- Windows 全屏 Finder 的侧栏玻璃显式选择零圆角矩形 SDF。此前共享着色器会在半径为零时选择超椭圆，因此单独把半径设为零仍会弯曲侧栏四角。矩形选项由 Finder 侧栏传入。

#### Spotlight 的搜索面板与玻璃合成

- `0x2aded4128` 读取 `WindowAnimationCoordinator._mitosisSmoothness`。认证后的方法槽 `+0x3d8` 对应 `0x2ade9746c`，该方法读取由 `0x2e1b6f360` 指定的字段偏移。初始化在 `0x2ade99178` 写零。`0x2ade89198` 与 `0x2ade89f10` 把 100 传给同一字段的 setter，`0x2ade89b14` 与 `0x2ade8ba88` 把它清零。`0x2adf12410` 将该值传给 `_ShapeSet.init(shapes:smoothness:)`，默认平滑函数的枚举值为 0。`0x2adf1244c` 随后调用 `materialEffect(_:in:)`。100 是此形状集合的平滑度输入。
- 启用路径以 `regular` 为基底，依次应用 `size(.large)`、`adaptive(false)`、`excludingShadow()`、`contentLensing(true)` 和 `interactionState(.disabled)`。缓存槽与 SwiftUI 导出确认了这些选项。元素分为无显式半径时的胶囊和指定半径的圆角矩形。`0x2adf849c8` 至 `0x2adf849cc` 在一条分支将动画协调器的折叠高度乘以 0.5。前面的分支还能从布局记录取得半径，或传入零。这些分支汇合后，在 `0x2adf84a58` 以 `RoundedCornerStyle.continuous` 构造圆角矩形。SwiftUICore 的 `RoundedRectangle.path(in:)` 在 `0x190d15f90` 将圆角样式字节保存到路径记录。证据见 `executables/SpotlightUIInternal-glass-composition.txt` 及同目录的 `SpotlightUIInternal-glass-*.json`。
- Windows 将已移植的 QuartzCore 等半径连续圆角距离函数接到 Spotlight 主面板，按玻璃对象选择轮廓。主面板与快捷按钮在静止态各自绘制。伸缩态的形状集合与前景光学参数见下文。Release x64 构建通过，Dock、菜单与通用着色器均通过离屏编译和链接。

- 在 macOS 26B131 离屏直接构造同一组 `_GlassVariant` 选项，再经 `_ShapeSet` 和 `materialEffect(_:in:)` 合成。启用内容透镜时，`glassForeground` 给出 16 点折射高度、−16 点位移、−3.3 点偏移，以及 6.6 点色散高度、−5 点色散位移和 π/2 的色散方向。Windows 将这些输入接到快捷图标和结果前景的原生分辨率 GPU 通道，按 QuartzCore AIR 中的七点采样权重合成。输入框继续由 Qt 原生控件生成前景像素，并将其送入同一透镜通道。搜索窗口开启动画等到输入框进入 GPU 合成帧后再取样。
- 同一探针中，两个输出 `CASDFLayer` 和一个高光 `CASDFLayer` 都收到 0 或 100 的 `smoothness`，`gaussianRadius` 与 `mergeElements` 都为 0。前景滤镜绑定与层值记录分别见 `artifacts/spotlight-menu-continuation-20261201/native-spotlight-shape-set-foreground.jsonl` 和 `native-spotlight-shape-layer-state.jsonl`。合成器将该值从渲染层字段 `+0x9c` 写入 `0x3a` 管线的首个向量参数。Metal AIR 的第 58 号分支调用 `sdf_union`。它以 `clamp((1 - dot(nA, nB)) / 2, 0, 1) × smoothness` 作为融合范围，对距离作平滑并集并插值两侧法线。Windows 在结果面板伸缩期间，以 100 点平滑度合并主面板与快捷胶囊，背景、边缘高光和前景使用同一距离场，伸缩结束时归零。
- 从参考机补取的协调器指令显示，`0x2ade89198` 写入 100 后，`0x2ade89224` 调用协调器方法槽 `+0x628`，并传入 `0x2ade8ba3c` 闭包，该闭包在 `0x2ade8ba88` 清零。另一分支在 `0x2ade89f10` 写入 100，随后更新元素状态。Windows 在搜索结果伸缩完成或面板隐藏时复位，反向伸缩期间保持融合。原生闭包的完成判据与各查询类型的完整时序仍待确认。切片及哈希见 `artifacts/spotlight-menu-continuation-20261201/native-spotlight-mitosis-callers.txt`。

- macOS 26B131 的离屏 Objective-C 探针确认 `SPUISCalculatorResultBuilder` 为算式与单位换算生成 `SFDetailedRowCardSection` 和 `SFOpenCalculationCommand`，独立按钮使用 `SFCopyCommand`。打开命令的目标是 `com.apple.calculator`。Windows 复用 Spotlight 的紧凑窗口及前景折射，在输入框右侧显示本地计算或换算结果及复制按钮。Ctrl+C 优先复制编辑区选中的查询文字，无选区时复制答案。回车或点击答案请求打开 Windows 计算器。Windows 计算器入口未传递原始表达式。原生证据在 `artifacts/spotlight-menu-continuation-20261201/native-calculation-methods.txt`、`native-calculation-card.txt`、`native-calculation-card-fields.txt` 和 `native-calculation-destination.txt`。

#### Windows 参数与背景来源

- 菜单栏、弹出菜单、搜索、控制中心和通知中心在液态玻璃模式下使用同一个 `ContextMenu` 片元分支。默认折射强度为 1.32，模糊半径参数为 1.15，迭代次数为 2，三项均可由应用材质设置覆盖。半径进入高斯核时还乘以背景采样比例和 1.95，核半宽为向上取整的三倍 sigma。因此 1.15 是应用输入参数，原版滤镜半径仍须从对应变体的最终参数块确认。固定着色使用饱和度 1.354、背景乘数 0.6433 和 RGB 偏移 (0.1191, 0.1500, 0.1525)，再按轮廓边缘叠加高光和下缘色带。源码见 [默认参数](../../src/rendering/liquidglassstyle.h)、[高斯核](../../src/rendering/qtglassflowscene.cpp) 和 [片元着色器](../../src/rendering/shaders/scene_fragment.glsl)。
- Finder 侧栏的 `WidgetGlass` 保持 `Standard` 表面，通过 33 ms 定时器请求以 Finder 窗口为目标的下层合成帧，取样区每侧加 32 逻辑点。首帧等待完整的下层窗口采集。侧栏叠色为深色 `#50282828`、浅色 `#50eeeeee`，由 QML 在玻璃之上绘制。原版已确认的 `WithinWindow` 仍只对应 `FIVisualEffectView` 内容区；侧栏本身的采样范围与混合参数待追踪。源码见 [采集实现](../../src/finder/WidgetGlass.cpp) 和 [主题参数](../../src/shell/assets/shell-theme.json)。
- Dock、搜索、控制中心、菜单栏和通知中心的 `ShellSurface` 公共初始化启用实时背景。背景采集通过下层窗口重建。菜单栏仅在背景显示或正在展开时持续采集。弹出菜单从 `DesktopCapture` 取得完整的采集区域，再合成下层玻璃窗口。菜单移动、调整大小或捕获源失效后等待新的完整帧。桌面卡片拖动时也使用下层窗口采集，显式关闭实时背景时的壁纸模式仅用于卡片静置。Dock 另设窗口区域，并以 `WM_NCHITTEST` 区分 Dock 命中区与透明区。源码见 [宿主初始化](../../src/shell/shellsurface.cpp)、[菜单栏](../../src/shell/menubarwindow.cpp)、[弹出菜单](../../src/ui/liquidglassmenu.cpp)、[背景采集](../../src/rendering/liquidglasswidget.cpp) 和 [Dock](../../src/shell/dockwindow.cpp)。

## 组件与材质的静态关联

| 组件 | 本机二进制证据 | 待核实的运行时关联 |
| --- | --- | --- |
| Dock | `executables/Dock.txt` 记录了玻璃背景滤镜、SDF 位移和高光效果、`CASpringAnimation`，以及 `DOCKTileLayer` 的材质变体和采样分组方法 | 台面和图标各自的配方、图标重排与放大所用弹簧参数 |
| 菜单栏 | `executables/MenuBarAgent.txt` 记录了 `CABackdropLayer`、SDF 材质效果和 SwiftUI 的 `GlassEffectHost` | 菜单栏与各类下拉面板的背景采样和主题切换条件 |
| Finder | `executables/Finder.txt` 记录了 `FIVisualEffectView`、`TDefaultVibrancyVisualEffectView` 和状态栏的 `updateSeamlessBackgroundMaterial` | 工具栏、侧栏、状态栏和文件区的材质边界与滚动联动 |
| Spotlight | `dyld/cache-search/SpotlightUIInternal.txt` 记录了带 `smoothness` 与 `enabled` 参数的 `_glassBackdropLayer` | 搜索空状态、结果列表和预览区的采样范围与变体 |
| 控制中心 | `executables/ControlCenter.txt` 导入了 SwiftUI 的 `_Glass.controlCenter`、`_Glass.slider`、`subvariant` 和 `GlassEffectContainer` | 根面板、详情、按钮和滑块各自的变体绑定 |
| 通知中心 | `executables/NotificationCenter.txt` 导入了 `_Glass.notificationCenter`、`GlassEffectTransition.matchedGeometry` 和 `GlassEffectContainer` | 侧栏、卡片堆叠与详情的变体绑定及切换时间线 |

Windows 外壳面板当前默认使用共享场景的 `ContextMenu` 表面，Dock 台面另有 `Dock` 分支。组件导入的符号可作为核对独立表面参数的入口，各模块的实际参数需从调用点或资源绑定取得。

控制中心主程序的 `0x10027ed30` 对 regular 玻璃应用 `menu` 子变体，随后关闭自适应。另有两个直接调用 controlCenter 变体的位置 `0x10027ef00` 和 `0x1004ad02c`，见 `ControlCenter-glass-variants.txt`。

实时活动的 `ContentBackgroundView` 在 `0x10016ea38` 取得 `_Glass.slider`，在 `0x10016ea68` 将它与 identity 材质混合。Swift 字段描述符和访问器将混合权重关联到 `__isTracking`。追踪时权重为 0，保留 slider 材质。空闲时权重为 1，得到 identity 材质。证据见 `ControlCenter-slider-state.txt`、`ControlCenter-slider-state-writers.txt` 和 `ControlCenter-slider-type-offsets.txt`。

`ModuleStackSlider` 从 `0x10062e7d0` 等位置调用 `SolariumSlider` 的元数据访问器。`SolariumSlider` 在 `0x1005feeb0` 设置 `sliderThumbVisibility`。编辑时提供 `.automatic`，禁用时提供 `.hidden`，启用且空闲时读取环境中的 `_sliderKnobVisibility`。SwiftUICore 的 `Visibility` 字段描述符 `0x1914df734` 依次列出 `automatic`、`visible`、`hidden`，`isVisible(automatic:)` 在 `0x19115d0e0` 对应检验这些取值。`__Key_sliderKnobVisibility` 的默认值由 `0x10033922c` 写入，值为 `.automatic`。证据见 `ControlCenter-slider-caller-map.txt`、`ControlCenter-slider-modifier-arguments.txt`、`SwiftUICore-slider-visibility.txt` 和 `ControlCenter-slider-environment-default.txt`。Windows 控制中心在系统后端报告音量或亮度不可用时隐藏对应滑钮，继续显示轨道与当前值的填充，恢复可用时重新显示滑钮。Release x64 应用和测试已构建，5 个控制中心用例通过，滑钮用例另在 125% 缩放通过。日志为 `windows-control-slider-regression.log` 和 `windows-control-slider-dpi125.log`。

紧凑模块的 `CompactModuleSliderView` 在 `0x1001782cc` 调用环境值计算函数，该函数只返回 `.automatic` 或 `.hidden`。SwiftUI 的 `DesignLibrarySlider` 在 `0x19abe4ffc` 读取可见性，并将三个枚举值分别转交 DesignLibrary。共享缓存跳板确认实际使用 `CustomizableSlider` 构造器和 `sliderKnobVisibility` 修饰器。`CustomizableSlider` 在 `0x195db68b4` 仅将 `.visible` 设置为 `knobVisible`。该值传入 `BaseSlider`，为 false 时在 `0x195e15678` 跳过独立滑钮构造。拖动状态以指针所在位置减去轨道起点与半个滑钮长度，再除以可用行程并限制范围。证据见 `ControlCenter-compact-slider-render-and-tracking.txt`、`SwiftUI-slider-cache-bindings.txt` 和 `DesignLibrary-slider-gesture.txt`。

- `DisplayView.body` 在 `0x100234574` 用实际亮度绑定构造 `ModuleStackSlider`，后者在 `0x10062e7d0` 进入 `SolariumSlider`。`SoundView` 的详情分支在 `0x10055648c` 用实际音量绑定构造同一控件。已追踪的详情路径未发现将滑钮可见性覆盖为 `.visible` 的绑定。证据见 `ControlCenter-slider-layout-callers.txt`。
- `CompactModuleSliderView` 在 `0x10017873c` 为常规紧凑模块选择 `.small`，另一显示器条件分支选择 `.regular`。详情路径未发现尺寸覆盖，SwiftUICore 默认为 `.regular`。DesignLibrary 将两者映射为 small 和 medium，并从 `0x195f9b090` 的表读取轨道跨轴尺寸 4 和 6 点。证据见 `ControlCenter-slider-size-verified.txt`。
- DesignLibrary 的 `MacLinearSliderTrackFillLayout` 在 `0x195e191e8` 起按滑钮长度计算填充端点。`BaseSlider` 为常规 small、medium 返回 18、20 点的滑钮长度。对于归一化值 `p`、滑钮长度 `L` 和轨道宽度 `W`，有效长度 `E = L × min(1, min(p, 1 − p) / 0.02)`，端点是 `E / 2 + p × (W − E)`。靠近任一端点的 2% 行程内，有效长度逐渐降至零。证据见 `DesignLibrary-slider-fill-layout.txt`。
- Windows 根面板和详情分别绘制高 4、6 个逻辑像素的轨道，应用上述填充算法，并以 18、20 个逻辑像素的滑钮长度计算指针行程。按下和拖动均将指针位置减去轨道起点及半个滑钮长度，再按有效行程换算为音量或亮度。从轨道端点开始拖动时也使用同一映射。Windows 也用该映射提交鼠标释放点，避免合并的移动事件丢失末端位置。收到不可用状态时立即结束跟踪，随后以系统快照同步轨道并阻止写回。Release x64 应用和测试通过构建。Windows 上 6 个控制中心用例通过，其中音量和亮度验证了常规与详情轨道、填充端点、点击定位、从端点拖回中间和禁用，并在 125% 缩放下再次通过。日志见 `windows-control-slider-pointer-scale-1.log` 和 `windows-control-slider-pointer-scale-1.25.log`。显示器条件分支、轨道配色和拖动时的光学状态仍需核对。

## Dock 动效字段

`executables/Dock-motion-disassembly.txt` 记录了对 26B131 Dock 可执行文件的只读反汇编。初始化函数从配置读取值，转换失败时写入下表的默认值。访问器从对象字段读取这些值。

| 字段 | 默认值 | 写入位置 |
| --- | ---: | --- |
| `bounceInitialDuration` | 60 | `0x1001a6740` |
| `bounceSecondaryDuration` | 3 | `0x1001a679c` |
| `bounceSecondaryInterval` | 60 | `0x1001a67f4` |
| `genieSpeed` | 0.5 | `0x1001a685c` |

- 应用请求注意时，`Tile.setNeedsAttention:` 向 `setNeedsAttention:withDuration:` 传入 `bounceInitialDuration`。`Tile._setWantsAttention:eventQueue:` 在 `0x100030b3c` 读取初始时长和间隔，将二者之和及间隔分别乘以 `10⁹`，传入 `dispatch_time` 和 `dispatch_source_set_timer`。默认定时器在 120 秒后首次触发，随后按 60 秒间隔调度，后续请求时长为 3 秒。`handleDockEventAddBounce:context:` 是普通弹跳事件的独立入口。
- `DockBar.autoHideSpeed` 从对象偏移 `0x1bc` 读取单精度浮点数。`0x1001bb604` 至 `0x1001bb648` 将 `autohide-time-modifier`（默认 1）乘以 60 后保存。`startAutoShow` 与 `startAutoHide` 以逻辑点计算 `floor(1 + ln(1 + distance / 2))`，再乘以该系数得到毫秒时长。插值器 `0x10022eff4` 的余弦分支为 `0.5 - 0.5 × cos(π × progress)`。
- Windows Dock 已按同样的时长公式和余弦曲线滑动。实际位移采用 Windows Dock 的收起距离，中途反向从已显示位置重新计算时长。静态调用证据见 `executables/Dock-motion-preference-uses.txt`、`Dock-motion-timing.txt` 和 `Dock-auto-hide-*.txt`。

## Dock 普通弹跳与 Genie

- 普通应用启动由 `handleDockEventAppLaunch:alreadyExists:appLaunch:context:` 进入 `Tile.updateBouncing`，以 700 毫秒为周期重复抛物线，350 毫秒达到峰值。绘制路径 `0x100012138–0x1000121f0` 的峰高为 `6 + 0.2 × (跨轴磁贴尺寸 − 8)` 点。Windows 在检测到同一应用的窗口后于下一次落点停止。
- 显式弹跳请求经 `handleDockEventAddBounce:context:` 进入独立分支，三段抛物线的时长为 500、326、212 毫秒，峰值依次为首段的 1、0.5、0.25 倍。两条路径的调用点和测量记录见 [Dock 与小组件真机核对](Dock与小组件真机核对.md)。
- 最小化与还原的 Genie 路径在 `0x100053db4` 和 `0x100054664` 读取 `genie-speed`，缺省传入 0.5 秒。时长由管理器字段 `+0x10` 传递给动画字段 `+0x20`，每帧使用经过时间除以时长计算进度。相应记录为 `Dock-genie-duration-callers.txt`、`Dock-genie-preference.txt` 和 `Dock-genie-frame.txt`。Windows 的 Genie 默认时长为 500 毫秒。每帧以线性时钟推进几何计算。比例与标准窗口动画继续使用各自的主题曲线。
- Genie 对象的帧更新函数 `0x10006933c` 将运行时间裁剪到动画时长并除以时长，在 `0x1000693e0` 按起始和目标进度做线性插值。后续按 Dock 方向构造网格，`0x100069690` 和 `0x1000696a0` 的余弦用于几何阶段，`0x100069c80` 把网格交给 SkyLight。两个几何阶段的时序权重取决于两侧偏移、主轴距离与重叠，通过对数和反余弦计算阶段间隔。网格辅助函数按余弦边界的中点误差细分，见 `executables/Dock-genie-phase-equations.txt`。Dock 在 `0x10006ab4c` 和 `0x10006ab58` 保存窗口和目标矩形，随后按方向写出每行两个顶点。网格把首末行之间的纵向距离线性映射到源窗口高度。顶点布局见 `executables/Dock-genie-grid-coordinate-binding.txt`。Windows 最小化时使用两段相位、余弦边界、重叠回移和自适应细分生成网格。窗口快照按网格行之间的四边形绘制，DWM 实况缩略图使用从同一网格插值得到的矩形条带。仍待验收的是 SkyLight 的像素插值、DWM 条带的像素覆盖、不同 DPI 和方向的端到端表现。原生最小化调用 `0x100053e94` 传入进度方向 0→1，还原调用 `0x10005492c` 传入 1→0。方向参数在 `0x1001cd340` 至 `0x1001cd350` 转成两个端点。Windows 已在 Dock 应用图标、独立缩略图和对应菜单的窗口打开入口接入反向 Genie。Windows 沿用最小化前最近一次有效的窗口边界。首次发现时已最小化的窗口使用系统窗口放置记录。还原时反向使用原网格，并在末帧发出 `SW_RESTORE`。若在最小化尚未完成时点击 Dock，当前动画从已显示进度反转。普通窗口放置记录与最终可见边界的多屏路径，以及 Windows 合成器交接的逐帧效果仍需验证。按用户要求，最大化窗口复刻退出验收范围。

## 新增依赖提供的实现入口

- `DesktopServicesUI` 暴露 `TFolderAnimationOverlay`，初始化参数包含文件夹动效种类、内容缩放和图像提供者。
- `WindowManager` 暴露 `TransitionDisplay` 的目标矩形和 `TransitionAnimation` 值，后者包含普通动画、手势跟踪和直接完成三个分支。
- 文件夹图像、通知与小组件的运行时状态和动画仍需从上述新增框架和主程序的组装调用追踪。

## 通知摘要动效

从 `control-notifications-widgets.tar.gz` 直接解析 UserNotificationsKit 的四份 `SummaryExampleAnimationMacOS*.ca/main.caml`。深色、深色 Gen2、浅色版本分别含 43 个 `CASpringAnimation` 节点，浅色 Gen2 含 47 个。描述包括缩放、位置、宽度、不透明度及高斯模糊半径。深色版本的第一个缩放弹簧记录了质量 3、刚度 500、阻尼 1000、初速度 0、声明时长 0.8 秒和自动重算时长标记。这四份资源属于通知摘要演示。通知分组展开和收起的实时路径见下节。

## 通知中心实时路径

- 主程序在 `0x100041ff0` 取得 matchedGeometry 玻璃过渡，并在 `0x100042010` 将其应用于视图。另有两个实际调用 `_Glass.notificationCenter` 的位置，分别为 `0x10005f978` 和 `0x10011a4f8`。两者均调用 `forceSubdued`，第二处还与 identity 材质做混合。
- 主程序有三处相邻的 SwiftUI 弹簧构造函数，响应时间和阻尼比分别为 0.20 秒与 1.0、0.35 秒与 1.25、0.30 秒与 1.25，混合时长均为零。0.35 秒的弹簧在 `0x1000eeecc` 与 `0x1000fcfcc` 被 `NSAnimationContext.animate` 消费，调用路径有 `HideAddSheet` 与 `ShowAddSheet` 标记。隐藏闭包将 AppKit 窗口的 y 坐标减去一整个窗口高度再调用 `setFrame:display:animate:`，完成后调用 `close`。其余两组仍待绑定具体状态。取证在 `NotificationCenter-glass-motion-disassembly.txt`、`NotificationCenter-glass-motion-callers.txt` 和 `NotificationCenter-spring-constants.txt`。

- 展开和收起分别在 `0x1001d7f0c` 和 `0x1001d5d84` 将类型码 6 送入动画队列。Swift 枚举描述符及字符串跳表确认该类型是 `expandCollapseGroup`。队列闭包写入同一组状态字段，展开写 0，收起写 1。队列在 `0x1001f4f9c` 调用动画包装器，再于 `0x1001e1b18` 进入 `withAnimation`。包装器使用 `0x1001910a4` 初始化的弹簧。构造函数读取响应参数 0.30 秒和 bounce −0.20，换算为质量 1、刚度 `(2π / 0.30)²`、阻尼 `2 × 1.25 × 2π / 0.30`，初速度为 0。证据见 `executables/NotificationCenter-group-transition.txt`。

Windows 通知组接入这组弹簧参数，玻璃、文字和命中区从同一帧布局计算。卡片从堆叠位置过渡到列表位置，下方内容同步移位。同组中途反向时，Windows 取当前展开比例与解析速度，重新计算两个指数项的系数。该做法等价于在原过阻尼响应上叠加一个从静止开始的新目标阶跃。原版构造器在 `0x10019114C` 跳转到 `0x1002BE604`，绑定到 SwiftUI 的 `Animation.interpolatingSpring(mass:stiffness:damping:initialVelocity:)`，见 `NotificationCenter-glass-motion-bindings.txt` 和 `NotificationCenter-glass-motion-callers.txt`。禁用动效时立即提交目标状态。原版的 withAnimation 包装器在 `0x1001F4F6C` 至 `0x1001F4F9C` 建立动画闭包与完成闭包，完成路径在 `0x1001F5790` 至 `0x1001F57AC` 枚举本批次闭包。Windows 仍用同一个渲染帧时钟，逐应用组保存起点和开始时间，操作另一组时已在运行的弹簧继续原有进度。原版批次调度和完成判定仍待定位。原版同组重叠事务的合并与完成时序，以及卡片位置和透明度的插值与收尾阈值仍待核对，通知中心专用玻璃材质仍待对齐。

26B131 的 NotificationCenter 可执行文件在文件偏移 0x308DF0 包含点击后清除通知组的日志文本。Windows 折叠通知组的关闭按钮复用按应用清除接口，展开后的通知卡片仍能逐条清除。组清除会请求 Windows 通知平台移除对应记录。

arm64e 切片中的日志交叉引用位于 0x10011AFEC，后续调用从 0x10011B084 进入 0x1001C539C，组路径在 0x1001C553C 传递更新闭包。Swift 字段表另记录 NotificationGroup 的 _countPendingDeletion。Windows 通知列表暂时隐藏本轮尚未确认或仍在排队的系统清除项，保留最近的系统快照。清除失败时仍存在的项目恢复显示。arm64e 字段描述符 0x10031F8A4 将 __hovered 和 closeAction 归到 NotificationsContentSmallCloseButton。列表模型 0x10032431C 跟踪鼠标所在通知及显示悬停按钮的项目。Windows 卡片在悬停或键盘焦点所在时显示关闭按钮，折叠组只在最上层卡片提供组关闭操作。滚动、展开收起或刷新导致卡片重排时，项目按当前鼠标位置重新计算命中区，并同步关闭按钮、光标和提示文字。原版按钮位置、显示动画和清除过渡的曲线仍待核对。

## 小组件添加面板

- `ShowAddSheet` 在调用弹簧前将窗口矩形向 AppKit 的负 y 方向偏移一个窗口高度，然后动画到原目标矩形。`HideAddSheet` 对当前窗口做同样偏移，并在完成后关闭窗口。两条路径都通过 `NSAnimationContext.animate` 调用窗口动画代理的 `setFrame:display:animate:`。位置与闭包证据见 `NotificationCenter-add-sheet-geometry.txt` 和 `NotificationCenter-spring-closure-bodies.txt`。
- SwiftUICore 的 `Spring(response:dampingRatio:)` 构造函数使用 `2π / response`，默认稳定阈值代码中出现 `0.001`。Windows 使用 0.35 秒响应、1.25 阻尼比的过阻尼方程，用该阈值结束过渡。滑动距离为一个面板高度，移除原来独立的开关淡入淡出。反向从当前显示的位置重新求解，尚未对照原生速度继承和 AppKit 动画桥的最终停止条件。
- Windows 沿用当前组件库的停靠位置、尺寸和缓存帧，真机窗口的布局、玻璃动态采样和逐帧合成仍待验证。

## Windows 验证

Release x64 应用及测试程序构建通过。定向回归实际通过 33 个测试数据项，覆盖 Dock、菜单栏及托盘、Finder、文件操作和快速查看、搜索、控制中心、通知、小组件与窗口管理。Dock 新增用例验证了显隐中途反转时沿用当前位置，并响应减少动态效果。Windows 日志为 `windows-module-verified.log` 与 `windows-function-expanded.log`。普通弹跳更新后的再次回归覆盖 24 个测试数据项，其中包含三段弹跳的峰值、落地和减少动态效果，见 `windows-dock-launch-bounce-regression.log`。 Genie 时长更新后的 5 个测试数据项均通过，见 `windows-genie-timing-regression.log`。 通知布局更新后 Release x64 应用和测试通过构建，11 个定向数据项通过，见 `windows-notification-layout-regression.log`。 另以 Qt 125% 缩放复测通知滚动裁切和小组件内容刷新，两项均通过，见 `windows-notification-layout-dpi125.log`。

组件库弹簧更新后，Release x64 应用和测试程序构建通过。8 个定向数据项通过，60 Hz 下可见运动期间几何更新 P95 为 10.14 毫秒。合成探针延长观测窗口能够覆盖六轮显隐，首轮出现一次关闭后画面差异，复测六轮均无残留。见 `windows-gallery-spring-verified.log`、`windows-gallery-spring-composition-verified.log` 和 `windows-gallery-spring-composition-repeat.log`。

调整 Genie 时钟前的跨模块回归共 16 个功能用例，全部通过。早期日志中的提示框窗口曝光和菜单帧缓冲不透明度两项失败，在单独及跨模块复跑中均通过。见 `windows-glass-refraction-baseline.log` 与 `windows-module-refraction-analysis-regression.log`。

Genie 线性时钟改动后，应用和回归程序通过 Release x64 构建。5 个定向测试数据项通过，覆盖两种最小化方式、外部窗口最小化、Dock 启动弹跳和自动隐藏反向。重新构建后，16 个跨模块功能用例全部通过。见 `windows-genie-linear-clock-regression.log` 和 `windows-module-genie-linear-clock-regression.log`。

Genie 网格改动后，Release x64 应用和测试程序构建通过。在 Qt 缩放 100% 和 125% 下各通过 6 个定向数据项，覆盖网格顶点、重叠和落点、外部窗口已最小化后的 DWM 缩略图、取消动效、Dock 弹跳和自动隐藏。见 `windows-genie-mesh-final-scale-1.log` 与 `windows-genie-mesh-final-scale-1.25.log`。外部窗口自动接管用例单独未通过。该主机的 `SetWindowsHookExW` 返回 126，窗口未附加代理，动画回调未进入。独立探针用应用和测试两个 DLL 及临时目录中的副本均复现。诊断见 `windows-genie-mesh-hook-scale-1.log`。

反向 Genie 接入后，Release x64 应用和测试程序构建通过。Qt 100% 与 125% 缩放各通过 10 个定向测试数据项，覆盖 Dock 应用图标和独立缩略图、首次发现已最小化的窗口、反向过渡、取消动效、网格和 DWM 实况缩略图。另有 16 个跨模块功能用例通过。见 `windows-genie-restore-final-scale-1.log`、`windows-genie-restore-final-scale-1.25.log` 和 `windows-genie-restore-final-modules.log`。单独复跑外部窗口标题栏最小化仍在代理附加阶段失败，见 `windows-genie-restore-final-native-hook.log`。

通知组弹簧接入后，Windows Release x64 应用和回归程序均构建成功。Qt 100% 和 125% 缩放各通过 2 个通知定向用例，另有 22 个跨模块测试数据项通过。见 `windows-notification-group-scale-1.log`、`windows-notification-group-scale-1.25.log` 和 `windows-notification-group-modules.log`。

液态玻璃 CPU 绑定分析期间复测 Windows 现有外壳，8 个数据项通过，覆盖提示框和菜单背景采样、表面参数、通知滚动裁切和 Dock 核心交互。见 `windows-glass-cpu-binding-baseline.log`。

Dock 台面分档圆角更新后，Release x64 应用和回归程序构建通过。Qt 100% 和 125% 缩放各通过 6 个定向测试数据项，覆盖 Dock 三边的三个图标尺寸阈值、固定和放大、自动隐藏反向及反向 Genie。见 `windows-dock-shelf-radius-scale-1.log` 和 `windows-dock-shelf-radius-scale-1.25.log`。另从原始归档提取了两种精度的 `sdf_gen_field` 和 `sdf_gen_gradients`，连同本轮的 `sdf_filter_vert`，共校验 49 份 QuartzCore AIR 模块。

Dock 背景外扩接入后，Windows Release x64 应用和测试程序均构建通过。100% 与 125% 缩放各通过 16 个测试数据项。新用例验证了只位于宿主外的色块参与边缘模糊、整帧像素的 alpha 覆盖率维持一致、外扩在显示器边缘裁切，以及宿主输出仍为原生分辨率。另复测 Dock 交互、反向 Genie、共享高斯模糊、玻璃提示框和首帧背景。见 `windows-dock-expanded-backdrop-scale-1.log` 与 `windows-dock-expanded-backdrop-scale-1.25.log`。

## Finder 组件补采及代码对应（2026-11-29）

通过 LANUse CLI 读取实体 Mac 的系统目录、归档资源和 dyld 缓存。系统为 macOS 27.2.1（26B131，arm64）。此次真机采集仅执行静态读取、归档及校验。参考文件位于 `artifacts/macos-static/26B131/`，每个归档的同名 JSON 记录系统路径、dyld 报告、条目计数和与真机一致的 SHA-256。

| 补采归档 | 内容 | 文件条目 |
| --- | --- | ---: |
| `finder-file-provider-coordination` | File Provider、FileProviderUI、FinderSync 协作 override、文件协调及 DesktopServices 启动描述 | 57 |
| `finder-preview-extensions` | Quick Look 生成及缩略图框架、SwiftUI 桥接 | 44 |
| `finder-sharing-archive-services` | 分享框架和扩展、归档实用工具、图标服务及 Launch Services 启动描述 | 169 |
| `finder-launch-helpers-and-generators` | 系统 Quick Look 生成器、Quartz Quick Look 兼容框架、iCloud 目录与配额框架、LaunchServices、文件协调与分享辅助进程 | 2,713 |
| `finder-disk-network-and-extension-dependencies` | Finder 导入的磁盘、网络卷、备份、扩展、ViewBridge、类型识别框架 | 133 |
| `cache-finder-supplementary` | dyld 缓存中的 54 个映像、295 个段和 23 份磁盘可执行文件报告 | 373 |
| `finder-direct-load-commands` | Finder 已识别的 125 个直接加载路径及各自的 Mach-O 元数据 | 126 |

- `finder-quick-look.tar.gz` 中的 `BrowserWindow.nib`、`NewFolderWindow.nib`、`ProgressWindow.nib`、`ProgressErrorView.nib` 及其本地化资源提供布局和提示结构。Finder 的 `TProgressErrorViewController` 方法表包含错误文本、图标及按钮状态。Windows 的文件操作落在 `NativeShell.cpp`、`main.qml` 和 `shellfileoperations.cpp`。
- Finder 菜单归档将新建文件夹和归组选中项分别关联 `cmdNewFolder:` 和 `cmdGroupAsFolder:`。Windows 将空白处右键的新建文件夹接入工具栏和快捷键共用的流程，原生扩展仍通过 Windows Shell 命令分发。
- `TGroupInFolderAnimationController::groupingAnimationDuration`（`0x1000deea8`）传入 0.75 秒和慢速倍率 4。`animateGroupingList` 在 `0x1000e4398` 载入 EaseInEaseOut，反汇编也包含半时长分段、位置、透明度及缩放的独立动画。Windows 本轮实现列表中可见项目向目标文件夹汇聚，默认采用 750 毫秒和 EaseInEaseOut。原版的逐层分段、慢速条件、反向动画及桌面模式仍待复刻。
- AppKit 的导出表包含 `NSLocalOpenPanel`、`NSLocalSavePanel` 和 `NSRemoteFinderOpenPanel`。`windowing.tar.gz` 中有 AppKit 的 `openAndSavePanelService.xpc`。这为分析系统文件选择对话框提供了组件入口。Windows 项目自有选择框在 `macfiledialog.cpp`，第三方进程创建的 `IFileDialog` 及全局资源管理器菜单仍在此次代码覆盖范围之外。

静态证据可确认上述结构、分支和常量。逐帧合成、全部运行时依赖及外观一致性尚未确认。

### Finder 列表归组的两段时序

通过本地 arm64e 二进制解析 Objective-C 调用跳板，将 `animateGroupingList` 的位置和时钟写入对应到 `setBeginTime:`、`setDuration:`、`setFromValue:` 和 `setToValue:`。证据见 `artifacts/finder-motion/macos-static-26B131/Finder-grouping-labeled.txt`。

- 位置的第一段从当前坐标向右移动 150 点，纵坐标保持。取值在 `0x1008d1128`，位置计算在 `0x1000e4910`，时长取总时长的一半。
- 第二段以线性轨迹从横移终点回到原来的横坐标并降到目标文件夹的纵坐标。每项的开始时间是第二段起点加上错峰时间窗乘以序号再除以项目数。错峰时间窗为半段时长乘以 `min(项目数 − 1, 4) / 10`。剩余时长用于位移和缩放。透明度变化从该项剩余时长的中点开始。
- Windows 以逻辑像素复用这些参数。覆盖当前列表可见的选中项，按列表索引排序并用完整选中数量计算错峰。模型刷新后以新文件夹图标位置为锚点，由 QML 绘制图标及文本。原版的窗口合成、背景和未选中行的独立图层、桌面模式、反向动画仍待实现。三秒慢速分支还依赖 Finder 默认设置注册表项 28，当前仅采用正常时长。

### Finder 文件传输冲突提示

本地取证来自 Finder 的 `ProgressErrorView.nib`、简体中文字符串表和 26B131 的 arm64e 指令。NIB 将三个按钮绑定到 `leftButtonPressed:`、`middleButtonPressed:`、`rightButtonPressed:`，并单独绑定 `applyToAll` 和 `applyToAllButtonIsHidden`。`TSkipKeepBothReplaceConflictViewController` 在 `0x1002C2D9C` 调用 `optionKeyDown` 与 `showKeepBothByDefault`，在 `0x1002C2F34` 依据其结果设置左键的处理方式。原始连接表、标签和反汇编保存在 `artifacts/finder-motion/macos-static-26B131/Finder-transfer-conflict.txt`。

Windows 的 Finder 和 Dock 文件夹堆栈在传输窗口中共用冲突视图。左键默认显示「保留两者」，按住 Alt 切换为「跳过」。同时有多个冲突时可以将所选处理方式用于剩余冲突。保留两者在现有文件名后尝试数字序号，正式写入沿用无覆盖的暂存发布。剪切粘贴后，跳过的项目仍在剪贴板。Windows 在开始写入前逐项确认冲突，随后在同一个窗口中替换为实时进度视图。Finder 从窗口模态切换为非模态时，Qt 会重新显示同一窗口。原版进度窗口内的过渡动画、按操作记录选择默认按钮、文件夹合并和权限变体仍待实现。

26B131 的 Finder 菜单归档对象 632 将「添加到边栏」连到 `cmdAddToSidebar:`，命令编号 60，快捷键为 Control–Command–T（掩码 0x140000）。Windows 按项目的修饰键映射使用 Ctrl+Meta+T，与文件菜单共用收藏命令。原版验证入口 `0x1000A79B8` 在交给 `0x1000A7A9C` 前将项目数量与 10 比较。后者遍历候选项，经 `0x1000A7B3C` 和 `0x1000716D8` 检查，并可在找到候选时提前返回。执行入口在多项路径进入 `0x1000EF1D8`，逐项分派。切片见 `executables/Finder-add-to-sidebar.txt`。Windows 将 10 应用于总选择数。一次保存选中的未收藏目录，混合选择仅处理目录，无符合条件的目录时停用菜单及快捷键，文本编辑焦点期间也停用快捷键。原版对非目录对象及特殊位置的分类仍待解析。

Finder 菜单归档的 Deselect All 项对应 cmdDeselectAll:，修饰掩码 0x180000 表示 Option–Command。Windows 的 Ctrl+Alt+A 与编辑菜单共用取消全选命令。焦点在文本控件时取消文字选择，其余情况下取消当前文件选择。

Finder 的 cmdOpenAltBrowse:（0x1006D3D24）读取 inBrowseMode 和 boolForRegID: 0x10，在 0x1006D3D90 构造窗口选项。菜单验证函数 0x1000A7458 根据同一条件选择中文资源 FV17（在新标签页中打开）、FV7（在新窗口中打开）或 FV8（在此窗口中打开）。Windows 的文件菜单及 Ctrl+Meta+O 按 finder/preferFolderTabs 在前两种行为之间选择，默认沿用项目的标签页行为。验证入口调用 0x1000A8C50 遍历所选节点并在找到符合条件的节点后返回。Windows 允许一次打开多个所选目录，先保存所选路径，再按偏好为每个目录创建标签页或窗口。混合选择只处理目录，非目录节点的原版行为仍待确认。Finder 菜单归档的 Preferences 项使用 cmdPreferences: 和 Command–逗号。Windows 的「访达 → 设置…」与 Ctrl+逗号共用命令，打开项目设置的「窗口」页，其中「访达」分组提供该开关。开关使用现有桌面偏好存储，菜单和快捷键在下一次调用时读取当前值。原版的 cmdToggleToolbar:（0x1004193E8）读取 inBrowseMode，反转后交给模式切换入口。Windows 将工具栏隐藏映射到 FV8，打开第一个可用目录时复用当前标签页。若同时选中多个目录，其余目录各用独立窗口。多选在原版 FV8 分支的分配规则及独立 Finder 设置窗口仍待确认或实现。

26B131 的 Finder 菜单归档中，命令编号 26（用所选项目新建文件夹）、104（使用群组）、125（切换边栏）与 141（切换全屏）都使用 Control–Command（0x140000），分别绑定 N、0、S、F。边栏命令编号 126 另有 Option–Command–S（0x180000）。Windows 按现有修饰键映射绑定 Ctrl+Meta+N、Ctrl+Meta+0、Ctrl+Meta+S 和 Ctrl+Meta+F，并保留群组的 Ctrl+Alt+0、边栏的 Ctrl+Alt+S 及全屏的 F11。用所选项目新建文件夹退出旧的 Ctrl+Alt+N 绑定，避免与通知中心默认全局快捷键重叠。Windows 系统保留组合的实际分派受系统设置影响。

Finder 的 animateToBrowseMode: 在 0x100418360 读入 0.25 秒并传给 0x100139E74。该辅助函数通过 NSAnimationContext 开始分组、允许隐式动画并设置时长。分组内的 configureSidebarForMode:（0x1006B1A40）在离开浏览模式时收起边栏，回到浏览模式时读取注册项 0x2A 决定是否重新展开。单独切换边栏的 cmdToggleSidebar:（0x1006B2978）默认传入 0.30 秒，validateToggleSidebar:（0x1000A20DC）先按实际显示状态设置菜单标题，再返回 inBrowseMode 作为可用条件。AppKit 的分栏控制器在 0x18A972CBC 读取动画组的时长和缓动函数，再用 animationForKey: 查询 collapsed 属性。该查询在无自定义动画时回退到 NSSplitViewItem 的 defaultAnimationForKey:（0x18A5FD0B0），后者为该属性创建时长 0.25 秒的约束常量动画，并使用 QuartzCore 的 kCAMediaTimingFunctionEaseInEaseOut。分栏控制器在 0x18A972D20 和 0x18A972D40 以分栏项目动画的时长和曲线覆盖组参数。Finder 在创建这组动画之前，于 0x1004183CC 调用 configureToolbarForMode:，再由该方法调用 NSToolbar 的 setVisible:。Finder 的 BrowserWindow.nib 将 TBrowserWindow 的 NSWindowStyleMask 设为 0x800F，包含 FullSizeContentView。AppKit 的 NSThemeFrame 在 0x18A4DAF50 分辨全尺寸内容视图。隐藏工具栏时，该样式在 0x18A4DB04C 跳过工具栏高度扣减。恢复工具栏时，常规窗口沿用现有内容边界并在标题栏重新安装工具栏视图。需要改变窗口外框的分支才调用 0x18ACAA08C，以工具栏静态位图和 animationResizeTime: 驱动过渡。原版标题栏的精确内边距、文字定位及特殊窗口状态下的几何仍待确认。

Finder 的 cmdNewTab:（0x10039BF00）以空目标和 tabbing mode 1 调用 createFrontFinderWindowWithTabbingMode:target:。标签栏加号的 newWindowForTab:（0x100418E80）转发同一命令。已有前台浏览窗口时，创建函数在 0x10039BFB8 查询标签组的 isTabBarEnabled，为假时直接返回。浏览窗口在附属对话框打开和关闭时分别在 0x10041A9F4 和 0x10041AA78 切换该状态。空目标在 0x10039BFF4 解析为 defaultWindowTarget，随后继续按新建窗口流程创建并决定是否附加为标签。defaultWindowTarget（0x10003FB40）读取注册项 0xEC 的预设类型，并可通过注册项 0x177 解析自定义 URL。

通用设置的目录选择分支在 0x1007A86C4 禁止选择文件，在 0x1007A86D0 允许选择目录，并于 0x1007A8918 将选择面板附在设置窗口上。回调在 0x1007A8AB8 检查确认结果，随后在 0x1007A8AC4 读取面板的单个 URL。更新代码分别在 0x1007A8568 和 0x1007A85FC 写入目标类型和 URL 字符串。

Windows 在设置的「窗口 → 访达」提供新建窗口目标，包含最近使用、个人文件夹、桌面、文稿、电脑及「其他…」。目录选择器以窗口模态打开，按下「选取」才保存目录 URL，取消会保留原位置。预设索引和目录 URL 共用一个设置项，已有预设值可以继续读取。新建窗口和新建标签页共享该设置。用菜单、快捷键或标签栏加号新建标签页时，窗口中的连接服务器和重命名对话框会暂停该命令。默认沿用 Windows 的最近使用文件夹，目标无法解析时回退到个人文件夹。iCloud 位置及原版目录选择面板的动画仍待补齐。

AppKit 的 mergeAllWindows: 由 NSWindowStackController 的 mergeAllWindowsWithWindow:（0x18ACB8554）处理，使用当前窗口的标签组。枚举函数在 0x18ACB878C 以选项 0 调用 NSApplication 的 enumerateWindowsWithOptions:usingBlock:，后者在 0x18A3F6568 读取窗口集合的 allObjects。集合的具体枚举顺序仍待确认。候选回调在 0x18ACB8848 排除当前窗口，在 0x18ACB8858 验证标签合并标识，在 0x18ACB8874 排除当前标签组。普通合并分支在 0x18ACB8B0C 移除源组中的窗口，再于 0x18ACB8B9C 加入目标组。拆分命令经 0x18ACB979C 处理，在 0x18ACB98CC 从标签组移除实际窗口。在允许层叠的路径中，依次调用 cascadeTopLeftFromPoint: 并将该窗口置前。

Windows 的合并命令按桌面窗口层叠顺序追加各源窗口的标签，保留目标窗口及其当前标签。项目仅合并可见、未最小化且可以操作标签的 Finder 浏览窗口。拆分后沿用源窗口的边栏、路径栏、状态栏和预览设置，常规窗口还沿用源尺寸并按项目的层叠偏移放置。两种操作均直接恢复原标签路径、历史、搜索条件和选择集，避免临时不可访问的路径在传递时被替换。窗口组原位切换、跨桌面合并和原版合并及拆分动画仍待实现。

AppKit 的 NSTabBar 在 0x18A9A0BF4 将按钮容器的边界向外扩展 80 点来判断脱离标签栏。放置位置通过 _visibleTabIndexAtPoint:stackingRegion: 解析，跨窗放置由 NSWindowStackController 在 0x18ACB6E70 验证窗口并于 0x18ACB755C 插入指定位置。Finder 的窗口级 performTabDragOperation:（0x10041B330）再次验证标签，然后把目标组的窗口数量作为插入索引，并将加入的最后一个标签置前。该路径允许在没有可见标签栏时向目标窗口末尾添加标签。

Windows 支持在同一标签栏拖拽排序、跨 Finder 窗口按位置插入，以及拖到另一 Finder 窗口内容区后追加到末尾。拖出源标签栏外扩 80 个逻辑像素的区域后，可将多标签窗口中的标签拆成独立窗口。拆分位置使用松手点和鼠标按下时相对窗口的偏移。拖拽使用 Windows 的启动距离。AppKit 的 _updateDragReorder:（0x18A9A35B4）更新拖拽点和放置索引。索引改变时，NSTabBar 在 0x18A9A04CC 请求带动画的布局更新，_beginAnimationGrouping（0x18A996494）设置 0.15 秒和 kCAMediaTimingFunctionLinear。被拖按钮的独立布局函数在需要动画时也读取 0.15 秒（0x18A997510）。

Windows 在同一标签栏内让被拖标签按抓取偏移跟随指针，并以 150 毫秒线性滑动相邻标签。松手后被拖标签滑入目标槽位，再提交顺序。Escape 或鼠标抓取丢失会取消并恢复原位置。提交时保留标签栏的横向滚动位置。原版跨窗合并和拆分时的新旧窗口动画仍待实现。

Finder 菜单归档对象 986 将「显示所有标签页」关联到 `toggleTabOverview:`（命令编号 123），反斜线键与 Shift–Command 修饰掩码 0x120000 位于同一条目。AppKit 的 `__cstring` 保留 `Exit Tab Overview`（0x18B8055A3）和 `overviewVisible`（0x18B86B3AF），`toggleTabOverview:` 位于 0x18B847184。Windows 在「显示」菜单同组加入总览入口，快捷键映射为 Ctrl+Shift+反斜线。总览复用标签拖动用的内容缩略图，以可滚动网格呈现此窗口的各标签页。可用方向键移动焦点，Enter 或空格切换，Escape 退出。两个及以上标签页时开放入口，布局、150 毫秒淡入淡出、缩略图内容及返回焦点规则是项目当前实现，原版窗口布局、精确过渡和单标签可用条件仍待定位。

NSTabBar 的 _tabDragResultForEventTrackingWithStartEvent: 在 0x18A99FED0 向 NSEvent 请求周期事件，初始延迟与周期均使用 0x18B7EDA68 中的 0.05 秒。_visibleTabIndexAtPoint:stackingRegion:ignorePointsOutsideOfLayoutBounds: 在 0x18A99AEC8 至 0x18A99AF0C 用布局宽度和堆叠边界识别左右滚动区域。_autoscrollButtonsForStackingRegion:（0x18A9A06AC）按方向每次移动 10 点，将滚动限制在内容边界内。跨窗拖拽路径在 0x18A9A214C 调用同一滚动方法。Windows 在同窗和跨窗拖拽中使用 50 毫秒的计时间隔和 10 逻辑像素步长，沿标签栏两端滚动并重新计算插入位置。现有 Windows 标签栏为等宽标签，边缘触发区采用 24 逻辑像素，窄栏缩至半宽。

AppKit 在 `0x18A9A392C`、`0x18A9A3958`、`0x18A9A3984` 分别取得迷你窗口、普通标签和固定标签图像，在 `0x18A9A3A4C` 交给拖动控制器。迷你窗口在 `0x18ACB76AC`、`0x18A9A12EC` 和 `0x18A9A164C` 读取窗口内容，宽度为 `round(min(layoutWidth × 0.75, 225))`，高度保持比例。`0x18A9A0C60` 和 `0x18A9CD350` 给出居中热点、黑色阴影、0.8 alpha、5 点模糊半径和 AppKit 坐标的 −1 纵向偏移。控制器在 `0x18AADDE58`、`0x18AADDF18` 和 `0x18AAA7F24` 更新状态、图像位置和交叉淡化。`0x18AADCF4C` 的取消路径使用 0.15 秒。反汇编取自本地 `cache-windowing` 归档，输出为 `executables/AppKit-tab-drag-preview.txt`。

Windows 拖入其他 Finder 的标签栏时显示普通标签，拖入其内容区或超出源标签栏脱离边界时显示迷你窗口。迷你窗口以标签栏宽度代入上述公式，复用源标签的文件列表、图标、画廊或废纸篓模型并按源窗口宽高比缩放。透明浮层透传输入，跟踪全局指针，窗口在取消、释放、源窗口隐藏或销毁时收尾。预览切换使用尺寸插值及交叉淡化。取消先切回普通标签，再用 150 毫秒移动到源标签栏可见位置。AppKit 在 `0x18AADCF74` 先应用控制器偏移 `+0x08` 所存图像，在 `0x18AADCFF8` 至 `0x18AADD008` 换算以中心对齐的起点，并在 `0x18AADD0C8` 读取 0.15 秒。源窗口隐藏和关闭时直接清理。

项目仍使用 Windows Finder 的现有标签标题和迷你窗口组件。列视图的迷你窗口目前呈现活动列的列表，工具栏细节、滚动位置、侧栏原生玻璃和固定标签图像尚未复现。预览切换时长采用项目的 150 毫秒线性过渡，Qt 阴影以有效参数逼近 AppKit。三种原生图像的精确切换阈值、缓动、缩略图合成，以及成功合并和拆分时的窗口过渡仍待补齐。本轮 Release x64 构建和四份改动 QML 的静态编译通过，构建日志为 `windows-finder-tab-preview-build.log`。

Finder 的 validateToggleToolbar:（0x1000A21E0）在窗口处于全屏时禁用菜单，工具栏已显示时还要求 tabbedWindows 数量小于 2。工具栏隐藏时可恢复显示。Windows 将同一条件用于菜单、快捷键和命令入口。

Windows 直接在同一标题栏行内切换工具栏与窗口标题，沿用项目的标题栏高度和字体参数。边栏隐藏时，工具栏为窗口按钮留出横向空间。显示工具栏时按手动设置恢复边栏。单独切换边栏的菜单和快捷键仅在浏览模式下可用，两种边栏过渡均使用 AppKit 分栏项目的 250 毫秒和三次贝塞尔缓入缓出。窗口按钮在过渡中保持原坐标，背景材质保持完整宽度并由内容区逐步覆盖，避免逐帧调整背景窗口。

### Finder「前往」菜单

26B131 的 Finder 菜单归档中，命令编号 153–157、159 和 165 分别对应最近使用、文稿、桌面、下载、个人、电脑和共享。F、O、D、H、C 和 S 以大写字符配合 Command 掩码编码。下载以小写 l 配合 Option–Command 掩码 0x180000 编码。编号 146 和 147 将 Command–上箭头与 Option–Command–上箭头交给同一个 cmdOpenParent: 命令。编号 148 将 Control–Command–上箭头交给 cmdOpenParentAltBrowse:。原始菜单记录位于 artifacts/finder-motion/macos-static-26B131/Finder-archived-menu-map.json。

Windows Finder 浏览窗口按当前修饰键映射注册这七个位置，使用 Ctrl+上箭头和 Alt+上箭头前往上一级。原版 Option–Command–上箭头映射到 Windows 后会占用调度中心默认的 Ctrl+Alt+上箭头，因此保留项目已有的 Alt+上箭头作为备用键。标准目的地从初始化时发现的 Windows 位置解析，边栏收藏可单独编辑。菜单和键盘共用导航命令，上层文件夹的新窗口命令继续使用项目的独立窗口。共享使用 Windows PUBLIC 文件夹，最近使用沿用项目的 Windows 目录模型。资料库、隔空投送、网络、iCloud、应用程序和实用工具等归档位置，以及辅助窗口中的菜单可用条件，仍待逐项对照。

### Finder「前往文件夹」

26B131 的 Finder 在 `0x10044A964` 创建以父窗口和起始节点为上下文的前往面板，`0x1004508C0` 和 `0x100450B18` 分别是延后和立即补全入口，`0x10044E834` 处理 Tab。Finder 的补全代理在 `0x1002DE910` 查询相对于当前项目的目录内容，`0x1002DEC90` 提供近期项目。符号及对应地址见 `executables/Finder.txt`。

`autoCompleteSoon` 在 `0x100450974` 从 `0x1008A5050` 读取 0.1 秒，在 `0x100450A60` 设置另一路的 1 秒。两个任务均经 `postFunctor:delayInSec:onMainThread:` 调度。回调分别在 `0x100458484` 调用 `autoCompleteNow` 和在 `0x100458550` 调用 `setIsLoading:YES`。Tab 处理在 `0x10044E884` 核对输入与当前处理的路径，`0x10044E9DC` 在不同步时记录待处理动作。反汇编片段和跳板绑定见 `executables/Finder-go-to-folder.txt`。

Windows 的 Finder 从「前往」菜单或 Ctrl+Shift+G 打开窗口模态面板。空输入显示近期文件夹，输入变化 100 ms 后启动后台补全，未完成满 1 秒才显示加载指示。支持相对当前标签的路径、用户主目录、文件 URL 和 UNC 路径。可用方向键选取建议，用 Tab 补全，用 Enter 或双击打开，用 Esc 关闭。查询中的 Tab 或 Enter 会等待对应输入的结果，后续编辑和关闭面板均作废待处理动作。当前查询最多返回 12 条建议。

初始化在 `0x10044AD94` 加载 `GotoWindow`。已补采 `Base.lproj/GotoWindow.nib` 和 `zh_CN.lproj/GotoWindow.strings`，归档为 `finder-go-to-folder-resources.tar.gz`，SHA-256 为 `1338ec188fc62222336325886cc7501ea2f3e810ff30a999b16ac3e64bba0799`。静态解码见 `executables/Finder-GotoWindow-nib.json`。归档中窗口为 460 × 50 点，输入区限高 36 点、左边距 14 点、输入字号 15 点，简中输入文本为「输入路径」。`TGoToWindow` 在 `0x1006EB998` 和 `0x1006EB9A4` 设置透明标题栏及隐藏标题，在 `0x1006EBA9C` 至 `0x1006EBAAC` 将工作表上缘放在父框顶部下方 50 点。`0x100450554` 根据输入是否为空分派右侧按钮，非空清除，空输入关闭。

`0x100697B0C` 根据注册项 `0x4C` 选择 22 点或 40 点行高。40 点分支在 `0x1006974F0` 将动画组时长设为 0.1 秒，在 `0x100697564` 至 `0x100697574` 按至多 5.3 行加内容边距计算结果区高度。40 点分支的现有项目主题仍使用至多 5.3 行，窗口在查询期间保留旧结果的布局并暂停对旧建议的操作。窗口使用已解析的宽度、折叠高度、输入区参数、工作表锚点及清除按钮语义。动画分支经 `0x100697558` 调用 `functionWithName:`，指针 `0x100B8B880` 绑定 QuartzCore 导入项 `0x0C30`（`kCAMediaTimingFunctionEaseOut`），`0x1004D3088` 将其设为当前动画上下文的曲线。项目的 40 点分支沿用该缓出曲线。补充切片见 `executables/Finder-go-to-folder-timing.txt`。

Finder 的注册表初始化在 `0x10000763C` 为编号 `0x4C` 保存默认对象，该对象经 `0x1000066C0` 从导入项 `0x0BE2`（`kCFBooleanTrue`）获得。默认启用 22 点分支。该分支在 `0x100696E44` 设置 8 点行内容边距，在 `0x100696E50` 和 `0x100696E5C` 设置上下各 6 点留白，再将结果区最小和最大约束设为 144 点及 300 点。结果行的 `GoToResultTableCellView.nib` 已补采至 `finder-go-to-folder-result-resources.tar.gz`，SHA-256 为 `77b27bc7fb7889f624b86160b5dc77f2fb5345032f503799d1f71710b0d5b6e1`，其中 `_pathControl` 的字号为 13 点。Windows 默认使用 22 点行高、单行路径、相同的上下留白和高度边界，并保留项目的 40 点主题分支。Windows 在结果为空时收起列表，使用项目文件夹图标和路径分隔符。原版路径组件交互、全局建议、候选排序、圆角、材质及原生工作表动画仍待对齐。

Finder 的 `updateSuggestedItems:` 在 `0x100451588` 至 `0x100451594` 更新建议的选中行后，调用 `updatePlaceholderWithSelectedItem`。`GotoWindow.nib` 的 `_pathTextField` 和 `_pathCompletionTextField` 分开连接，后者使用系统的 `tertiaryLabelColor`。空输入选中建议时，`0x100451A48` 至 `0x100451A68` 将建议路径写入占位字段。非空输入由 `0x100451814` 拆分路径，并在 `0x100451B38` 至 `0x100451B70` 生成补全文本后写入同一字段。前一项命令在 `0x1006968E0` 检查当前选中行，从未选择的状态向上不会跳到末项。补充反汇编见 `executables/Finder-go-to-folder-placeholder.txt`。

Windows 对有输入的结果默认选中列表首项。已输入完整路径时，Enter 优先打开该路径，方向键或鼠标明确选择建议后则打开所选目录。路径为空时，选择最近使用的目录会在输入框预览完整路径。已输入路径前缀时，光标末尾单独显示相配的补全后缀，候选更新、移动光标、选择文本或输入法合成会隐藏旧提示。Windows 为文件 URL 编码补全后缀。原版双向文字、国际化路径显示及非前缀候选的占位规则仍待核对。

### Finder 最近使用的文件夹

26B131 的 Finder 菜单归档中，Recent Folders 子菜单包含 Clear Menu 项，命令为 cmdClearRecentFolders:，命令标识为 171。Windows 将近期文件夹与各标签页的后退和前进堆栈独立保存，跨窗口共享，清除后不影响当前目录或导航堆栈。原版上限读取函数 0x100439708 经 0x100B8A448 使用导入项 0x09BA（kLSSharedFileListRecentItemsMaxAmount）。取不到值时用 -1 表示缺省，并在 0x100439770 回退为 10，再移除超额条目。Windows 使用 finder/recentFoldersLimit 配置上限，同样默认 10，允许设为 0。列表排除虚拟位置。清除命令 0x10040DD64 经 0x100439D84 进入 0x100117BA4，后者循环移除列表项。原版在 0x10040D398 为历史列表打包解析任务，经 0x10040D4B8 调度。选中条目时，0x1000A16DC 从菜单项取出引用，0x1000A1768 在历史中查找条目，0x100439240 解析目标后才走打开路径。Windows 在选中时于后台解析路径，成功后将已解析的路径交给原导航堆栈。切换标签页或路径会取消接收旧结果，连续选择只接收最新结果。无法打开则提示并保留记录，便于恢复共享或重新挂载。Windows 构建子菜单时先从保存的 URL 生成标题，再在后台解析目录。每次解析完成都会更新对应的菜单项，显示已解析的目标名称或暂不可访问提示。关闭父菜单或销毁子菜单时取消后续探测，已进入系统文件查询的调用仍需等系统返回。离线目录仍可点击重试。原版的目录身份跟踪、移除失效项及过期规则仍待确认。

### Finder 清倒废纸篓

26B131 的菜单资源记录了普通和静默两个入口。普通入口使用 Shift+Command+Delete。菜单归档记录两者都使用 Backspace 键等效值，修饰掩码分别为 0x120000 和 0x1A0000，因此静默入口多一个 Option。静默命令在菜单归档中标记为隐藏于菜单表示。默认和静默入口分别在 0x1000EA08C 和 0x10040D660 将参数 0 和 1 传入同一个处理函数。0x1000A705C 的静默入口验证复用普通入口的验证。原版中文字符串表 A15、AL10 和 ET2 分别对应确认标题、操作按钮和进行中标题。反汇编见 artifacts/finder-motion/macos-static-26B131/Finder-empty-trash-arm64e.txt。

Windows 的 Finder 菜单、Ctrl+Shift+Backspace 和 Dock 普通入口共用确认流程。菜单检查回收站项目数，确认后在后台清理。长操作显示本项目的进度窗口，清理失败显示本项目的提示。Windows Shell 的批量接口只提供最终结果，因此进度窗口使用不定进度，关闭窗口仅收起显示。Finder 窗口内的 Ctrl+Alt+Shift+Backspace 对应静默入口，直接启动同一后台清理。文本编辑时禁用该快捷键，长按也不会重复触发。逐项进度、停止以及原版的锁定项目分支仍待实现。

## Finder 与菜单栏补采（2026-11-29）

通过 lanuse 读取 arm64 实体机的系统包和 dyld 共享缓存，构建号仍为 26B131。补采归档为 `artifacts/macos-static/26B131/finder-shell-dependencies.tar.gz`，共 28,088,813 字节，采集清单列出 34 个系统路径，其中 33 个可读取。归档包含 29 个 Mach-O 映像及 162 个缓存段。Windows 收到的整包 SHA-256 为 `a537fad15cab42010901e145f210492255cb8d66da1b06ca68d1aed4a28900a5`，与真机一致。每段均与归档内清单哈希一致。报告目录为 `dyld/finder-shell-dependencies/`，其中同名的 macOS 和 iOSSupport 映像以安装路径区别。原始归档保留共享缓存中的实际文件字节。电池助手的 LaunchAgent 指向的 `Battery.menu` 在该机的系统路径不存在，缺项记录在清单中。

| 组件 | 静态证据 | Windows 源码 |
| --- | --- | --- |
| Finder、快速查看 | `Finder.txt` 中 `TSearchScopeSlice` 在 `0x1000537D8` 选择范围按钮，`TMDUserSearch` 在 `0x1004AC978` 写入搜索范围。Finder 资源包含 `SearchScopeSlice.nib`，Finder 还导入 `CSSearchQuery`。 | Finder 增加当前文件夹与本机搜索范围。切换范围可取消当前后台查询，标签转移和智能文件夹保存范围，本机范围扫描 Windows 固定磁盘。 |
| 菜单栏、应用菜单、托盘 | AppKit 暴露独立的 `SetMainMenuAction`。`MenuBarAgent.txt` 在 `0x10004890C` 按项 ID 更新高亮，并导入 `NSStatusItemHost.routeEvent(_:relativeTo:)` 和 `updateVariant`。 | 应用菜单随活动窗口切换失效。MenuBarAgent 在 0x100049724 和 0x100049C74 暴露按菜单项启动和按会话结束的跟踪入口。AppKit 分别维护菜单栏本地会话（0x18AA6BA50）、移动和拖动分派（0x18A9B0634）及键盘跟踪（0x18A9AC64C），切片见 `executables/AppKit-menu-tracking-dispatch.txt`。Windows 在指针更新、按键、按压、菜单切换或关闭时作废旧的悬停请求。延迟切换前重新校验当前标题矩形，可防止菜单栏重新布局后切换到已移走的标题。子菜单掌管键盘时保留其方向键导航。根菜单展开期间菜单栏只高亮正在跟踪的标题，关闭后以当前指针位置重新计算悬停。Windows 仍以 Qt 弹出菜单会话实现，原版跟踪手势的切换延迟和跨屏分派仍待定位。MenuBarAgent 的 StatusItemCompatibilityGestureRecognizer 分别在 0x1001293E0 和 0x100129FA8 接收按下和释放。Windows 托盘跟踪按压图标 ID 和按钮，仅在同一按钮于同一图标上释放时触发相应回调。图标移出可见布局、菜单栏隐藏或失去鼠标捕获时取消高亮。按压跟踪期间仅在指针位于原图标时显示高亮，拖出再返回会恢复高亮。第三方托盘事件仍由 Windows 通知区协议处理。MenuBarAgent 导入 `NSStatusItemHost.Variant.useDarkAppearance`，AppKit 的字符串区包含 `isTemplate`（0x18B7F60EC）。Windows 通知区提供 HICON，项目按像素保留彩色及多色阶图标，仅将近似单色模板的图标按当前菜单栏前景色着色。像素判断阈值和按压高亮的实现为项目取值，AppKit 的实际模板和跟踪分支仍待定位。 |
| 控制中心、电量 | `ControlCenter.txt` 从 MenuBarClient 导入电池项 ID，从 ControlCenter.framework 导入百分比偏好。BatteryUIKit 的 `BUIPowerSource` 分别记录百分比及其是否可用，导入 IOKit 供电状态查询。SystemBannerUI 提供低电量、充电及低电量模式状态入口。 | 菜单栏与控制中心用同一快照区分有效百分比、未知和无电池。菜单栏高亮随打开控制中心的入口切换。 |
| 通知中心 | `NotificationCenter.txt` 在 `0x100004454` 提供按显示器切换通知中心的入口。通知组展开与收起的弹簧见上文。 | 从时钟打开通知中心时，时钟点击由同一切换命令处理。 |
| 聚焦搜索 | SpotlightUIInternal 导出 `SpotlightWindowAnimation.begin`、`update`、`finish` 及独立的 `WindowSizing` 协议，说明窗口过渡和尺寸由独立的组件驱动。按 `__TEXT` 的相对偏移，`0x133FBC` 的关闭时长入口经 `0x49928` 读取结构，`0x586C8` 构造 `transform.scale.x`、`transform.scale.y` 和 `transform.translation.y` 的动画。共享缓存跳板将 0.45 和 0.05 分别绑定到 QuartzCore 弹簧初始化器的感知时长和弹跳参数。缩放与位移的端点已定位，见下文。 | 搜索图标可关闭已打开的面板。异步刷新按结果 ID 保留选择，鼠标按压和拖放绑定按下时的结果。 |

本轮真机只进行组件提取。Finder 的系统索引与内容搜索、第三方应用菜单、各表面完整动画轨迹及材质参数仍有差异或待解析。本机范围沿用现有文件扫描的时间和数量限制，达到限制时会提示结果不完整。


### 电池菜单的状态与供电来源

ControlCenter.app 的 `Battery.loctable` 在 `zh_CN` 中区分“已充满电”“电池没有在充电”“电源：电源适配器”“电源：电池”和“无电池”。Windows 电池面板改用这些文案，供电来源未知时省略来源。Windows 依据系统报告的充电标志、电量百分比与供电来源推断充电状态。估计剩余时间是 Windows 提供的数值，仅在明确由电池供电时显示。“能耗设置…”和“电池设置…”分别请求 Windows 的电源和电池设置页。菜单栏电池提示也使用同一资源的“%@，正在充电”和“%@，已连接电源”格式，以系统电量替换占位符。供电变化时，停在电池项上的指针提示会更新。macOS 的充电暂停、充电上限和按应用划分的能耗信息仍有差异。控制中心的 `EnergyMode.loctable` 提供「低电量模式」和「打开」，可执行文件导入 `BatteryPreferences.ShowEnergyModeOption.whenActive` 和 `always`，并含 `EnergyModeModule`。Windows 从 `SYSTEM_POWER_STATUS.SystemStatusFlag` 读取实际节能状态，开启时在电池详情显示该状态，并随系统快照调整详情高度。Windows 也在「编辑控制」中提供独立的「能耗模式」模块，默认隐藏并沿用现有模块的排序和面板过渡。模块可区分系统节能开启、关闭和状态不可用，详情中的设置入口打开 Windows 电源设置。默认隐藏、叶形图标和模块尺寸是项目取值。ControlCenter.framework 枚举字段 `0x20A5A4C50` 与导出值确认 `whenActive = 0`、`always = 1`，应用的调用点和访问器切片见 `executables/ControlCenter-battery-energy-mode-preference.txt`。Windows 的「菜单栏 → 电池」提供这两个显示选项，并用于从菜单栏电池项打开的详情。默认启用时显示以保留现有行为。「始终显示」也可呈现关闭或状态不可用。原版初始设置、状态行的精确位置、按电源配置的模式及面板内即时切换仍待对齐。

### 聚焦搜索收起的图层动效

- 实体机补采的 64 个缓存切片保存在 `executables/SpotlightUIInternal-dismissal-cache-slices.json`。该文件记录缓存文件及偏移、原始字节和每段的 SHA-256，已核对主映像头与常量和前次提取一致。
- `0x586C8` 从 QuartzCore 的 `CASpringAnimation` 构造三个动画。共享缓存跳板 `0x2B005EC50` 解析为 `initWithPerceptualDuration:bounce:`，参数依次为 0.45 秒、0.05。另三处跳板解析为 `setKeyPath:`、`setFromValue:` 和 `setToValue:`。
- `dismissNominalDuration` 读取 `__TEXT + 0x1AA770`，把 1.12、0.95 和 0 传入构造函数，并将布尔入参置为假。横向从 1 到 1.12，纵向在布尔入参为真或纵向位移大于 0 时取 0.95，其余取 1.12，纵向位移从 0 到传入的值。运行时的另一条调用在 `0x51734` 使用相同缩放参数及零位移，将动画以 `dismissal` 为键加入图层。
- QuartzCore 的初始化器在 `0x18E03C980` 写入刚度 `(2π / 0.45)²` 和阻尼 `4π × (1 − 0.05) / 0.45`，并将 `settlingDuration` 写入 `duration`。稳定时长使用 0.001 的误差阈值。在质量 1、初始速度 0、播放速度 1 的条件下，按反汇编中的衰减包络公式计算得到约 0.626 秒。动画组采用三个子动画时长的最大值。取证见 `executables/SpotlightUIInternal-dismissal-spring.txt`。`SpotlightWindowAnimation.run` 的收起分支经 `WindowAnimationCoordinator` 的 vtable 槽 `0x5B0` 进入这条路径。运行时槽 `0x460` 对应读取 `isVerticallyCollapsed` 的访问器，折叠时纵向终点取 0.95。
- 普通收起路径另调用相对偏移 `0x53F14`。该函数分别为 `alphaValue` 和 `contentBlurRadius` 构造感知时长为 0.28 秒和 0.51 秒的弹簧，弹跳参数分别为 0.41 和 0.05。Alpha 从 1 到 0，内容模糊从 0 到 25 点。动画与属性写入证据见 `executables/SpotlightUIInternal-dismissal-runtime.txt`。
- Windows 聚焦搜索接入三个独立弹簧，使用紧凑布局对应折叠状态。关闭时保留现有窗口的应用内渲染帧，以中心为支点应用缩放并用 Qt 内容模糊完成过渡。菜单栏再次点击、Esc、失焦、切换面板和激活结果均进入关闭路径。原版持续合成的玻璃背景和内容模糊采样仍与 Windows 实现有差异。交互式过渡尚未接入。


### 聚焦搜索打开的图层动效

- 普通打开在 `SpotlightWindowAnimation.run` 中走 `WindowAnimationCoordinator` 的 vtable 槽 `0x4F8`，清除已有的 `dismissal` 动画并添加 `invocation`。`__TEXT + 0x57FF0` 构造横纵缩放及纵向位移动画，三个弹簧都使用 0.28 秒感知时长。横向从 1.12 到 1，折叠时弹跳为 0.41，展开时为 0.32。纵向从折叠的 0.95 或展开的 1.12 到 1，弹跳为 0.32。普通打开传入的纵向位移为零。
- 调用 `0x53F14` 时参数置 1，窗口透明度从 0 到 1，弹簧感知时长为 0.28 秒，弹跳为 0.41。内容模糊保持零。反汇编和浮点常量见 `executables/SpotlightUIInternal-invocation-runtime.txt`。
- Windows 复用聚焦搜索的过渡绘制，分别应用横纵缩放和透明度弹簧。同一窗口位置和尺寸下，打开与收起互相打断时，下一段弹簧从上一次计算的横纵缩放、透明度和模糊值开始。过渡期间按 Esc 直接进入收起流程。其他输入按现有规则结束打开过渡并交还给输入控件。反向起点取自 Windows 动画层，静态证据确认原版移除相反方向的动画键，原版对中断瞬间的采样规则仍待定位。过渡期间使用应用内渲染帧，实时玻璃在交还给窗口后恢复。
- `SpotlightUIInternal-dismissal-runtime.txt` 中 `0x2ADE9C228` 至 `0x2ADE9C26C` 给出了交互分支的窗口属性更新。收起分支把当前透明度向 0、当前模糊向 25 点插值，另一分支把透明度向 1 插值并直接把模糊设为 0。两支按同一进度值线性计算。手势输入入口、位移映射及手势结束时的决策仍待定位。

### 聚焦搜索结果面板的尺寸过渡

- `SpotlightUIInternal` 的 `WindowAnimationCoordinator` 保存宽高和各轴动画，`WindowSizingSession.settle` 在 `0x2ADEADC30` 把横向和纵向的 SwiftUI 动画分别传给协调器。
- `SpotlightUIShared` 的 `WindowSizingAnimation.default` 将同一份默认动画赋给两个轴。默认轴动画的初始化函数在 `0x22F0FF574` 和 `0x22F0FF5AC` 分别为展开和收起构造弹簧，两次均传入 0.30 秒感知时长和 0.20 弹跳系数，混合时长为零。跳板最终指向 SwiftUICore 的 `Spring.init(duration:bounce:)` 和 `Animation.spring(_:blendDuration:)`。原始切片和反汇编分别见 `executables/SpotlightUIShared-sizing-cache-slices.json` 与 `executables/SpotlightUIShared-sizing-motion.txt`。
- Windows 在目标窗口矩形变化时，从上一段弹簧的连续位置与解析速度重新求解，直到落到新矩形。窗口每帧输出按逻辑像素取整，中途重新定向保留取整前的状态。0.30 秒与 0.20 来自原版静态证据，速度衔接是 Windows 实现选择，SwiftUI 原版合并动画时的速度规则仍待追踪。
- 从本地 `cache-search.tar.gz` 的 SpotlightUIShared `__TEXT` 段核对 `ResultPlatterBehavior` 的尺寸访问器。`defaultHeight`（`+0x5F4F0`）与 `minimumWindowWidth`（`+0x5F568`）都通过 `MOVZ`、`MOVK` 和 `FMOV` 返回双精度位模式 `0x4079A00000000000`，即 410 点。`standardWindowWidth`（`+0x5DCF4`）跳到 `+0x5E72C`，根据 `+0x5E768` 的条件选择返回 640 或 520 点，随后用正值宽度覆盖替换该值。`collapsed`（`+0x5E9C8`）和 `standard`（`+0x5EA58`）使用同一选择逻辑。`standard` 在 `+0x5EBE4` 把 410 点写入结果区的 `preferredHeight` 字段，字段偏移为 `0x18`，与 `preferredHeight` 访问器（`+0x5DFB8`）一致。证据均来自 26B131 的 SpotlightUIShared `__TEXT` 段，SHA-256 为 `211a782f7dc65fbc9407648f2cea3de1f67a2f885d132619811956042121f07b`。
- `0x2300E2050` 的 Objective-C 跳板加载 `isCampoEnabled`。开启时选择 520 点，关闭时选择 640 点。宽度覆盖跳板 `0x23014B640` 指向 SpotlightUIServices 的 `DefaultsManager.spotlightWidth()`（`0x213244934`）。该函数读取偏好键 `spotlightWidth`。原版初始化入口 `0x2132447D0` 选择 `com.apple.Spotlight` 或 `com.apple.spotlight` 偏好域。跳板、指针和选择器原始字节见 `executables/SpotlightUIShared-width-bindings-cache-slices.json`。
- `SpotlightUIInternal` 的 `SearchConstants.collapsedWindowWidth(for:buttonWidth:)`（`+0xCF0B4`）从总宽度减去 `(按钮宽度 + 10) × 按钮数`。快捷按钮尺寸入口（`+0xCEFBC`）的普通分支在折叠高度达到 56 点时使用高度减 2，否则取 54 点。两个函数在 `+0x71300` 至 `+0x71340` 的同一布局路径中调用。
- `SearchConstants.heightCollapsed`（`+0xCE910`）经 `0x2B005EE70` 查询 `isCampoEnabled`，普通分支返回 56 点（`0x404C000000000000`），Campo 分支返回 86 点（`0x4055800000000000`）。选择器跳板的原始字节见 `executables/SpotlightUIInternal-height-bindings-cache-slices.json`。Windows 折叠高度默认采用 56 点，因此正常屏幕上的普通快捷按钮边长为 54 点。输入框、搜索图标和圆角随当前展开高度过渡，快捷按钮在收起期间保持在折叠行内。字段字号和窗口定位仍使用项目自身参数。
- Windows 的折叠态和标准结果态共享 `spotlight.windowWidth`，默认 640 点，可通过现有主题文件覆盖。折叠态按已解析的尺寸与间距分配搜索框和快捷按钮，屏幕过窄时缩小按钮以保留输入空间。展开仍使用 410 点结果区与现有搜索栏及筛选区。Campo 模式、原版偏好域和其他结果状态的尺寸尚未接入。
- Windows 结果面板采用默认尺寸弹簧，目标发生变化时从当前几何开始。结果绘制、键盘定位和滚轮使用同一视口，面板缩放或结果刷新后重新计算滚动范围。当前停止判定使用 0.001 衰减包络，结果淡入沿用项目主题时长。搜索结果各状态是否覆盖默认曲线、原版弹簧的中断速度和停止判定仍待解析。
- SpotlightUIInternal 的目录入口标识在 `__TEXT + 0x1B8A80` 至 `+0x1B8AE0` 保存 `SHORTCUT_LABEL_CLIPBOARD`、`SHORTCUT_LABEL_ACTIONS`、`SHORTCUT_LABEL_FILES` 和 `SHORTCUT_LABEL_APPS`。Windows 的第三个快捷按钮进入 Spotlight 内的「操作」分类，重置滚动和选中项，并允许继续输入筛选。现有操作列表是项目和 Windows 的命令集合。第四个按钮进入窗口内的剪贴板历史分类，使用 Windows SDK 的 `Clipboard.GetHistoryItemsAsync` 在后台按需读取历史，支持文本、HTML 或 RTF 富文本及位图记录。输入词按系统提供的完整纯文本和格式名称筛选。激活项目时通过 `Clipboard.SetHistoryItemAsContent` 恢复系统历史项，由系统保留原格式。删除或访问拒绝时在面板保留提示和打开 Windows 原生历史的入口。关闭面板后清除当前历史引用、查询和结果，并忽略尚未返回的旧读取。Windows 在后台为可解码位图生成最长边 128 像素的缩略图，列表按原宽高比显示。超过 8 MiB 或 20 Mi 像素的图像，以及无法解码的格式，继续使用格式名称并支持系统还原。无纯文本的富文本按格式名称显示。SpotlightUIInternal 的 Swift 字段描述符 `0x2AE01C41C` 将 first-time experience 视图关联到 `pasteboardFTEDisclosure`、`spotlightSettingsLink` 和 `delegate`，本地 `search.tar.gz` 中 SpotlightUIInternal 的 `Localizable.loctable` 提供剪贴板搜索说明、设置链接及「允许剪贴板的搜索结果」文案。Windows 首次进入分类时显示说明和设置入口，默认关闭读取。允许后才请求 Windows 历史。在「窗口 → 聚焦搜索」撤销时立即清理当前结果和正在读取的请求。项目偏好和 Windows 自身的剪贴板历史权限分别生效。Spotlight.app 的 `Localizable.loctable` 提供「清除剪贴板历史」及确认说明，明确范围为此设备上的聚焦搜索结果。Windows 在剪贴板分类加入清除命令，确认后仅保存当前快照的系统记录标识用于过滤，保留 Windows 原生剪贴板历史和当前系统剪贴板内容。之后新出现的记录仍可搜索。退出剪贴板分类会释放当前会话的记录和查询。清除命令的位置和按记录标识过滤为项目实现。原版首次引导的几何和切换动画、图像尺寸、粘贴及预览规则仍待定位。Windows 的布局、缩略图尺寸、解码上限及清除策略为项目取值。


## 系统设置扩展补采（2026-11-30）

实体机通过 LANUse 的普通命令接口生成 `system-bundle-inventory-2026-11-30.json`。四个系统根目录按 Shell、窗口、搜索、通知、显示与输入等关键词初筛，共得到 243 项候选，其中 54 项位于 ExtensionKit。候选条目表示路径命中，依赖关系以实际加载命令和调用证据为准。

通过有界分块读取补采控制中心、通知、聚焦设置及其 Intents 共六个完整的 Mach-O 文件。文件落在 `artifacts/macos-static/26B131/settings-extensions/`。同目录 `manifest.json` 记录每个可执行文件的系统路径、包版本、字节数、真机 SHA-256、dyld 架构及加载依赖。六个文件的本地长度与散列均与真机返回值一致。已有 Dock 专项归档中的 DesktopSettings 和 DesktopSettingsIntents 继续复用。

| 组件 | 已找到的静态证据 | 功能对应与下一步 |
| --- | --- | --- |
| ControlCenterSettings 与 Intents | 控制面板链接 ControlCenter、Settings、SwiftUI。ARM64e 的 Swift 字段描述符 `0x100040210` 含 `always`、`desktopOnly`、`fullscreenOnly`、`never`。键枚举描述符 `0x1000401E8` 含 `autoHideMenuBarOption`。同切片含 `In Full Screen Only` 及菜单栏背景读写符号。 | 项目已有始终、仅在全屏时、永不三种菜单栏自动隐藏模式。增加第四种仅在桌面上，延续现有 Windows 每屏全屏判定和显隐动画。原版偏好写入、Spaces 决策与动画调用链仍待定位。 |
| NotificationsSettings 与 Intents | 可执行文件包含 `NotificationGrouping`、`groupingSetting`、自动/按应用/关闭三个分组选项，以及锁屏、预览和摘要相关字段。 | 当前应用通知按应用分组。后续应从通知设置读写链区分全局与逐应用选项，再确定项目通知策略和 Windows 系统通知设置的交接。 |
| SpotlightPreferenceExtension 与 Intents | 设置扩展链接 SpotlightUIServices 和 Spotlight。字符串和类型线索包含 `PasteboardHistorySection`、`_isPasteboardHistoryEnabled`、有效期选择器、清除确认、`SSActionKeyboardAliasStoreKey` 和索引排除路径。 | 当前已有访问确认、聚焦内隐藏记录与 Windows 历史入口。仍需定位原版超时枚举、默认值、清除对象范围和快捷操作存储链。 |



### 菜单栏显隐与偏好链

- `ControlCenterSettings-arm64e-preference-references.txt` 记录桌面菜单栏键 `autohide-menubar` 的引用 `0x100008D1C`。全屏偏好 `AppleMenuBarVisibleInFullscreen` 在 `0x10001B8D8` 和 `0x10001B9A4` 被引用，读取返回值在 `0x10001B920` 取反，写入的布尔值在 `0x10001B9D4` 取反。扩展还注册桌面和全屏两种偏好变更通知，并导入 CoreGraphics 的 `CGSSetMenuBarAutohideEnabled`。接口和分支证据见 `arm64e-settings-imports.json`。
- SkyLight 导出 `MenuBarMetrics.MenuBar.fullScreenSpace`、各 Space 的 reveal 相关接口和 `MenuBars.MenuBar.revealDuration`。MenuBarAgent 的客户端协议接收 Space ID、菜单栏与工具栏的 reveal 目标和 duration。Windows 实现依据活动窗口矩形是否覆盖菜单栏所在显示器判断全屏，沿用项目的 `motion.barRevealMs`（默认 180 ms）。复用 SkyLight 代码段验证，时长的 getter 与 setter 分别在 0x182B651F8 和 0x182B65200 读取和写入记录偏移 0x40。当前段中的直接分支未定位到时长生产者。反汇编见 settings-extensions/SkyLight-menubar-reveal-arm64e.txt，原版排程、曲线和持续时间来源仍待定位。

### 聚焦剪贴板保留时长

- SpotlightPreferenceExtension 从 SpotlightUIServices 导入 `SPUISPasteboardHistoryOption.allCases`、标题和 `historyTimeout` 偏好，以及管理策略与删除请求通知。复用本地 `cache-search.tar.gz` 中 SpotlightUIServices 的代码段，`0x21324D854` 返回默认值 `0x7080`，`0x21324D914` 接受 `0x708`、`0x7080`、`0x93A80`。同一代码段有 30 分钟、8 小时、7 天的选项说明，分别对应这三个值按秒换算的时长，默认 8 小时。可复核反汇编见 `settings-extensions/SpotlightUIServices-history-timeout-arm64e.txt`。执行筛选的组件与 Windows 适配见「聚焦剪贴板过期路径」。


### 菜单栏显隐计时状态（2026-11-30）

复用 `dock-menus.tar.gz` 的 MenuBarAgent ARM64e 切片及 `cache-material.tar.gz` 的 SkyLight。新证据归档在 `artifacts/macos-static/26B131/settings-extensions/`。

| 原版静态证据 | Windows 当前实现与差异 |
| --- | --- |
| MenuBarAgent 字段描述符 `0x100466D40` 将触发来源分为未定义、鼠标边缘、点按显隐区域、客户端请求和菜单跟踪。组件的诊断枚举 `0x10047316C` 单列光标移动要求、缺少位置、非自动隐藏、锁定、菜单跟踪、概览和缺失区域等阻断原因。 | `MenuBarWindow::checkHidden` 轮询光标；依据模式、屏幕、窗口矩形和已打开的菜单或控制面板决定显隐。还没有与原版逐项对应的触发或阻断状态。 |
| `0x100472F6C` 分开存储目标显隐状态、待处理触发、菜单栏显示定时器、工具栏显隐定时器、热区与光标移动要求。`0x1004731D0` 输出菜单栏和工具栏的显示状态、时长、定时器集合及鼠标跟踪范围。 | Windows 使用可配置的 `bar.edgePollMs` 触发检查，以单个 `QVariantAnimation` 移动菜单栏。轮询周期、停留时间与实际过渡时长是三个不同参数。 |
| 日志字符串交叉引用定位到 `0x1002624B0`（阻断诊断）、`0x100262B3C`（停留计时诊断）和 `0x1002634C4`（已显示诊断）。停留诊断分支在 `0x100262AE0` 至 `0x100262B0C` 选择 “started” 或 “ended”。 | 已定位停留计时路径，常数的赋值点及显示/隐藏分支与时长输入仍待追踪。 |
| SkyLight 的 `SLSMenuBarHideShowRecordGetSpaceID`、`GetAnimationStartTime`、`GetAnimationDuration` 分别从记录偏移 0、8、16 读取 Space ID、起始时刻和时长。空记录时，两个双精度计时字段读出零。 | 原版将动画起始时刻与时长写入按 Space 区分的记录。Windows 的状态属于菜单栏窗口，过渡从当前进度重新启动。原版记录写入者及反转时如何复用时间仍待定位。 |

可复核文件为 `MenuBarAgent-reveal-fields-arm64e.txt`、`MenuBarAgent-reveal-references-arm64e.txt`、`MenuBarAgent-reveal-logic-arm64e.txt` 和 `SkyLight-menubar-hide-show-record-arm64e.txt`。这批证据定位了状态、计时字段与入口，仍不足以给 Windows 动画指定原版时长或曲线。


### 菜单栏鼠标边缘停留

- `0x10025D874` 至 `0x10025D888` 写入鼠标边缘触发枚举值 1，并以参数 0 调用 `0x100264A50`。该参数在 `0x100264BB4` 进入定时分支。指令 `0x100264DF0` 至 `0x100264E1C` 从 HID 时刻读取纳秒，乘以 1e−9 加 0.05 秒，再乘以 1e9 构造新的 HID 时刻。常数地址分别为 `0x1003F0C18`、`0x100407660` 和 `0x1003FA790`。两个时间符号由 Mach-O 链式绑定解析确认。另一路调用 `0x100263E54` 传参数 1，走不同的计时分支。
- 项目在鼠标触及隐藏菜单栏的显隐区域后等待 50 ms，并在计时结束时复查光标与当前隐藏策略。检测到离开、停用自动隐藏或控制面板介入会撤销或绕过该次等待。主题字段为 `bar.revealDwellMs`。Windows 仍使用既有轮询发现边缘，屏幕坐标、轮询初始延迟及轮询之间的快速离开再进入会造成差异。原版菜单栏位移动画的基础时长和曲线仍待查证。
- 另一路指针偏离分支在已设显示目标时进入 `0x100265410`，用根据输入矩形计算的垂直间距 `d` 生成隐藏前的延迟。区间 `0 ≤ d ≤ 100` 的时间为 `0.05 + 0.25 × (1 − d / 100)^4` 秒，超出 100 时为零。该值传入 `0x1002650B8` 并加到 HID 时刻。几何的坐标基准和工具栏路径仍待核对。Windows 已接入该公式，几何与平台差异见下节。

证据文件为 `MenuBarAgent-reveal-timer-callers-arm64e.txt` 和 `MenuBarAgent-reveal-dwell-constants-arm64e.txt`。


### 菜单栏光标移出后的计时

- `0x10026711C` 读取 `MenuBarCore.Space.menuBarSettings` 和 `MenuBarRevealComponent.Input.displayFrame`。菜单栏设置中的可选高度在有值时使用，否则回退到常规高度。距离计算使用显示器矩形的纵向原点，以及所选菜单栏高度加 10 点再加 4 点。类型描述符地址分别为 `0x10044E5AC` 和 `0x10044CA54`。
- `0x100265308` 将已排期的 HID 截止时刻与新算出的截止时刻比较。较早的截止时刻保留。指针重返可见区域会撤销此前按移出计算的隐藏路径。窗口在等待期间继续显示。Windows 现在使用已有的逻辑菜单栏矩形作为起点，加 14 个逻辑单位，按同一四次方函数计算 50–300 ms 隐藏前等待。超出范围立即启动隐藏动画。重复轮询可提前原截止时刻，并保留已经排定的较早截止时刻。
- Windows 到期时重新读取自动隐藏策略和指针位置。显示等待与隐藏等待的到期事件分开处理，以免已失效的等待触发相反方向。Windows 使用 Qt 毫秒舍入和轮询方式，原版用 HID 纳秒时刻，Spaces 的可选高度及独立工具栏几何暂未实现。
- MenuBarAgent 客户端通知的发送点已定位到 `0x1000466F0`。该处按序封装菜单栏目标、工具栏目标和调用者传入的时长，转发到 `revealValuesChangedForSpaceID:menuBarRevealTarget:toolbarRevealTarget:duration:`。这个调用点使用传入值，尚未定位决定实际位移动画时长和反转曲线的生产者。

证据见 `MenuBarAgent-hide-dwell-geometry-arm64e.txt` 与 `MenuBarAgent-reveal-duration-notification-arm64e.txt`。


MenuBarRevealComponent 的 Output 字段描述符 0x1004731D0 将前两个布尔字段定义为菜单栏和工具栏状态，第三字段为 revealDuration。函数 0x1002604A4 在 0x1002608C8 与 0x1002608D0 写入两个布尔值，在 0x1002608D4 至 0x1002608DC 将位模式 0x3FC3333333333333（0.15 秒）写入第三字段。0x10025BECC 调用此函数并在 0x10025BF00 将结果写入缓存。反汇编见 MenuBarAgent-reveal-output-duration-arm64e.txt。显示组件已定位基础时长，仍需核对其送入系统合成时如何处理时钟、减少动态效果及反转。

### 菜单栏 150 ms 显隐时长及 SkyLight 交接

- MenuBarAgent 在 `0x100241B6C` 读取显示组件输出的时长，在 `0x100241BEC` 写入单栏状态偏移 `0x28`。它还在 `0x1002497E8` 读取同一输出的时长，并在 `0x100249814` 至 `0x100249818` 将其与菜单栏、工具栏的显隐目标写入同一记录。
- SkyLight 交接路径在 `0x1003C3570` 从单栏状态偏移 `0x28` 读取时长，`0x1003C363C` 至 `0x1003C3640` 经绑定槽 `0x1004C2C68` 将其传给参数名为 `revealDuration` 的构造器。`0x1003C4268` 通过绑定槽 `0x1004C2C58` 进入 `SLSMenuBarAgentManager.setMenuBars(_:transaction:)`。SkyLight 在 `0x182B67C80` 从参数记录偏移 `0x40` 读取时长，`0x182B68018` 至 `0x182B68048` 将该值交给事务的编码辅助路径。
- Windows 将 `motion.barRevealMs` 默认值从 180 更新为 150 毫秒。反转仍沿用项目的当前位置与剩余位移比例计算时长。当前证据确认了原版基础时长及其事务交接。WindowServer 如何用该值做插值、处理反转和采样仍待定位。

反汇编见 `MenuBarAgent-SkyLight-duration-handoff-arm64e.txt` 和 `SkyLight-set-menu-bars-arm64e.txt`。Release x64 两项工程已构建，定向回归检查默认 150 ms、中途反转位置连续、反转结束与减少动态效果，记录于 `windows-menubar-duration-regression.log`。


### WindowServer 对 SetMenuBars 事务的解码

- 26B131 的 WindowServer 可执行文件位于 `SkyLight.framework/Versions/A/Resources/WindowServer`，已在 `material.tar.gz` 中归档。其 ARM64e 导入含 `_SLXServer`，该符号由 SkyLight 导出。服务端事务处理继续从同构建号的 SkyLight 缓存段追踪。
- `setMenuBars` 在 `0x182B686E4` 调用事务编码器 `0x182746BC0`，后者在 `0x182746C34` 写操作号 `0x62`。`kSLMenuBarRevealDurationKey` 的常量槽 `0x1E023F7D8` 指向 CFString 对象 `0x1E226D310`，编码器按该键读取值并存入偏移 `0x48`。150 ms 的非整数秒值在 `0x18274747C` 转为单精度，`0x1827474F8` 至 `0x182747500` 写数值标记 `0x48` 和浮点。
- `Packages_PKGTransactionDecode` 在 `0x182A57F3C` 至 `0x182A57FBC` 按每项 16 字节的表分发操作号。表项 `0x1E22476C8` 将 `0x62` 解析为 `SetMenuBars` 的处理器 `0x182A5FB5C`。`0x182A5FF58` 至 `0x182A5FFA8` 支持将单精度或整数数值读入同一个暂存区，`0x182A5FEA4` 至 `0x182A5FEAC` 将时长转回双精度，存到解码记录偏移 `0x48`。
- 在 `0x182A60CBC` 至 `0x182A60CD8`，处理器通常复制时长到目标记录；另一个分支将 reveal 值置 1、时长置零。该分支在 `0x182A60C98` 检查一项状态位，再判断 reveal 是否落在开区间 (0, 1)。状态位来源见下文的应用中断记录。普通反转和曲线走动画采样路径。

证据见 `SkyLight-menu-bars-duration-serialization-arm64e.txt` 和 `SkyLight-menu-bars-transaction-decoder-arm64e.txt`。本次没有修改 Windows 源码。


### WindowServer 菜单栏动画采样

- 普通动画路径在 `0x18293A9B8` 比较已有目标，目标变化时取消旧动画。它从 `0x18293AA88` 读取已应用的 reveal。`0x18293AB08` 至 `0x18293AB24` 计算剩余距离与基础时长的乘积，另将起点限制到 [0, 1]。零时长路径直接更新属性。
- `0x18293ABD0` 给采样器传模式 1。采样器在 `0x1826F5530` 至 `0x1826F5550` 从系数表取该模式的两组系数，表项 `0x182C1F080` 两组均为 (−2, 3, 0)，横纵坐标均为 `3u² − 2u³`。原版从归一化时间开始，按斜率使用最多八步 Newton 迭代，再回退二分。误差上限使用 `1 / (200 × 时长秒数)`，斜率阈值为 `1e−6`。因此求值的有限容差会在某些时间点产生与严格线性进度不同的数值。动画回调 `0x1827C0814` 将这一进度乘以位移差再加起点。
- Windows 菜单栏现在使用相同多项式和求值策略，反转从当前位置开始。数值测试使用 150 ms 过渡的 15、30、60 ms 样本。Qt 时间以整数毫秒推进，原版由服务端采集更细时间。本轮仍未验证各类 Spaces、全屏和强制中断的等价状态。
- 强制显示分支关联的是已中断记录。`0x182932188` 的诊断将记录偏移 8 的低位标为 reveal interrupted。`0x18293EAFC` 检查该位并设置解码处理器读取的按引用标志。中断与普通反转有各自路径。

证据见 `SkyLight-menubar-curve-sampling-arm64e.txt`。


普通反转取消旧动画时，0x1826F5284 以完成标志 0 调用清理回调。0x1827C083C 据此跳过应用旧目标，清理仍执行。Windows 同样停止旧动画，并从此前已应用的显示位置启动相反方向。SkyLight 还在 `0x18293A9AC` 读取正值时长覆盖，写入范围见下文的显示器可见性覆盖。

### WindowServer 的分 Space 显隐目标和中断入口

- `SLSInterruptMenuBarReveal` 在 `0x182A24F50` 转入 `0x1829A5CD4`。该入口使用调用者传入的标识通过 `0x182996A38` 查找 Space 对象，在锁内调用 `0x18299822C`。被调函数按 Space 类型清理部分状态，再将该 Space 的 `+0xE0` 字节置 1、`+0xD4` 置零。若 `+0x40` 指针非空，还将其指向对象的 `+0xA4` 置 1。同一入口先发送 `0x76DC` 请求，令服务端更新应用记录，再以传入的 Space 标识进入上述本地路径。普通动画反转使用动画取消入口 `0x1826F5200`。
- `0x18293A774` 至 `0x18293A998` 选择显示目标。解析实际 CFString 描述符后，可区分 `NoForegroundProc`、`app`、`fsAppNoInfo`、`noApp` 和 `appNoInfo`。例如，无前台进程分支把目标与时长设为零。有效应用记录常从偏移 `0x40`、`0x48` 读取目标与时长，且在满足条件时可从另一个 Space 借用这两个值。Windows 目前用活动窗口及显示器矩形推断全屏。没有活动窗口与原版的这几种 Space 状态缺少可一一映射的证据。
- 普通回调在 `0x1827C03C4` 写入当前 reveal 至 `+0x80`。类型 4 的平铺全屏记录采用独立的几何更新和回调路径，见下节。

反汇编与 CFString 解码见 `SkyLight-menubar-space-and-interruption-arm64e.txt`。本轮复用了现有组件归档，并核对了两段的 SHA-256。


### 菜单栏 Space 类型与 Windows 显示器归属

- SkyLight 在 `0x182931884` 读取 Space 记录的 `+0x28`，并在 `0x182931898` 用该值索引诊断字符串表 `0x1E0245DA0`。实际表项 0–6 为 `user`、`full screen`、`system`、`unknown`、`tiled full screen`、`tile subspace`、`wall subspace`。因此 `0x1827C03A4` 单独处理的类型 4 是平铺全屏。取证见 `SkyLight-menubar-space-types-arm64e.txt`。
- `0x1827C0428` 将 `+0x114` 标为更新中。同一记录在此期间收到新请求时，只保留最新 reveal 于 `+0x118`，并置 `+0x115`。`0x1827C070C` 调用几何更新函数并传入两段回调。`0x1827C0A28` 增加共享计数，`0x1827C0960` 减少计数。减至零时，`0x1827C0980` 重新查找记录并核对类型，清除更新中标记。若存在待应用的 reveal，则清除待应用标记，从 `+0x118` 取值，并通过 `0x1827C09D8` 重新提交。
- Windows 菜单栏的全屏策略现在比较活动窗口的 Win32 显示器设备名和配置选定的 Qt 屏幕名。此前通过移动中的菜单栏 HWND 查找显示器，当菜单栏向上滑入上方屏幕时，Win32 可以返回上方屏幕。活动窗口边界仍与它所在显示器的原生矩形对照。Windows 仍依据前台窗口覆盖区域判断全屏，平铺全屏 Space 的独立更新路径尚无等价接入。
- Release x64 应用及回归工程均构建通过。定向测试覆盖上下排列的显示器、设备名大小写、同屏全屏、其他屏全屏和显示器身份未知。测试使用模拟矩形和设备名，未在物理双屏运行。日志为 `windows-menubar-display-regression.log`。


### SetMenuBars 的应用中断记录

- `SLSInterruptMenuBarReveal` 在 `0x182A24EE4` 构造 Mach 消息 `0x76DC`。SkyLight 服务表从 `0x7530` 起，每条占 `0x28` 字节。此消息对应表项 `0x1E2252C60`，指向服务入口 `0x182B4FBCC`。服务入口通过 `0x1827ABC60` 执行全局 Block `0x1E225E210`。该 Block 的回调 `0x182935B74` 经 `0x1827AFCB8` 筛选，并将第二个 Block `0x1E225E230` 传给 `0x182935BD8`，用于枚举应用记录。回调 `0x182935C98` 遇到尚无中断位且 reveal 严格处于 0 与 1 之间的记录时，将 `+8` 置 1，并将 `+0x40` 设为 1。
- SetMenuBars 解码器在 `0x182A606F8` 使用相同的枚举函数。回调 `0x18293EAFC` 遇到已有中断位的记录时设置闭包标记并停止枚举。解码器在 `0x182A60C98` 消费该标记。如果新事务的 reveal 也严格处于 0 与 1 之间，就保留中断位、令 reveal 等于 1、令时长等于 0。其余情况下清除中断位，应用事务传来的 reveal 和时长。
- 已验证同一调用先发送应用中断的服务请求，再更新传入标识对应的 Space。消息号和服务表见 `SkyLight-menubar-duration-owner-arm64e.txt`，应用记录和事务消费见 `SkyLight-menubar-tiled-replay-arm64e.txt`。两份摘录以归档 `__TEXT` 和 `__AUTH_CONST` 的 SHA-256 锚定。

### 显示器可见性覆盖的时长

- `SLSSetMenuBarVisibilityOverrideOnDisplay` 在 `0x182A24620` 写入请求状态字节，在 `0x182A24638` 写入 Mach 消息号 `0x7720`。表项 `0x1E2253700` 将请求交给 `0x182B541C4`。服务端解析显示器标识并取出状态字节。在可直接应用的路径上，`0x182935924` 比较记录的 `+0x2C`，仅在状态变化时更新并刷新。某些关闭请求把连接标识和目标记录暂存于会话 `+0xB0` 指向对象的 `+0x70` 和 `+0x78`。两个后续路径按连接标识匹配并调用 `0x182935B3C`，以状态 0 刷新后清掉暂存字段。
- 两条刷新分支在 `0x182935A78`、`0x182935AB0` 将双精度 `0.15` 写入会话 `+0x20`、`+0xD8` 对象的 `+0x140`。`0x18293A9AC` 读取同一字段，以正值覆盖该次的基础时长，普通动画随后仍按剩余距离缩放时长。`0x182935AC8` 在刷新返回后清零。因此显示器可见性覆盖有自己的状态变化条件和时长范围。
- Windows 现有入口根据策略和活动窗口判断显隐，配置中没有上述按显示器发出的显隐覆盖请求。当前基础时长已是 150 毫秒。待核对调用覆盖及中断接口的上游交互，再确定对应的 Windows 状态。证据见 `SkyLight-menubar-duration-owner-arm64e.txt`。

### 通知分组偏好的存储粒度

- `NotificationsSettings` 的 ARM64e 描述符 `0x10007D648` 定义 `Notifier`，字段含 `bundleIdentifier` 和 `_settings`。其嵌套 `Settings` 描述符 `0x10007D6B4` 的字段含 `notificationSettings`、`centerType` 和内容可见性。分组 getter 与 setter 通过 `0x10000AEC4` 访问此 Settings 实例，然后调用选择器 `groupingSetting` 和 `setGroupingSetting:`。因此有证据支持把分组设置按通知来源保存。
- `NotificationGrouping` 的字段表 `0x10008872C` 依次列出 `automatic`、`source` 和 `off`。`0x10004C538` 将原始值 0–2 直接写入枚举字节。自动模式组键和 Windows 适配详见下方。
- 使用既有扩展原件复核 SHA-256 后提取。证据为 `NotificationsSettings-grouping-fields-arm64e.txt` 和 `NotificationsSettings-grouping-calls-arm64e.txt`。


### 通知中心自动分组的组键路径

- 复用 26B131 的 NotificationCenter 可执行文件。它在 `0x10022041C` 读取 `groupingSetting`，将 1 和 2 分别保留为 1 和 2，其余值归入 0。应用记录字段表 `0x100336640` 也包含独立的 `grouping` 字段。
- 组键构建分支在 `0x1001EB3F4` 至 `0x1001EB400` 检查模式。模式 1 直接构造 `byApp`，只传应用标识。模式 0 先通过接口读取一个可选字符串，在 `0x1001EB43C` 至 `0x1001EB458` 判断有值且非空。满足时在 `0x1001EB490` 至 `0x1001EB49C` 将该字符串与应用标识一起写入 `byThread`，否则在 `0x1001EB4F8` 至 `0x1001EB538` 回退到 `byApp`。两个枚举标签均从 Mach-O 链式导入确认。模式 2 在 `0x1001EB4A4` 绕过这两种组标签，进入下文所述单条标识路径。
- 接口槽 `+0x60` 的两个实现使用不同的数据模型。两条线程路径及其回退条件见下文。

证据见 `NotificationCenter-grouping-mode-dispatch-arm64e.txt`、`NotificationCenter-grouping-method-references-arm64e.txt` 及同目录的选择器和字段表。


### 自动分组读取的本地与远程线程字段

- 自动分组在 `0x1001EB438` 使用判别值 `0x9FC1` 调用接口槽 `+0x60`。槽地址 `0x10036A860` 指向 `0x10021FF64`，读取 `RemoteNotificationListItem` 的 `threadID`。类型描述符 `0x10031018C` 的第 27 个零基字段对应元数据 `+0x7C`。该字段在 `0x10021EF9C` 写入，值来自 `0x10021EF58` 的 `threadIdentifier` 选择器。
- 另一个槽 `0x100363F78` 经 `0x10016D1F0` 进入 `DisplayNotification` 的记录路径，在 `0x10016BC40` 读取键 `thre`。该键无值时，`0x10016BCAC` 检查来源字符串是否以 `com.apple.` 开头。满足时读取 `usda` 字典中的 `_tiidentifier_`，并在 `0x10016BD40` 尝试转换为 Swift `String`。键缺失或转换失败时返回空值，由组键分支回退至应用组。
- 核对了本机 Windows SDK 10.0.26100.0 的头文件。当前 `UserNotificationListener` 返回的 `UserNotification.Notification()` 提供 `INotification` 的可视内容和过期时间。 `Group()` 定义在发送端使用的 `IToastNotification2` 上，项目当前读取路径未取得此字段。Windows 适配应明确区分可获得的应用身份与缺失的线程键，避免从标题或正文猜测分组。

证据见 `NotificationCenter-grouping-thread-witnesses-arm64e.txt` 及既有 `NotificationCenter-grouping-mode-dispatch-arm64e.txt`。

### 关闭分组的单条通知标识与 Windows 接入

- 关闭分组在 `0x1001EB4C0` 取接口槽 `+0x50` 的单条标识，随后由 `0x100071120` 转为组键。`RemoteNotificationListItem` 的槽 `0x10036A850` 调用 `0x10021E9B4`，读取元数据 `+0x50` 对应的第 16 个零基字段 `opaqueID`，返回类型值 1，直接保留字符串。构造器 `0x10021EA44` 在 `0x10021EED0` 写入调用者提供的该值。已定位模型字段，文字格式由上游提供。
- `DisplayNotification` 类型描述符 `0x10030D624` 的 `record` 指向 `NotificationRecord`，其第二个字段为 `uuid`。槽 `0x100363F68` 经 `0x10016AAC8` 读取这条记录，返回类型值 0。`0x100071120` 对该类型调用 `uuid_unparse_upper`，再把结果转为 Swift 字符串。证据见 `NotificationCenter-grouping-item-identity-arm64e.txt`。
- Windows 面板通过通知卡片的菜单保存每个来源的模式。自动模式按来源和非空线程分组，缺少线程时按来源合并；按来源模式忽略线程；关闭模式复用项目 UUID 或 Windows 通知 ID。折叠组的关闭操作按组成员清除，通知菜单仍可清除该来源的全部通知。
- 已有 Windows 通知通过 WinRT 读取和排队清除。该接口返回应用身份与数字 ID，线程缺失时自动模式使用来源组。项目内通知可在发布时传入线程，历史记录会持久化该字段；现有发布入口默认不传线程。卡片菜单是项目的设置入口。原版系统设置页面及系统隐私策略还需独立核对。
- Release x64 应用及回归工程均构建通过。无画面测试覆盖三档分组、持久化、按组选中清除、100 条本地通知、系统通知、混合列表与读取队列，日志为 `windows-notification-grouping-regression.log`。

### 聚焦剪贴板过期路径

- `SpotlightUIShared` 在 `0x22F0B095C` 读取 `historyTimeout`，在 `0x22F0B0960` 将整数秒数转换为双精度，并在 `0x22F0B0998` 调用 `collectExpiredItemsFromItems:expirationThresholdInSeconds:outputNextExpirationDate:`。两个选择器均由实体机的缓存跳板和选择器字符串确认。
- 收集器在 `0x22F0AFD34` 取得当前时间，逐项在 `0x22F0AFE1C` 读取 `attributeSet.lastUsedDate`，在 `0x22F0AFE2C` 加上保留时长。它以当前时间为接收者调用 `laterDate:`，返回当前时间时将项目 ID 加入过期集合。缺少上次使用日期的分支单独处理。有较晚到期项目时维护下一次到期时间，并从 `0x22F0B0ACC` 开始计算调度间隔。
- 复用本地的 26B131 SpotlightUIShared 代码段，补采 12 组选择器跳板与字符串。可复核证据为 `SpotlightUIShared-clipboard-expiry-arm64e.txt` 和 `SpotlightUIShared-clipboard-expiry-cache-slices.json`。
- Windows 在「窗口 → 聚焦搜索」接入 30 分钟、8 小时、7 天三档，默认 8 小时。WinRT 提供的是历史项 `Timestamp`，项目用该时间加保留时长。在面板打开期间到期时更新结果，并在激活记录前复查。有更长保留时限时仍可匹配 Windows 保存的较早记录。Windows 继续保管和还原其原生历史，项目的到期规则仅决定聚焦结果是否可见。
- Release x64 应用和回归工程均构建通过。无画面测试覆盖三档、截止边界、设置即时更新和与搜索词组合的筛选，使用模拟的 Windows 记录时间。日志为 `windows-spotlight-clipboard-retention-regression.log`。

### 通知预览可见性

- `0x10012B8B4` 调用接口槽 `+0x170`，在 `DisplayNotification` 走 `0x10016CAE4`，在 `RemoteNotificationListItem` 走 `0x100220638`。调用者 `0x1001D7078` 传入外层视图上下文参数 `w3` 的最低位。已找到以 `w3=0` 和 `w3=1` 调用的上游，具体展示入口的对应关系仍需追踪。
- 原生内容可见性类型的内部顺序为 `system`、`never`、`unlocked`、`always`。在远程模型，`0x10026110C` 通过表转换成预览设置原始值 `0, 2, 1, 0`，并单独标记 `system`。函数把全局和应用的 `showPreviewsSetting` 取较严格值。受限时按类别的 `hiddenPreviewShowsTitle`、`hiddenPreviewShowsSubtitle` 决定标题和副标题位；可完整显示时返回 7。
- `DisplayNotification` 分别在 `0x10016CFFC` 与 `0x10016D040` 比较其策略原始值 1 和 2，第二种还判断展示上下文位。完整显示分支 `0x10016D070` 同样返回 7。原版对锁屏、横幅、通知历史和小组件表面的具体输入仍需核对。核心分支见 `NotificationCenter-preview-visibility-arm64e.txt`。
- 从已归档的 ARM64e 切片检查 `0x1001D6564` 的八个直接调用点。包括 `0x10010D650` 在内的七处传 0，`0x1001F465C` 传 1。两种取值经 `0x1001D7074` 传入内容策略。直接调用点及切片哈希见 `NotificationCenter-preview-context-callers-arm64e.txt`。这些调用点与各用户可见表面的完整对应仍待确认。
- 通过 CLI 从同一构建拉取 179,034 字节的 `NotificationsSettings.appex/Contents/Resources/Localizable.loctable`，真机和本地 SHA-256 均为 `67c59e58b2f009bbf26f286070d0816ea516f84e6b451f8c7187d39285c305cf`。简中表为「显示预览」「始终」「解锁时」「永不」。原始文件保存在 `settings-extensions/NotificationsSettings-Localizable.loctable`。
- Windows 通知中心和项目横幅共享三档判断，兼容旧设置的隐藏预览选项。仅在活动会话解锁时显示「解锁时」预览。初始状态来自 `WTSSessionInfoEx`，由当前会话的 `WM_WTSSESSION_CHANGE` 更新，未知状态隐藏预览。Windows 自身锁屏和原生通知继续由系统管理，项目设置页提供 `ms-settings:notifications` 入口。通知类别的部分可见字段及每应用预览覆盖还未迁移。

### 专注、台前调度引导和输入扩展补采

- CLI 补采了 `FocusSettingsExtension`、`StageManagerOnboarding`、`MouseExtension` 和 `TrackpadExtension` 的 Mach-O 文件、Info.plist 和 ARM64e 依赖报告。四份可执行文件的大小和 SHA-256 与真机一致，见 `settings-focus-stage-input.json`。另补采并校验 `DoNotDisturb`、`FocusSettingsUI` 和 `UserNotificationsSettings` 的 dyld 缓存段，见 `cache-focus-notification-settings.json`。
- 专注设置扩展链接 `DoNotDisturb` 和 `FocusSettingsUI`，导入配置、选择两条服务及模式详情页。Windows 项目目前的开关用于抑制应用自身通知。系统专注状态、配置策略和项目通知的协作仍需继续分析。
- 台前调度引导在 `0x100004544` 将 `enableStageManagerGlobally` 设为真，在 `0x100004570` 保存 `stageManagerEverEnabled=true`。退出路径在 `0x100004674` 将全局启用设为假。三个位置均由 ARM64e 导入跳板确认。证据为 `StageManagerOnboarding-preferences-arm64e.txt`。引导入口与实际窗口编组分别位于不同组件，调度规则仍需从 WindowManager 验证。
- 鼠标扩展含调度中心和导航手势模型。触控板扩展另含三指及四指横向、纵向手势键和变更通知。这里只确认设置扩展和偏好标识。系统手势到窗口动作的派发仍在待核对范围。
- 以 ARM64e 依赖报告中的实际加载命令为依据，在三轮归档中补齐另 33 项框架候选的 dyld 缓存代码段。新增证据包括 StageManagerOnboarding 加载 SystemDesktopAppearance、ControlCenter 加载 CoreBluetoothUI、NotificationCenter 加载 ScreenTimeCore，以及 Spotlight 的 HybridSearch 和 SearchIntrospectionKit。归档为 `cache-observed-shell-dependencies`、`cache-observed-shell-dependencies-02`、`cache-observed-shell-dependencies-03`。缓存段逐项校验了 SHA-256。
- 243 项候选按最完整的本地证据索引。33 项有磁盘可执行文件，81 项有缓存代码段，1 项有 dyld 报告，2 项有包资源，126 项仅有初筛信息。已有 70 项在所查报告中有加载边。清单为 `system-bundle-evidence-coverage-26B131.json`。仍需按功能确认按需加载、跨进程服务和运行时扩展，静态包名命中不足以判定这些路径。另采集的 `DoNotDisturb` 位于这 243 项之外。

### 显示、声音与蓝牙设置扩展

- 通过 CLI 从 26B131 补采 `DisplaysExt`、`DisplaysSettingsIntentsExtension`、`Sound`、`SoundIntentsExtension`、`Bluetooth` 的 Mach-O、Info.plist 和 ARM64e 加载报告。五份可执行文件已逐一与真机校验长度和 SHA-256。清单及归档名称为 `settings-display-audio-bluetooth`。
- `DisplaysExt` 链接 CoreDisplay、DisplayServices 和 ProDisplayLibrary。可执行文件中已找到 `BrightnessManager`、`RefreshRateModuleView` 和 `stopMirroringForDisplay:`。这些入口分别为亮度、刷新率与镜像的后续分析提供锚点。项目亮度由 WMI 或 DDC/CI 提供，其他显示操作交给 Windows 显示设置。
- `Sound` 与 `SoundIntentsExtension` 均链接 CoreAudio。`Sound` 含 `defaultInputDevice`、`defaultOutputDevice`、`setDefaultOutputDevice:` 和 `outputBalance`。项目使用 Windows 音频端点读取输出设备、调整默认端点音量及静音，设备选择交给 Windows。
- `Bluetooth` 链接 CoreBluetooth 和 CoreBluetoothUI，包含配对完成回调、PIN 或配对码以及发现状态入口。项目使用 Windows 蓝牙接口读取已配对设备和控制无线电，将配对交给 Windows 设置。上述字符串和加载命令仅用于定位后续调用链，文件地址及加载证据见 `settings-extensions` 下对应的 `-settings-strings.txt` 和 `-dyld.txt`。

### 控制中心亮度的显示器绑定

- 26B131 `ControlCenter.app` 在 `0x1002345BC` 以 `DisplayDevice` 读取亮度。绑定回调 `0x10014E120` 至 `0x10014E128` 从参数和闭包分别取出数值与设备，再调用 `DisplayDevice.brightness` setter。`0x10014E148` 至 `0x10014E14C` 也从闭包取设备以设置滑块跟踪状态。`ControlCenter.framework` 的 `setBrightness(_:on:)` 在 `0x20A565F78` 至 `0x20A565F80` 将设备、亮度和控制器放进后续闭包。`refreshBrightnessState(for:)` 单独接收目标 `DisplayDevice`。证据和缓存代码段散列见 `ControlCenter-display-brightness-device-binding-arm64e.txt`。
- Windows 在拖动按下时捕获滑块当前的显示器标识，排队和合并请求时同时保留目标与数值。WMI 以读取时的 `InstanceName` 构造方法对象路径，检查该实例仍有效并要求 `WmiSetBrightness` 返回成功，随后从同一实例读回实际亮度。DDC/CI 以显示器名称、设备接口和物理监视器描述辅助核对目标。刷新已选中其他显示器时，旧请求会报告显示器变化。[WMI 显示器亮度](https://learn.microsoft.com/windows/win32/wmicoreprov/wmimonitorbrightness) · [WmiSetBrightness](https://learn.microsoft.com/windows/win32/wmicoreprov/wmisetbrightness-method-in-class-wmimonitorbrightnessmethods)
- Release x64 应用和回归工程均构建通过。定向测试模拟拖动期间刷新改选显示器，验证排队写入仍使用按下时的标识，之后的新输入使用新标识。日志为 `windows-control-brightness-target-regression.log`。本机只读核对确认一个活动 WMI 实例可通过同一键访问亮度及方法对象，见 `windows-control-brightness-native-capabilities.log`。多台物理显示器、镜像输出和驱动写入仍待验证。

### 控制中心声音输出设备交接

- 26B131 `ControlCenter.app` 的 ObjC 选择器 `setOutputDevice:options:completionHandler:` 位于 `0x100806828`，选择器引用 `0x1008BD4C8` 由跳板 `0x1006C1AE0` 载入。路由函数 `0x10046F4CC` 的 `0x10046F950` 至 `0x10046F960` 将设备对象、选项 0 和完成回调交给该跳板。直接调用者位于 `0x1000E50C4`、`0x100528BDC`。证据为 `ControlCenter-sound-output-route-arm64e.txt`。
- Windows 控制中心的声音输出行将该行的 `IMMDevice::GetId` 结果编码到 `ms-settings:sound-properties?endpointId=…`。缺少标识或 Qt 报告 URI 交接失败时，进入 Windows 声音设置。设备属性及默认输出选择由 Windows 处理，项目继续从系统刷新当前输出。这个平台交接会打开设置页，macOS 调用在控制中心进程中提交设备切换。[Microsoft Settings URI 文档](https://learn.microsoft.com/en-us/windows/apps/develop/launch/launch-settings#sound)
- 原版完成 Block `0x10018C250` 将收到的对象传给捕获的 Swift 回调 `0x1004721E8`，后者转入 `0x1004718B0`。该函数读取 `status` 并交给 `0x10046FAF0`。状态为 2 且关联对象存在时，还把一段后续工作交给主队列。状态枚举名称及两处调用者和列表操作的对应关系仍待核对。
- 控制器分别在 `0x10046C27C`、`0x10046C2B4`、`0x10046C2EC` 读取 AVRouting 的全局输出配置、当前输出、输出设备列表变化通知。三个通知都进入 `NotificationCenter.publisher(for:object:)`。`0x10046C428` 将六个发布者合并，`0x10046C568` 将流交给 `AsyncController.queue`。订阅回调 `0x1004720B8` 进入 `0x10046D0BC`，后者分别在 `0x10046D5B8` 和 `0x10046E05C` 重读设备列表与当前输出。绑定表和指令均见 `ControlCenter-sound-output-route-arm64e.txt`。
- Windows 通过 `IMMNotificationClient` 监听默认媒体输出、端点增删、端点状态和显示名称变化。回调把同一批变化合并后投递给 Qt，沿用系统控制异步队列重新读取当前端点、设备列表、音量和静音。原端点消失时清除旧音量和静音状态。既有轮询仍负责其他状态和未能订阅的环境。[Microsoft Core Audio 设备事件](https://learn.microsoft.com/windows/win32/coreaudio/device-events)
- 最终 Release x64 应用和回归工程均已构建通过。定向回归覆盖设备行交接、读取期间保留最新刷新和后台读取未完成时销毁。测试日志为 `windows-control-audio-device-events-regression.log`。真实设备变化触发回调与切换后界面状态仍待实机验证。
- 设备行交接用例 `desktopControlCenterSoundRowsOpenTheirWindowsEndpoints` 截获两行的 Qt URL 交接并核对各自的端点，同时覆盖缺少标识时的声音设置入口。日志为 `windows-control-sound-output-regression.log`。实体 Windows 已向系统派发指定端点和通用声音设置 URI；当前会话未从可访问性树读到目标页，实际页面确认和硬件切换仍待完成。见 `windows-control-sound-output-native-routing.log`。

## Finder 图标与面板复核（2026-11-30）

真机报告 macOS 27.2.1（26B131）。Finder、ControlCenter、NotificationCenter 的 Mach-O 和各自的 Assets.car 共六项，SHA-256 与已有 26B131 归档一致。Finder 的资产表用真机的 `assetutil --info` 读取。其包含六组 IconGroup、三个 IconImageStack、42 项 Icon Image 以及 Finder 应用图标和 iCloud、预览相关资源。系统符号来自真机的 AppKit `NSImage(systemSymbolName:)`。本次用 CLI 读取系统文件、输出资源清单和导出图标，无新增截图或录屏。

| 区域 | 依据与项目对应 |
| --- | --- |
| Finder 图标 | Finder 二进制字符串区在文件偏移 `0x9e07fa` 记录 `rectangle.split.3x1`，在 `0x9e087d` 起记录图标网格相关名称。同一符号区也包含 `chevron.backward`、`chevron.forward` 和 `ellipsis.circle`。本次按项目 31 个界面用途导出符号，资源由 `finder.qrc` 和 `LineIcon.qml` 加载，普通文件关联沿用 Windows Shell。Finder.icns、GenericFolderIcon.icns、GenericDocumentIcon.icns 和 TrashIcon.icns 的 256 像素版本用于对应应用图标和实体图标。用途到具体符号的映射包含按现有控件语义选择的符号，静态字符串命中不能单独确认每个控件在 macOS 上的绑定。 |
| Finder 布局与菜单 | 窄窗优先分配导航、搜索及更多菜单所需宽度，视图和排序使用更多菜单作为后备入口。预览分栏为文件区保留一列宽度，路径和状态栏按文件区宽度铺设。AppKit 切片确认菜单栏会话与子菜单跟踪分开。Windows 左右键切换根菜单后选中第一个可用项目，子菜单保留自己的导航。 |
| 控制中心 | 既有 1710×1112 参考画面中，根磁贴组占约 292×520 点，首行距菜单栏底部约 12 点，右缘距显示器边缘约 14 点。本次以该几何调整磁贴组宽度、行高、间距和显示器右缘锚点。从已显示的根面板切换菜单栏详情时，复用磁贴展开过渡。真机 Swift 字段包含 `_BentoTransitionCoordinator`、`transitionSpeed` 和 `animatedFadeOut`。具体根窗口开闭和详情反转的完整时钟参数仍待确认。 |
| 通知中心 | 以现有参考画面的约 374 点总宽度和 y=48 附近的首张卡片调整栏宽和页首布局。保留已确认的通知分组弹簧参数，已连接时隐藏连接提示卡。窗口入场、退场、清除过渡与逐帧表现尚未完成原版对照。 |

取证文件位于本地 `artifacts/finder-motion/macos-static-26B131/`。其中有 `Finder-assets-info.json`、`Finder-system-symbol-map.json`、导出脚本及 `finder-icon-source/manifest.json`。本轮未调整液态玻璃材质参数。

Windows 实机以公开系统接口核对了两条读取路径。连接配置接口返回当前连接的 SSID，通知监听在该设备的既有授权下返回了 Toast 集合。验证输出仅记录是否读取成功和集合类型，不记录 SSID、BSSID 或通知内容。位置授权仍由 Windows 决定附近网络列表是否可读，通知中心每次刷新均以操作系统返回的通知授权状态为准。

### Finder 菜单和面板布局补充核对

- 已归档的 1710×1112 Finder「文件」菜单参考里，面板约从 x=84 到 x=328，第一组相邻行中心间距约 24 点，普通标题距面板左缘约 16 点，快捷键距右缘约 19 点。Windows 菜单栏弹出菜单以这组数值设置行高、左右栏和最小宽度，保留长内容扩展。标题在快捷键和子菜单箭头之前截断，弹出面板以菜单栏项左下方为锚。
- 已归档通知中心参考里，短卡片约高 56 点，图标约 32 点，时间与粗体标题处在同一行。Windows 卡片使用标题、时间和正文各自的区域，并按实际正文宽度计算至多四行的高度。隐藏预览时使用固定短卡片。分组仍沿用已有弹簧。
- 已归档控制中心参考中，无状态副标题的磁贴垂直居中，长 Wi-Fi 名称在第二行末尾截断。Windows 采用相同的排布。此次布局核对继续使用既有参考和本地测试，未新增 Mac 截图或录屏。


### 连续圆角紧边界公式复核（26B131）

- 原有反汇编摘要对 `0x18dfc9670–0x18dfc96ac` 的公式整理有误：`0xbff721e8a7a4b61b` 解码为 −1.4457785175867517，`0x400721e8a7a4b61b` 为 2.8915570351735034。前一条指令已把半尺寸乘二，随后乘的是前一个系数。因此最终混合为 `clamp(2.8915570351735034 × (1 − halfSize / scaledRadius), 0, 1)`，不是额外再将半尺寸乘二。`0x18dfc9590–0x18dfc95a0` 确认尺寸先乘 0.5，`0x18dfc9734` 将相同的半尺寸写入 SDF 参数。原始片段、常量和各段 SHA-256 见 `executables/QuartzCore-continuous-blend-correction.txt`。
- 已修正 Windows Dock 与 Spotlight 共用的 `continuousRoundedBox`，其余表面的普通圆角分支和小组件不受影响。此前一个 56×56、半径 28 的输入会错误得到混合 (0, 0)，原生结果为 (1, 1)。混合同时影响连续轮廓、圆角法线和使用这些法线的折射。
- Spotlight 快捷按钮的默认样式函数 `0x2adf1123c` 读取 `0x2d8040848`（已绑定为 `RoundedCornerStyle.continuous`）；`0x2adebc834` 调用该函数，并在 `0x2adebc864` 以空半径构造玻璃元素。`0x2adf127a0` 进入 `Capsule.path(in:)`。Windows 对这四个对象启用连续轮廓，并以 `min(width, height) / 2` 设置半径。主面板原有连续圆角及展开半径过渡保留。
- 必要数值验证只使用离屏 1×1 浮点缓冲，没有读取桌面画面、生成图片或进行外观检查。原生 CPU 指令序列提供 32 组参数，涵盖 Dock、Spotlight、窄面板及 100%、125%、150%、200% 缩放；实际 GLSL 的混合结果最大绝对误差为 2.08616×10⁻⁷。生产 Standard、ContextMenu 和 Dock 三个着色器分支编译与链接通过。将旧公式代入同一探针会在首个输入失败，确认该验证能检出原错误。日志为 `windows-continuous-blend-probe.log` 与 `windows-continuous-blend-before.log`，探针和原生字节推导脚本位于 `artifacts/macos-static/analysis-tools/`。Windows Release x64 应用构建通过，日志为 `windows-continuous-corner-build.log`。
- 本次仅关闭连续圆角混合及快捷按钮样式这两项已证明的差异。Dock 模糊/mip、颜色与高光，各专用表面的最终材质、Spotlight 形状集合平滑和状态绑定仍未完成；持续目标保持进行中。

- 补充版本选择证据：`Defaults.Storage` 的 Swift 字段偏移向量确认 `v2` 位于 +0x0c、`v2Icons` 位于 +0x0d；管理器初始化将该结构复制到实例 +0x90，版本判断读取 +0x9c / +0x9d。无偏好覆盖的默认路径把二者都设为 1。环境 `features` 仍可显式覆盖版本，因此尚不能将 Dock 各状态的有效半径统一认定为 V2 的常量。原始指令和元数据映射见 `executables/DesignLibrary-material-version-policy.txt`；后续应核对偏好路径、Dock 的环境覆盖及 `ClearDiffusionAmount`。


### Dock 外瓣阈值单位与扩散处理补充

- `DesignLibrary` 的 `0x195eec5d0–0x195eec628` 解析外瓣阈值，V2 返回 −1、0；V1 第二个阈值返回 `pixelLength − 1`。QuartzCore 在 `0x18debc690 / 0x18debc6a4` 读取两个阈值，经 `0x18debd064–0x18debd070` 转为 float，再于 `0x18debd190 / 0x18debd194` 写入材质参数 +32/+36。AIR 使用 `opacity × saturate((signedDistance − distance0) / (distance1 − distance0))`。阈值和折射高度、位移使用相同材质距离单位。证据见 `executables/Dock-refraction-threshold-units.txt` 及两份 QuartzCore 输入/打包指令记录。
- Windows 的 SDF 为设备像素，原先只对折射高度和位移乘 DPR，外瓣混合仍写成 `0.20 × clamp(1 − distPx, 0, 1)`。已把外瓣阈值、不透明度加入解析结构，并把阈值与折射参数一起换算后传给着色器。100% 下保持原值，125%、150%、200% 下按同一逻辑距离混合。这项修正继续使用当前接入的 V2 阈值，完整的版本/状态绑定仍待核对。
- 单次定向离屏探针使用实际生产表达式及实际参数头文件，在 4 档 DPR、7 个边缘深度上验证 28 个混合结果，最大绝对误差为 1.49012×10⁻⁸。旧实现会在 DPR=1.25、逻辑深度=0.25 时输出 0.1375，原生公式为 0.15。三个生产着色器分支编译与链接通过，上轮 32 个连续圆角输入仍通过；未采集桌面或输出图片。日志为 `windows-dock-outer-blend-dpi.log` 和 `windows-dock-outer-blend-before.log`。
- `ClearDiffusionAmount` 的输入已定位为 `Environment` 第 24 个字段 `diffusion`，偏移由元数据 +0x70 读取。V2 关闭或可选值为空时不改写；显式值 d<0.5 时将常量模糊或插值端点乘 2d；d=0.5 时不改写；d>0.5 时设置 blurFill 半径 16，正常填充不透明度为 `2(d−0.5)`，亮化和暗化为 0。证据见 `executables/DesignLibrary-Dock-clear-diffusion.txt`。Dock 实际传入的可选值仍待绑定，不能把用户透明度直接当作该值。
- 原生默认管理器所用偏好域已静态解出为 `com.apple.SwiftUI`，V2 对应 `CalistogaGlass`。本次 CLI 只读查询返回该域不存在，已归档于 `executables/DesignLibrary-CalistogaGlass-preference.json`。这支持未设置该偏好覆盖，但不能排除 Dock 环境中的显式 features 或其他状态覆盖。

### Finder 视图绑定证据的边界

- 已新增可复用的 Mach-O / Objective-C 方法归属读取工具 `artifacts/macos-static/read-executable-image.py`。Finder 的 `FIVisualEffectView` 类地址为 `0x100bfc420`；其已发现的子类为 `FIVisualEffectSeparatorView`。目前内部类指针、直接构造地址及 nib 扫描尚未建立它与 Finder 侧栏、工具栏或主体内容的实际绑定，不能凭 `initCommon` 的 material=18 / WithinWindow 调用就改写这些区域。
- 本次 macOS CLI 仅静态读取 Finder 资源，扫描 77 个 nib 相关文件，未发现 `FIVisualEffectView` 字符串。清单为 `executables/Finder-FIVisualEffectView-nib-owners.json`。该结果只约束此类名的直接引用，不排除继承、动态构造或 AppKit 提供的视图；后续应继续核对具体调用点。

- Dock 本轮 Windows Release x64 应用构建通过，日志为 `windows-dock-refraction-dpi-build.log`。本轮未改动 Dock 命中区域、实时背景采集入口或小组件路径。
- Finder 主侧栏的 `sidebarWithViewController:` / `_setHasBaseVibrancyEffect:` 绑定已在前面的「Finder 材质调用路径」记录，本轮新增的是 AppKit 的条件：`NSSplitViewItem._wantsGlass`（`0x18ae9e328`）先要求 `_hasSolariumAppearance`，随后要求 `isSidebar` 或 `isInspector`。方法归属来自该类真实的相对方法表，三个条件名称来自共享缓存跳板与 selector 字节的绑定，并非相邻方法名称推断。`_hasSolariumAppearance`（`0x18ae9e2e0`）在具有关联对象时继续委派，否则走 `0x18a79084c` 回退，仍需核对下游视图和配方。证据为 `executables/AppKit-sidebar-glass-conditions.txt`、方法映射及 `AppKit-sidebar-glass-condition-bindings.txt`。


### Finder 普通侧栏的玻璃构造与圆角

- 本轮进一步核对普通侧栏实际的 `wrapView`，入口 `0x18a468b5c`。它在 `0x18a468bac` 查询 split view item 的 `_wantsGlass`，在命中路径 `0x18a468e28–0x18a468e48` 从已绑定的 `NSGlassEffectView` 类槽 `0x1e0772bb8` 构造玻璃。`0x18a468e4c` 清零 d0，`0x18a468e50` 调用 `setCornerRadius:`；`0x18a468e58–0x18a468e5c` 关闭 `effectIsInteractive`。`0x18a468ea8–0x18a468eac` 启用 `_adaptiveAppearance`。随后从容器读取 `_glassVariant`，传给玻璃的 `set_variant:`。
- 同一类的 `_glassVariant`（`0x18ae9f548`）在 `isSidebar` 时返回 18，在 `isInspector` 时返回 19，其余返回 0。普通侧栏因此与前面确认的全屏侧栏一样使用 `Configuration.abuttedSidebar`。`wrapView` 与这个 `_glassVariant` 的方法项分别位于 `0x18b7a3384`、`0x18b7a3030`，二者都落在 `0x18b7a2f38` 的同一份 92 项相对方法表中，避免把其他控件的同名 getter 当作调用目标。具体 selector、构造指令及 SHA-256 见 `executables/AppKit-ordinary-sidebar-glass-radius.txt` 和 `AppKit-sidebar-glass-construction-bindings.txt`。
- `0x18ae9f58c` 的辅助调用读取该玻璃的 `effectiveCornerRadii`，经 `caCornerRadii` 转换后调用另一个视图的 `setPunchOutCornerRadii:`；它没有改写这块玻璃自身的 `cornerRadius`。外层窗口裁切及采集几何是另一个问题，不能拿来支持玻璃自身保留 12 点圆角。
- 已将 Windows 的 `finder.sidebar.glassRadius` 默认值由 12 改为 0，并更新正常宿主入口的注释；全屏仍显式使用 0。该值经 `NativeShell::updateAcrylic` 的实际调用传到 `WidgetGlass::fit`，后者调用 `setGlassObjectCornerRadius(..., true)`，保证 0 使用直角轮廓。保留现有外层窗口裁切与上下采集内缩；这些几何尚未完成对齐，侧栏最终光学配方也仍待落实。
- 本次仅做资源解析、参数范围和实际调用链检查，以及 Windows Release x64 应用构建；均通过。日志为 `windows-finder-sidebar-radius-code-check.log`、`windows-finder-sidebar-radius-build.log`。没有新增外观检查、截图、录屏或全量回归。


### AppKit 菜单背景与选中行的独立材质

- 新增的 `artifacts/macos-static/read-cache-objc-class.py` 从真实缓存类地址读取 Objective-C 元数据，同时处理 dyld 的带标签相对方法表数组，保留附加映像中的方法项与 selector 原始字节。该工具用于本轮菜单取证，不调用 UI 或读取屏幕。
- `NSMenuWindowManager` 的类地址为 `0x1eeb4d1d0`，`initWithFrame:windowRef:` 入口为 `0x18ab703a4`。它创建 `NSMenuWindowManagerWindow`，后者的 `backgroundView` 实际对象为 `NSMenuWindowManagerBackgroundView`；相关类和方法均已由类元数据核对，而非按相邻代码猜测。类映射见 `executables/AppKit-NSMenuWindowManager-methods.json`、`AppKit-menu-managed-window-methods.json`、`AppKit-menu-managed-background-methods.json`。
- 选中行是独立的 `NSVisualEffectView`，存于管理器 +0x90。`0x18ab70698–0x18ab706d8` 依次设置 material=35、state=1、blendingMode=0、emphasized=true、clipsToBounds=true 和 `_materialCornerRadius=4`；`0x18ab706e4` 启用 `_useContinuousCorners`，并在初始状态隐藏。对应 selector 已从真实共享缓存跳板和字节核对。证据见 `executables/AppKit-menu-selection-material-geometry.txt`、`AppKit-menu-selection-state-bindings.txt`、`AppKit-menu-background-geometry-bindings.txt`。
- `setSelectionMaterialRect:`（`0x18ab71784`）按矩形是否为空控制隐藏，非空时更新这块独立视图的 frame。`setUsesMenuBarMaterial:`（`0x18ab7163c`）将背景材质切换为 24 / 5，将选中行材质对应切换为 35 / 36，不重设选中行圆角。需要继续核对各具体菜单入口使用的管理器／遮罩和后续材质解析，不能把这些编号直接当成 DesignLibrary 配方编号。
- 菜单背景在构造时调用 `_setCornerRadius: 6`，但 `setMaskImage:`（`0x18ab719b8`）在收到外部遮罩时把背景半径置零并安装该遮罩；无遮罩时恢复 6。因此 6 不是最终菜单外轮廓的充分证据，本轮保留现有外轮廓参数。该遮罩路径只操作 `backgroundView`，不覆盖选中行视图，后者的 4 点材质圆角可单独落实。
- 已将 Windows `menu.highlightRadius` 默认值从 9 改为 4，实际 `LiquidGlassMenu::paintContents` 继续读取该值，保留显式主题覆盖。选中行的连续轮廓、渐变／描边替换和原生材质颜色仍未完成；本次没有把半径修正表述为整个选中行材质已对齐。
- 参数范围及实际消费点检查通过，日志为 `windows-menu-selection-radius-code-check.log`。Windows Release x64 应用构建通过，日志为 `windows-menu-selection-radius-build.log`；不进行外观检查、截图、录屏或全量回归。


### 菜单选中行接入原生连续距离场

- `LiquidGlassMenuSurface` 现在为选中行维护独立的场景对象，使用已验证的 4 点默认半径与连续轮廓。仅当前活动、可见、可用、非分隔符且有有效区域的菜单项显示该对象。液态玻璃样式下，原来的 QPainter 圆弧高亮不再重复绘制。其他材质样式继续使用原有绘制路径。
- 新对象复用 `continuousRoundedBox`：紧边界轴混合、四次多项式、圆形边界混合与 binary16 距离舍入都来自此前提取的 QuartzCore 代码。填充路径使用原生覆盖率 `clamp(0.5 − signedDistance / max(fwidth(signedDistance), 0.0001), 0, 1)`，独立于背景画质档位的边缘缩放。未使用圆弧或自行拟合的贝塞尔曲线替代该距离函数。
- 行矩形使用与内容绘制相同的面板原点、内边距、弹出锚点、位移和缩放；圆角与描边宽度同步缩放，并换算到设备像素。独立对象的宿主圆角裁切限制其绘制范围，避免滚动或动画时高亮进入菜单外的透明留白。透明度跟随菜单呈现值；它不额外受背景材质的不透明度／颜色调整影响，也不对背景做第二次折射。
- 填充层仍读取 `menu.highlightTop`、`menu.highlightBottom`、`menu.highlightRim` 等既有主题参数。这些不是已确认的原生颜色或滤镜公式；原生材质 35 / 36 的实际颜色、饱和度与合成，以及菜单外轮廓遮罩仍是未完成项。本次关闭的是选中行的连续距离几何和覆盖率接入差异。
- 数值验证器直接解释归档 AIR 的 `supercircle_sdf` SSA，使用其原始常量与 half 转换生成 44 个覆盖率参考值，覆盖 100%、125%、150%、200% DPR 的边角和边缘位置。完整生产 ContextMenu 片元程序在离屏浮点缓冲中求值，最大 alpha 误差为 8.84533×10⁻⁵；呈现淡出、填充状态复位和宿主裁切检查通过。切回圆弧轮廓的对照组在首个有差异输入失败，误差为 0.0473524。三个生产着色器分支均编译、链接通过。日志与输入、源码哈希见 `windows-menu-continuous-selection-verification.json`；未读取屏幕或输出图片。
- Windows Release x64 应用构建通过。构建期间还发现当前工作区控制中心入口引用了不存在的 `isEditing()`。编辑页实际由 `openDetail("edit")` 写入 `m_detail`，已有 `detail().isEmpty()` 判断覆盖它，因此移除了重复调用，保留返回上一层的行为。最终构建日志为 `windows-menu-continuous-selection-final-build.log`。


### 通知卡片几何与共享液态玻璃边缘覆盖

- `NotificationBackgroundModifier` 的类型描述符为 `0x10030c70c`，字段包括 `showDetails`、`isObscured`、`_colorScheme`、`_reduceMotion` 与 `_bannerSlideProgress`。其主体在 `0x10011a1e8` 读取 `RoundedCornerStyle.continuous`，在 `0x10011a240` 加载两个 20 点半径，再于 `0x10011a27c` 将该 `RoundedRectangle` 传入 `_glassEffect(_:in:)`。Windows 仅通知行改为 20 点连续轮廓；连接提示、空提示和小组件保留原有参数。每次复用场景对象均显式重设连续轮廓状态，防止不同类型行之间残留状态。
- 通知专用材质调用位于 `0x10011a4f8`，其 `forceSubdued` 来自 `isObscured`。此处 `identity` 权重为 `reduceMotion ? 1 - bannerSlideProgress : 0`，不能替换成通知分组展开进度或任意透明度。`surfaceSize` 为 `medium`。SwiftUICore 的 `forceSubdued` 修改 `_Glass` 结构的启用／禁用位 `0x20`，DesignLibrary 对应选项另为 `0x40`，尚需完成两者之间的翻译与最终光学参数追踪。证据为 `NotificationCenter-background-shape-bindings.txt`、`NotificationCenter-background-shape-state.json` 及同名 `.txt`。
- QuartzCore 原生 AIR 对材质边缘同样使用线性解析覆盖率。共享 ContextMenu 液态玻璃路径由 `smoothstep` 改为 `clamp(0.5 + distPx / max(abs(dFdx(distPx)) + abs(dFdy(distPx)), 0.0001), 0, 1)`。该路径覆盖菜单、Spotlight、控制中心和通知；其覆盖率不再受 Windows 边缘画质倍率影响。Dock 已有对应公式；小组件与其他材质模式保留既有路径。
- 定向探针直接解释归档的原生 `supercircle_sdf` AIR，生成 44 个通知卡片边缘参考输入，覆盖 100%、125%、150%、200% DPR。完整生产片元程序在 0.85、1.0、1.3 三个边缘质量倍率下均通过，最大 alpha 误差为 `0.000291586`；三个生产着色器分支编译与链接通过。恢复旧 `smoothstep` 的对照组失败，误差为 `0.0035789`，退出码为预期的 9。未读取屏幕或输出图片。
- Windows Release x64 构建通过；日志为 `windows-notification-native-coverage-build.log`。本次验证与哈希记录在 `windows-notification-native-coverage-verification.json`。通知专用配方的最终颜色、折射、扩散及 subdued／identity 状态合成仍未完成，持续目标保持进行中。


### 菜单选中行的强调色与前景合成

- 沿 `NSVisualEffectView` 的实际实现工厂继续追踪。`0x18b19b414` 将材质 4、35、36 送入同一组实现选择；绑定槽 `0x1e0773a28` 对应 `NSVisualEffectViewColorMatrixImpl`。该类的实例方法表为 `0x18b780300`，填充颜色方法为 `0x18b19d244`，填充层更新方法为 `0x18b19d0dc`。类表、绑定与指令证据见 `AppKit-menu-selection-impl.json`、`AppKit-visual-effect-implementation-class-bindings.json`、`AppKit-menu-selection-color-material.json`。
- 绘制参数的 `+0x18` 字节中，bit 1 是 emphasized，bit 0 是 active。菜单管理器为独立选中行显式启用 emphasized。强调状态取 `controlAccentColor`；材质 35 在 `AppleAccentColor == -2` 时改取 `controlAccentBlueColor`。非强调状态另取 quaternary／quinary label color 并使用 glass compositing filter，不能与当前选中行路径混用。强调路径在 `0x18b19d1a0` 直接设置 `CALayer.backgroundColor`，并在 `0x18b19d1bc` 以 nil 清除 compositingFilter。
- Mac CLI 只构造未附着窗口的材质组件并读取参数，没有显示视图或读取屏幕。参考机在默认强调色（AppleAccentColor 未设置）下，材质 35 的实际实现为 `NSVisualEffectViewColorMatrixImpl`；浅色和深色均得到 sRGB `[0, 122/255, 1, 1]` 的单一填充层、nil 合成滤镜和空子层。NSColor 参数另确认 `selectedMenuItemTextColor` 为 `[1, 1, 1, 1]`。原始结果分别见 `AppKit-menu-selection-component-parameters.json`、`AppKit-menu-selection-native-colors.json` 与 `AppKit-menu-selection-appearance-state.json`。
- Windows 液态玻璃选中行改用同色上下端、透明描边、零描边宽度的独立填充对象，默认强调色为 `#007aff`，不再读取旧渐变和描边。选中行的文字、快捷键、勾选标记与子菜单符号使用 `#ffffff`；有 QIcon 的行进入 Selected 状态。浅色和深色各有独立主题字段，保留主题覆盖；其他材质模式沿用原有参数。
- 当前对齐范围为参考机默认强调色的强调选中行。系统强调色切换、材质 35 的多色专用分支、非强调状态和菜单外轮廓／背景材质仍需继续绑定；不将此改动表述为整个菜单已完全一致。
- 完整生产着色器与打包主题参数的定向验证通过：默认强调色及白色前景在浅色／深色均与原生组件 RGBA 一致；44 组原生 AIR 边缘参考值在 4 档 DPR、3 档边缘质量倍率下最大 alpha 误差为 `0.0000884533`。Windows Release x64 构建通过。日志为 `windows-menu-native-accent-numeric.log`、`windows-menu-native-accent-build.log`，范围、剩余项与哈希见 `windows-menu-native-accent-verification.json`；未读取屏幕或输出图片。

### AppKit 普通菜单与菜单栏菜单的背景颜色合成

- 在每个 `NSAppearance.performAsCurrentDrawingAppearance` 作用域内构造未附着窗口的 `NSMenuWindowManagerBackgroundView`，读取布局后的层、滤镜及颜色空间。该作用域是正确解析 CoreUI 浅色／深色参数的必要条件，单纯设置 view.appearance 后直接调用 updateLayer 会沿用当前绘制外观。未显示窗口、采集屏幕或输出图片。完整脚本与结果为 `executables/AppKit-menu-background-material-variants.swift` 和同名 `.json`；初期没有绘制外观作用域的探索结果不作为参考参数。
- 普通背景为材质 24，菜单栏模式为材质 5，二者都通过 CoreUI 实现。背景层的顺序为 `sdrNormalize → gaussianBlur → colorSaturate`，随后是 extended-sRGB 填充层、darken／lighten 合成层和独立 `CAChameleonLayer`。两种材质的 gaussianBlur.inputRadius 均为 30，CABackdropLayer.scale 均为 0.125，normalizeEdges 为 true。这里只记录这些采样／模糊参数，尚未把它们当成已完成的 Windows 滤波核。

| 材质与外观 | 饱和度 | 填充 RGB | 填充 alpha | 最后明暗限制 |
| --- | --- | --- | --- | --- |
| 24 浅色 | 2.0 | 0.9646000862 / 0.9648000002 / 0.9646000862 | 0.6000000238 | darken 0.9449999928 |
| 24 深色 | 2.0 | 0.1569000185 / 0.1569000185 / 0.1569000185 | 0.6000000238 | lighten 0.1099999994 |
| 5 浅色 | 2.1 | 0.9646000862 / 0.9648000002 / 0.9646000862 | 0.7200000286 | darken 0.9300000668 |
| 5 深色 | 2.2 | 0.1569000185 / 0.1569000185 / 0.1569000185 | 0.6999999881 | lighten 0.125 |

- QuartzCore 的 `CAAtomGetString` 确认 0x77 为 colorSaturate、0x124 为 gaussianBlur、0x152 为 inputAmount、0x17d 为 inputColorMatrix、0x1a8 为 inputPremultipliedValues。原始 atom 结果见 `QuartzCore-menu-filter-atoms.json`。`0x18deb2c0c` 的分派表将 0x77 指向 `0x18deb30a0`；后者构造饱和度矩阵。亮度权重为 0.2126／0.7152／0.0722，但红色对角增量为 **0.7873**，不是 1−0.2126。绿色和蓝色对角增量分别为 0.2848、0.9278。已按原始常量实现，不能用通用亮度插值替换。静态指令、常量、哈希与四组材质参考值见 `QuartzCore-menu-background-composition-native.json`／`.txt`，可用 `read-menu-background-composition.py` 从归档重建。
- `LiquidGlassMenuSurface` 显式启用 AppKit 菜单合成；`Presentation::MenuBar` 选择材质 5，其余菜单选择 24，子菜单沿用已有的 presentation 继承。场景每个对象显式上传启用状态及对应外观参数，独立选中行仍先执行自己的填充。其他 ContextMenu 表面没有启用此分支。菜单背景按当前屏幕坐标采样，不再使用共用路径中的模拟折射、固定彩色洗色、边缘高光与底部色带；随后执行原生饱和度矩阵、source-over 填充与 min／max 明暗限制。
- 定向探针使用完整生产着色器、实际参数头文件和由原生组件／ARM 指令重建的参考数据。32 组颜色参考值在 4 档 DPR、中心与近边缘两点上共 256 个用例通过，最大 RGB 误差为 `0.000000119209`。非均匀合成纹理使意外折射可被检查到。已有 44 组原生 AIR 几何／覆盖参考及三个生产着色器分支也通过；日志为 `windows-menu-background-composition-numeric.log`。该结果验证所接入的颜色运算，不代表整条 macOS 渲染管线的最终像素已一致。
- 尚未关闭的差异包括中间渲染缓冲格式及钳制位置、原生高斯核与 radius 到 sigma 的映射、1/8 采样路径、CAChameleonLayer 的桌面色调绑定、最终菜单遮罩，以及其他桌面表面的专用光学配方。持续目标保持进行中。
- Windows Release x64 应用构建通过，日志为 `windows-menu-background-composition-build.log`。本次验证范围、未完成项、源文件与原生证据哈希记录在 `windows-menu-background-composition-verification.json`。


## 控制中心后续接入

本轮已进一步核对 ControlCenterRecipe 的 mac 修饰、Spec 字段偏移和 spring 参数，并接入独立控制中心材质分支、合法尺寸族及原生图标模板。上表中“控制中心仍共用菜单材质”的描述为此前状态；当前参数、代码映射、未完成阶段和无截图验证结果见 [控制中心原生细节核对](控制中心原生细节核对.md)。


原生 SDF 边缘和独立高光层已有进一步静态追踪及离屏属性取证，详见 [控制中心光学与连接续修](控制中心光学与连接续修.md)。本次没有新的屏幕捕获。

## 控制中心分层滤波续修

继续依据已归档 QuartzCore AIR 移植 13 点降采样、分段模糊层级选择和预乘色还原；来源哈希、数值检查及交付结果见 [控制中心分层玻璃材质](控制中心分层玻璃材质.md)。本轮不采集屏幕。

## 控制中心合成与无障碍

新增 18 个基础状态与 6 个着色状态的离屏原生属性探针，核对独立高光／identity 内容层和无障碍修饰器。只替换辅助进程中的 getter，不改持久设置；详见 [控制中心合成与无障碍补齐](控制中心合成与无障碍补齐.md)。


### 通知中心侧栏、动作与玻璃状态（26B131）

本轮以实体机上的 ARM64e Mach-O、Swift 反射段、文件中的常量和指令为依据。LLDB 仅加载目标文件并读取文件地址。

| 对象 | 静态证据 | 当前实现 |
| --- | --- | --- |
| 小组件网格与拖动 | `WidgetsGridView` 描述符 `0x10030b540` 包含 `widgetViewModels` 与 `_dragState`。`WidgetViewPlacement` 描述符 `0x10030db90` 保存 `frame` 与 `scale`。`0x1000a855c` 将 16.0 点传给 `0x1000a856c` 的 `LazyVGrid` 构造器。 | 紧凑卡片每行两个，宽和大卡片占两列，编辑入口随内容滚动。拖动更新侧栏顺序与持久化设置，沿用本项目的小组件实例。 |
| 面板与动作按钮 | `0x100004454` 是按显示器切换入口，Dock 的关闭入口 `0x1001759dc` 调用 `0x100175964`。小组件添加页独立调用 AppKit 的 SwiftUI 动画桥接。`NotificationsListGroupHeaderView` 持有 `_clearAll`，动作按钮样式有 `mouseInside` 字段，列表控制状态包括 `_lastItemShowingHoverButtons`。 | 面板从右侧滑入并淡入，关闭时反向，进行中可反转。删除按钮随悬停淡变。清除时取消已删除项的命中，玻璃与内容一起退场，小组件随后上移。 |
| 面板动效的数值 | `0x1002cda80`、`0x1002cdaa0`、`0x1002ce450` 分别保存 0.10、0.15、0.35 秒，均被 `easeInOut(duration:)` 调用链引用。`0x1000a8f18` 调用 `AnyTransition.opacity`。这些常量与每个按钮、清除方式和 AppKit 窗口动画的完整绑定尚未确认。 | 当前入退场、按钮和清除时长是独立的可调主题参数。 |
| 通知玻璃 | `0x10011a4f8` 取得 `_Glass.notificationCenter`，`0x10011a504` 以 `isObscured` 调用 `forceSubdued`。`0x10005f994` 是强制 subdued 的另一处调用。DesignLibrary 以 `0x40` 标记通知中心变体。 | 通知专用 shader 为堆叠后的玻璃单独插值饱和度和描边强度，形状继续使用 20 点连续圆角。私有合成器最终滤镜的系数仍待解析。 |

本轮静态输出位于 `artifacts/macos-static/26B131/executables/`，文件名以 `NotificationCenter-sidebar-` 开头。空通知时移除通知标题、清除按钮和通知占位的行为按本次需求实现。

#### 侧栏调用归属复核

- 网格列构造在 `0x1000f2f58` 和 `0x1000f2fa4` 调用 `GridItem.init`；第一个列项使用 16 点间距，尺寸参数来自 `0x1002d5430` 的 (164, 344)，第二个列项的尺寸参数为 (0, 164)。与 `WidgetsGridView` 的 16 点行间距一起，Windows 在首选面板宽度下排出 164 点单列和 344 点跨列卡片。376 点是 Windows 面板用 344 点内容加两个 16 点内边距得到的尺寸，窗口外框宽度仍待从原生窗口路径核对。窄屏沿用可用区域约束。
- `0x1000a8f10–0x1000a8f28` 构造小组件网格的非对称过渡，插入使用 identity，移除使用 opacity。`0x100130b38` 等多处提交类型 3，枚举分支将其解析为 `addRemoveNotification`。这证明通知增删走队列事务。Windows 删除按钮在命中区移除后仍继续绘制退场帧，控件和卡片可一起淡出。
- `0x100070010` 的 150 毫秒动画在组标题动作检测到确认绑定后运行，动画闭包将该绑定重置为 false。100 毫秒的 `0x1000dca7c`、`0x1000e68a4`、`0x1000e6a84`、`0x10021c71c` 分属添加页、引导横幅和小组件预览。SwiftUICore 的 `0x19111e8fc` 证实 `easeInOut` 控制点为 (0.42, 0) 和 (0.58, 1)。这些绑定仍不足以确定侧栏或普通删除按钮的实际持续时间，现有可调主题参数继续用于 Windows 动画。
- SwiftUICore `_Glass.notificationCenter` 构造 `0x8000000000000050`，`forceSubdued` 在两组选项位掩码之间转移 `0x20`。DesignLibrary 的通知中心配置入口 `0x195e5b50c` 使用 `0x40`，并存在独立的 `NotificationCenterRecipe`，描述符位于 `0x195fc0d0c`，协议见证表位于 `0x1eec7a608`。还需解析它的渲染配方如何展开为亮暗模式、遮挡状态的滤镜和着色参数。Windows 现有光学配方仍为近似实现。
- 上述复核只读取本地归档的 Mach-O 和 dyld cache 原始字节。指令片段、常量及哈希见 `artifacts/macos-static/26B131/executables/NotificationCenter-sidebar-state-trace.txt`。

## Dock、台前调度与关于本机补采（2026-12-02）

- 在 macOS 27.2.1（26B131）用只读 CLI 核对原生二进制。Dock 的 `_handleResizeDockEvent:type:` 是拖动分隔线调整大小的入口。Windows 按 Dock 朝向计算拖动方向，用现有大小设置即时重排磁贴与玻璃台面。
- WindowManager 的 `WindowSetModel` 提供 `createUserWindowSet`、`addWindowToUserWindowSet` 和 `removeWindowFromUserWindowSet`。侧栏存在 `PileAppIconLayout`、`PileWindowLayout`，以及 AutoHide 和 StripPeek 过渡。Windows 按最近激活时间生成窗口组，用 DWM 缩略图呈现堆叠，通过侧栏拖动或菜单编组，并在边缘唤出侧栏。隐藏与恢复使用 Windows 窗口状态。原生组件的过渡时钟与材质参数尚未取得。
- 系统信息二进制中的 `SPAboutViewController` 提供 `showAboutThisMac`、`showSystemReport:` 和 `speakSerialNumber:`。Windows 的“关于本机”保留设备信息布局，窗口背景和按钮的 AppKit 参数见下方复核，可点击复制序列号，并通过 Windows 设置及系统信息打开对应入口。

### 侧栏默认值、Dock 调整大小和关于本机视图约束

- 通过隔离的 CLI 进程读取 WindowManager 框架的偏好结构。侧栏边距为 16 点，堆叠间距为 30 点，圆角半径为 8 点，布局使用 4 至 6 行，每组预览最多 3 个窗口。覆盖自动隐藏默认开启。相关调用在 `0x1002dfc00` 和 `0x1002dfc14` 依次读取覆盖策略及阈值 30，`0x1002e0944` 读取 150 ms 延迟，`0x1002ed844` 读取隐藏状态露出的宽度 0。Windows 侧栏滚入和滚出时同步移动玻璃、预览、图标和命中区，覆盖按当前窗口组跨入侧栏的宽度计算。原版手势退出的 4 秒计时、75 度透视和前景混合参数仍需单独接入。
- Dock 在 `0x100083374` 至 `0x100083390` 将分隔线拖动限制在 16 至 128 点并向下取整。在 `0x1000833a0` 检查修饰键掩码的第 19 位，按 Option 拖动时将尺寸向下取为 16 的倍数。Windows 使用相同尺寸范围并映射至 Alt。
- `SPAboutViewController.loadView` 在 `0x10000f61c` 构建 192×192 点设备图，绘制闭包 `0x10000fd10` 读取 `NSImageNameComputer`。根栈宽为 280 点乘以 AppKit 本地化宽度因子，外层栈上下内边距为 30 点。Windows 使用同一归档图标的 512×512 版本，保留其透明留白。在 `0x100007624` 启用背景拖动，`0x1000076a8` 每次显示时居中，`0x100010da8` 点击系统行后显示版本构建信息。Windows 已接入背景拖动、重新定位和本机系统版本显示。

### Dock 图标、侧栏交互缩放和关于本机版本行

- Finder、启动台和系统设置图标通过 `NSWorkspace.iconForFile:` 从 26B131 导出。CoreTypes 提供废纸篓空满两种图标。Dock 使用原始 512 像素资源和透明边距，从后台读取 Windows 回收站状态。图标资源的原始 SHA-256 记录在 `artifacts/dock-stage-about-20261202/native-dock-icons/manifest.json`。
- WindowManager 在 `0x1002bc7f4` 和 `0x1002bc834` 读取悬停和按下缩放距离，分别计算 `(宽度 + 16) / 宽度` 和 `(宽度 - 16) / 宽度`。Windows 以当前动画帧为起点切换状态，同步更新 DWM 缩略图、图标、玻璃和命中区域，按下期间保留覆盖原磁贴的点击范围。悬停和按压共用原生缩放弹簧，参数见下方复核。
- `SPAboutViewController` 在 `0x10000f800`、`0x10000f868`、`0x10000f8f4` 及 `0x10000f92c` 使用 2 点明细行间距、1 点法律信息行距、20 点区段间距和按钮后的 14 点间距。在 `0x10001117c` 将系统版本与构建号一起传给格式化函数。Windows 采用这些布局间距，点击系统行后保留系统名称并补充构建号。

### 台前调度缩略图高度与窗口拆组

- 在 26B131 的独立 CLI 进程调用 WindowManager 的偏好 getter。侧栏磁贴高度上限为 160 点，绝对下限为 20 点，首选下限为 96 点。原生窗口侧栏在 0x1002c161c、0x1002c162c 和 0x1002c1640 分别读取三项。Windows 以 160 点限制磁贴高度，在可用高度不足时收窄行间距以尽量保留 20 点磁贴，并按可用高度缩小预览内边距。首选下限的具体分支、侧栏整体宽高和显示器布局仍待核对。
- Windows 将从同应用默认分组或手动分组拖回侧栏的窗口保留为单窗口组，使其不会立即与原组重新合并。在拆出当前活动窗口时选择剩余的可见窗口，并沿用窗口模型记录的最小化状态。

### 台前调度行数与预览缩放

- Swift 字段描述符 0x10055c558 对应 StageManagerRowCountComponent.InputModel，包含显示器区域、侧栏可用区域、最小和最大行数、磁贴高度和行距。0x1002c5f18–0x1002c5f94 从可用高度扣一个行距，以「最大磁贴高加行距」为除数取整，然后将行数限制在 4 至 6。行高由该可用高度除以行数再扣行距，0x1002c5fac 用行高除以显示器高度得到比例。0x1002da838 取 96 点作为原生行高下限。Windows 对空间不足的工作区缩小磁贴与行距，使行仍留在窗口内。
- 底部 Dock 在 0x100297054 将侧栏可用高度减 120 点。Windows 用工作区坐标计算该高度。横向 Dock 对侧栏位置的影响仍待核对。
- 窗口预览输入模型 0x10055c3d8 包含 preferredScaleFactor 和 preferredMinimumItemHeight。0x1002c2360–0x1002c2390 按窗口高度乘比例、应用 96 至 160 点限值，再按宽度收缩。Windows 将同一布局用于预览边缘与实时 DWM 分片，仍按现有侧栏窗口的宽度限制预览。
- Swift 名义类型描述符 0x10052783c 将 0x1002fc270 所在路径归入 StageManagerStripStageStandardTransitionInternalModifier。0x1001343d8 读取 0.38 秒弹簧响应，0x100134778 传入阻尼比 1，0x100073a30–0x100073a54 以 2π 除以响应构造弹簧。0x1002fc2b0–0x1002fc2c8 取弹簧收敛时长的 0.2 倍用于该次切换的命中阻挡时序。自动隐藏属于描述符 0x10052168c 的另一路径，这组窗口切换的命中阻挡时序与侧栏显隐独立。

### 台前调度的显示器透视距离

- StageManagerPilePerspectiveDistanceComponent.InputModel 在 0x1005269ec 描述 screenResolution 和可选的 overridePerspectiveDistance。0x1002da8cc–0x1002da8e8 仅在覆盖开关有效时读取 −1750 的偏好值。默认计算在 0x1002c1da0 取显示器宽高乘积，并在 0x1002c1eb8–0x1002c1ecc 插值。
- 0x1005b2a28 的表包含 1440×900 对应 −1475、1592×982 对应 −1550、1728×1117 对应 −1750、2560×1440 对应 −3000。0x1002c1e80 和 0x1002c1e60 分别处理两端的截断。Windows 使用当前侧栏显示器的逻辑尺寸计算同一数值，并将该值用于窗口轮廓和实时 DWM 分片的投影。Windows 继续通过矩形分片近似原生投影。
- StageManagerPileClickCycleSessionComponent 的输入包含当前窗口集 ID、容器分组和进程窗口列表，输出为下一窗口集 ID。0x1002b3c14 读取 1.25 秒会话超时。会话触发的点击类别与窗口集过滤顺序仍待核对。
- Swift 描述符 0x1005275b4 将侧栏对齐值 0、1 对应到 left、right。0x1002da6e8–0x1002da714 读取显示器的 Dock 朝向。朝向 1 为左侧 Dock（0x100297070 将可用区域的左边界右移 120 点），该分支将侧栏对齐值设为 1。右侧 Dock 设为 0。底部或无 Dock 时沿用输入的对齐值。0x1002db32c–0x1002db338 写入最大侧栏范围的输入，0x1002dc724–0x1002dc730 写入实际侧栏布局的输入。Windows 已接入该分支，侧栏从对应边缘唤出，并同步翻转窗口堆叠方向、投影、图标位置和双向拖放判定。底部或禁用 Dock 时使用左侧默认值。

### 台前调度的选中窗口展开

- 用 26B131 真机的 QuartzCore 从质量 1、响应 0.38 秒、阻尼比 1 计算 CASpringAnimation，并读取 settlingDuration 为 0.6 秒。Windows 按临界阻尼的解析曲线在 600 毫秒内将实时 DWM 预览从侧栏展开到窗口最近的正常边界，到达后交给真实窗口。
- 该路径适用于台前调度自己最小化的窗口。更晚的窗口激活或退出台前调度会取消等待中的展开。原生退场窗口的并行动画和切换中的命中阻挡仍待接入。
- Windows 的展开动画直接接收侧栏已提交的 DWM 分片。首帧沿用各分片的可见区域和源裁切，随后随弹簧插值到完整窗口的平行分片。侧栏边界暂时裁掉的分片从边缘展开，原生连续投影仍由矩形分片近似。
- 真实窗口恢复后，Windows 的台前调度移动预览等到窗口可见、DWM 未标记为 cloaked 且屏幕内边界连续两次一致后才撤掉。成功切换到其他窗口时会撤销旧窗口尚未结束的交接。此检查使用 Windows 的呈现状态和边界，未直接采样系统恢复动画。
- 选中窗口组完成展开后，Windows 会预先计算旧组在侧栏的新行和堆叠位置，对旧组中具有可见侧栏落点的窗口播放 600 毫秒的弹簧收缩。收缩沿用侧栏的 DWM 分片投影和圆角裁切，由窗口模型统一记录最小化归属。固定缩略图在移动预览结束前保持隐藏，结束后在下一次 16 毫秒检查时接管。再次激活或恢复该窗口会立即撤掉旧收缩预览。两组动画目前在真实窗口交接处衔接，尚未按原版同时起步。

### 台前调度侧栏与「关于本机」窗口复核（2026-12-04）

- WindowManager 在 `0x1002c5f30` 使用 `frinta` 计算 4 至 6 行的侧栏容量。其偏好结构启用每个投影窗口的阴影及源置顶混合。Windows 在投影预览轮廓上画阴影，使用 DWM 缩略图接续已验证的透视和窗口切换。阴影和混合仍由 Windows 合成器近似。
- System Information 的 `SPApp.showSystemInfoWindow:` 在 `0x100007608` 用 `windowWithContentViewController:` 创建窗口。随后设置 `0x8003` 样式、透明标题栏、背景拖动、显示和居中。该构造及 `SPAboutViewController.loadView` 未设置自定义玻璃材质或窗口动画，窗口使用 AppKit 的默认表现。在真机独立进程构造同样窗口并读取属性，得到 `isOpaque=true`、`hasShadow=true`、`animationBehavior=0`，Aqua 和 Dark Aqua 的默认背景分别为 sRGB `#ffffff`、`#1e1e1e`。
- 真机工作区为 1710×1012 点，上边缘为 39 点。小窗稳态为 (715,167) 280×503 点，窗口层级 0、不透明度 1。WindowServer 在可见后的约 196 ms 内报告 276×495、276×497、278×499、278×501、280×503、280×505、280×503。Windows 使用这些尺寸采样实现开窗，并用工作区 3/8 高度按中心定位。该定位来自本次实测，其他参考显示器的 AppKit 定位还待核对。采样仅使用几何和辅助功能元数据。
- 按 `showSystemInfoWindow:` 的样式调用在真机建立隔离 AppKit 小窗。从 `standardWindowButton:` 读取三个按钮的本地框，关闭、最小化、缩放分别是 `(9,9,14,14)`、`(32,9,14,14)`、`(55,9,14,14)` 点。标题栏高 32 点，后两项禁用。背景子视图是 `NSVisualEffectView` 的 `contentBackground`（18），在窗口内部混合（1），外层窗口报告不透明。Windows 使用上述控制几何、单独的关闭命中框、失焦颜色和不透明内容底色。AppKit 控件及窗口边缘的实际颜色与 Windows 最终合成仍未逐像素核对。

预览的系统圆角写入经过 `0x1002bc8ac`，该路径后续读取阴影密度乘数（`0x1002bc904`）。窗口从侧栏到台前的标准过渡在 `0x1002fc270–0x1002fc2b4` 用默认播放速度乘以弹簧稳定时长。该弹簧来自 `0x1001343cc`，响应 0.38 秒、阻尼比 1，稳定时长由 QuartzCore 计算。Windows 预览用已有 QuartzCore 连续圆角等值线计算阴影轮廓和 DWM 切片裁切高度，圆角分别占用窄切片。窗口交接过程中由过渡层绘制出入窗口，侧栏暂停绘制同一窗口的底色和阴影。

WindowManager 在 `0x1002ed824–0x1002ed84c` 用屏幕左边界减去侧栏布局框的右边界，再加上隐藏预留宽度。默认预留宽度为 0。交互进度分支在 `0x1002ed7ec–0x1002ed7f8` 用剩余进度乘以边界距离。Windows 据此按磁贴的屏幕内侧边界计算进出距离，对右侧布局镜像处理，并计入当前悬停放大和未缩小的命中区。侧栏移动由磁贴边界决定，容器留白不计入行程。

`0x1002e0944` 读取的 0.15 秒经由输入模型的 `prolongedMouseEdgeEnterDelayInterval` 传入 `MouseEdgeEnterDetectComponent`（`0x1001be5b4–0x1001be5cc`）。收到鼠标进入事件后，`0x10038abd8–0x10038abec` 创建停留计时器。鼠标移出时更新检测状态并注销尚未到期的计时器（`0x10038ac6c–0x10038ad54`）。4 秒的 `stripRevealAutoHideDelay` 由侧栏手势结束路径 `0x1001c0878–0x1001c08c0` 启动，与鼠标停靠屏幕边缘的路径分开。

Windows 的鼠标唤出等待 150 毫秒，并在鼠标移出侧栏的边缘区域后开始收起。拖动或打开侧栏菜单时保持可见。WindowManager 在 `0x10038aff0–0x10038b03c` 检查相邻显示器边界。`0x10038b128–0x10038b13c` 和 `0x10038b194–0x10038b1b0` 在外侧边缘使用 1 点命中区，接缝使用 7 点，其中目标屏内 5 点、相邻屏内 2 点。Windows 按指针所在高度判断两个屏幕是否相接，再用这两种宽度唤出。指针仍由 Windows 定时采样。

侧栏滑动的横向位移在 `0x1002ee48c–0x1002ee490` 加入目标位置。`0x1002ee520–0x1002ee544` 保留预览的动画模式并写入新位置。`0x1000eafd4–0x1000eb024` 将位置交给预览的视觉属性，`0x1000eb7c0–0x1000eb874` 为位置字段传入响应 0.38 秒、阻尼比 1 的默认弹簧。缩略图普通布局将位置及尺寸模式设为 1（`0x1002bc694–0x1002bc6c8`），位置动画在 `0x1000e949c–0x1000e94b4` 使用默认弹簧。真机的独立 QuartzCore 数值探针在 60、120、240、300 毫秒返回进度 0.261328、0.589691、0.906074、0.958217，稳定时长 600 毫秒。Windows 用这组参数驱动侧栏位移，换向时沿用当前速度，在 600 毫秒收敛点固定到目标位置。数值由隔离进程验证，未采集原生侧栏运行帧。

悬停和按压在 `0x1002bc820–0x1002bc86c` 把缩放动画模式 1 写入缩略图视觉属性。`0x1000eba1c–0x1000eba64` 为同一缩放字段提供默认弹簧，`0x1000e925c–0x1000e9270` 在模式等于 1 时使用该默认值。弹簧响应为 0.38 秒，阻尼比为 1。真机 QuartzCore 以质量 1、刚度 (2π/0.38)²、阻尼 2×(2π/0.38) 返回 0.600 秒稳定时长。Windows 以此更新悬停、按压和移出状态的缩放，同时将中途换向时的当前位置与速度作为下一段动画的初始值。

隔离进程从同一真机的 WindowManager 框架读到侧栏窗口阴影密度乘数为 1。窗口阴影开启，缩略时仅内沿半径启用缩放。Windows 分片预览的阴影仍使用描边近似。壁纸手势经过 `0x1002ca5f8`，速度的绝对值超过 5 时将 0.38 秒响应乘以 0.6，得到 0.228 秒，阻尼比保持为 1。该分支与鼠标靠屏幕边缘时的显隐动画独立。

「关于本机」复采的最早可见窗口为 274×493，在约 207 ms 内稳定为 280×503，期间最高为 280×505。点击关闭后，WindowServer 在 24 ms 内移除窗口，期间没有采到尺寸或透明度变化。控制器的 `cancelOperation:` 调用 `performClose:`。Windows 关闭时同步撤掉旁侧 DWM 阴影，窗口与阴影在拖动及开场缩放时同步。Windows 阴影由 DWM 生成，其模糊范围与密度基于 Windows 系统阴影。

## 2026-12-02 菜单玻璃、面板高光与 Dock 展开状态

使用 lanuse CLI 在 macOS 27.2.1（arm64，26B131）上读 Mach-O 和 AppKit/Core Animation 元数据。现场使用辅助功能树和 WindowServer 的窗口位置、尺寸、图层编号及可见状态。未采集屏幕图像或视频。

| 部位 | 原生证据 | Windows 对应 |
| --- | --- | --- |
| AppKit 弹出菜单 | 活跃的辅助窗口为 _NSGlassEffectWindow，使用 regular 的 menu 子变体，连续圆角 12 点，背景纹理倍率 0.5，模糊半径 5 点，填充模糊半径 8 点。浅色和深色都有 1 点独立白色 key/fill 层。现有材质 24/5 的 30 点高斯滤镜属于兼容背景。 | 在共享菜单渲染器中使用活跃玻璃配方。通过短边计算两路折射、分段模糊、边缘扩散、颜色与边缘高光。桌面采样扩展至弹窗轮廓外，字和选中行独立绘制。 |
| 访达菜单 | 文件菜单可访问框为 244 × 629 点，左边比菜单栏按钮提前 5 点，顶部距离栏下边 1 点。辅助玻璃窗四边各扩 75 点。AppKit 弹出菜单行高 24 点、分隔行 11 点、上下留白 5 点。菜单字体为 13 点 Apple 系统字体，有图标列时文字从第 28 点开始。 | 应用相同行高、分隔行、字体大小和锚点。用项目字体与正常字距绘字。两平台字形、抗锯齿及阴影裁切仍有差异。 |
| 控制中心 | 0x1000d9ffc、0x1000da028 传入 response 0.5、damping 1、blendDuration 0。0x1001da2f8 有 510 ms 贝塞尔参数 (0.2, 0.23, 0.2, 0.95)。从菜单项关闭面板后，331 ms 时其可见 WindowServer 记录消失。 | 子页保留 0.5 秒临界阻尼响应。窗口淡入借用 510 ms 曲线，淡出使用 330 ms 的 ease-in-out。这是 Windows 窗口透明度的映射，真机的逐帧图层曲线未测得。 |
| 控制中心、通知卡片与聚焦 | 相关配方可分辨玻璃背景的 DarkSpecular 和独立 SDF 高光。变体 9、通知 medium 和离屏常规玻璃的独立白色层在采样状态下 alpha 为 0。活跃 AppKit 菜单的独立层 alpha 为 1。 | 将 DarkSpecular 合成放回覆盖率之外的边缘，并在现有透镜上复用 AppKit 的双向 SDF 高光几何。按界面降低白色强度，堆叠后排通知进一步减弱。Windows 加入的白光强度属于外观调整。 |
| Dock 文件夹图标 | 0x10001a538 按显示倍率加载 s-pile 系列图像，0x10001a554 调用 _setTileImage:。0x100020f78 清除展开标志，0x1000210f8 恢复堆栈预览。资源按底部、左侧、右侧和亮暗外观分流。 | 网格和扇状预览显示后使用对应的六套原始图像，收起恢复原预览。Finder、启动台、设置原始 PNG 直接裁切到 432 × 432。Dock 标签随文本宽度扩展，超过可用宽度后换行显示全文。 |

AppKit 菜单短边 34、58、82、106、130、154、178、202、250 点均作了核对。较小菜单没有面内模糊比例，比例从 64 点开始变化并在 160 点封顶于 0.8。深色亮度上限随该比例由 0.6 降到 0.45。Windows 复用了项目已有的 13 点多级背景滤波。边缘扩散、DWM 背景取样、色彩管理和最终合成属于平台映射，当前没有逐像素一致的验证结论。

## 2026-12-03 右键菜单与台前调度复查

- 真机为 macOS 27.2.1（26B131）。AppKit 以 NSFont.menuFont 和 NSMenu.size 返回系统菜单字体 13 点、24 点行高、上下各 5 点、分隔行 11 点。对三种文本宽度测量，默认菜单宽度为文字宽度加 32 点，勾选列另加 14 点，子菜单列另加 31 点。键盘打开父子菜单时，WindowServer 的两个玻璃辅助窗分别为 337×232@(145,552) 和 313×208@(327,576)，各自比内容框四边多 75 点。内容框水平重叠 5 点，子菜单首行对齐父项。Windows 用同一布局样式服务所有共享菜单，阴影沿用 AppKit 玻璃配方。
- 真机 WindowManager 二进制 SHA-256 为 35f57fc7fb20241747fba5271aec0bccc2fd3ea981a418ce3596d63cec40418b。符号包含独立的 Space、Strip、Pile、UserWindowSetRegistry、MiniaturizedWindows、DesktopMode 和窗口拖动组件，分别处理各空间的侧栏、显式窗口组、最小化和显示桌面。Windows 据此按显示器分组，保留之前核对的 1.25 秒循环会话，支持连续点按同一应用切换窗口，以及壁纸显示桌面后返回当前组。
- 真机 CLI 读取了组件和偏好元数据，并使用临时 AppKit 菜单读取窗口几何。此次采集未使用截图或录屏。

### 台前调度的空间与壁纸切换

- 复查 26B131 真机的 WindowManager 导出。布局状态按 Space ID 保存启用状态和侧栏。侧栏保存方向、边框、最大显示行数和缩略图组，组保存自己的几何和应用图标框。WindowManager 主程序还包含壁纸切换、台前窗口拖动、侧栏拖动和跨显示器拖动状态。静态导出和连接时的显示器清单见 `artifacts/finder-spaces-20261203/native-stage-spaces.txt`。
- Windows 侧栏的壁纸切换和窗口切换复用布局及缩略图过渡。各显示器的状态独立维护。移动到另一显示器后已经被目标侧栏接收的窗口会在目标显示器恢复。真机当前接有一块显示器，跨显示器交互仍缺双屏实测。

## 2026-12-03 菜单字体与工作区补测

- AppKit 的 13 点菜单字体中，拉丁文字使用 .SFNS-Regular，光学尺寸为 17。简体中文回退到 .PingFangUITextSC-Regular，字重为 400。CoreText 给出的 “Open With” 宽 64.111 点，“显示简介”宽 51.595 点。Windows 菜单使用上述两个字体实例，中文资产覆盖 GB2312 和项目常用字形。较少见的字符继续由宿主字体回退。
- Windows 在虚拟桌面和显示器两级分别保存台前调度状态。当前桌面识别使用 Explorer 的只读桌面标识，窗口归属通过 IVirtualDesktopManager 核对。切换时结束旧桌面的窗口过渡，并恢复返回桌面之前的窗口组和壁纸显示状态。
- Windows 11 实际切换到新建的虚拟桌面再返回，验证了桌面变更识别；独立窗口模型回归覆盖各虚拟桌面的分组和位置恢复。
- Release 集中回归在 100% 缩放下通过 76 项，在 125% 缩放下通过 24 项。物理多屏联动和逐像素材质一致性尚未验证。

## 2026-12-03 玻璃高光与 Dock 背景刷新

- 对照 26B131 QuartzCore AIR 的 `sdf_key_fill_highlight` 和 `sdf_diffuse_kf_highlight`。两束光各自按轮廓距离、像素覆盖率、法线投影和强度求权重，随后叠加预乘色。Windows 将 Dock 与 AppKit 菜单接入同一 SDF 求值函数。轮廓宽度按原生像素空间计算，继续使用各自配方的扩散角和无障碍透明度。
- 控制中心 variant 9 和通知 medium 的离屏参数中，独立白色层为透明。Windows 移除了这些表面额外叠加的白边，并保留底材的 DarkSpecular。聚焦采用自身的 DarkSpecular，桌面小组件及通用玻璃的高光改用中性色。通用玻璃的颜色与材质取值仍有平台近似。
- Dock 以台面范围加滤镜边距采集下层窗口。新帧通知继续参与刷新，显示器节奏的采样补足静置时的更新。用下层窗口变色测试验证 Dock 缓存随内容变化，无需移动鼠标。此次核对使用已有静态产物与数值测试，未使用 CLI 截图或录屏。

### 控制中心、通知、聚焦和菜单的边缘合成复核

- `native-active-highlight-effects.json`、`swiftui-notification-medium-56.json` 和 `native-spotlight-shape-set-foreground.jsonl` 分别记录了控制中心、通知和聚焦的可见 DarkSpecular 参数。三者的 colorBias 分别为 −0.3、−0.25 和 −0.1875。独立白色层的透明度无法代表完整的边缘效果，玻璃背景还同时受位移采样、亮度曲线和抗锯齿覆盖率影响。
- `glass_background_sdf_all_lpf` 的 SSA 434–494 先对内侧折射应用两点模糊填充，SSA 500–557 再混合外侧折射。Windows 按此顺序处理菜单、聚焦和通知卡片，填充采样按 LOD 与四分之一纹素偏移。菜单的边缘扩散将位移和透明度分开求值，并保留独立的白色 key/fill。原有菜单深度到扩散参数的拟合仍是近似。
- 通知 medium 的标准轮廓还包含位移 8 点、半径 5 点、宽 4 点、透明度 0.06 的蒙版环影。Windows 在轮廓覆盖率内合成环影，再应用 DarkSpecular。用户色调仅作用于玻璃面，暗侧镜面与独立白色层在其后合成。
