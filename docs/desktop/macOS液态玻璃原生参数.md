# macOS 26B131 液态玻璃材质参数

参考机运行 26B131（arm64e）。数据来自系统 Mach-O、QuartzCore Metal AIR、原生材质 provider 和 CALayer/CAFilter 字段。新采集包括真实 AppKit 弹出菜单、DesignLibrary 控制中心 provider、SwiftUI 控制中心角色和 Spotlight 形状集合。附件仅用于确认调查对象，整个采集过程没有截图或录屏。

参数表使用原生滤镜输入。几何长度按逻辑点记录，背景倍率指 CABackdropLayer.scale，光照方向和范围以度表示，滤镜存储为弧度。实际纹素半径还要经过 QuartzCore 的采样空间换算。

## AppKit 弹出菜单

在参考机上用 NSMenu 打开 12 个弹出菜单。窗口管理器为每个菜单创建 _NSGlassEffectWindow，辅助窗每边多 75 点。它内部的玻璃图层精确匹配内容矩形，连续圆角 12 点，背景倍率 0.5，主模糊 5 点，填充模糊 8 点。浅色填充取亮、深色填充取暗，权重均为 0.675。以下深度以内容矩形短边 D 为准。

| D | 内折射 高度 / 位移 | 外折射 高度 / 位移 | BlurOpacity0 | 边缘渗色权重 浅 / 深 | 独立高光扩散角 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 34 | 8.5 / −17 | 16 / 16 | 0 | 0 / 0 | 80° |
| 82 | 20 / −41 | 16.4 / 20.5 | 0.15 | 0.09375 / 0.15 | 80° |
| 130 | 20 / −60 | 26 / 32.5 | 0.55 | 0.34375 / 0.55 | 83.541667° |
| 178 | 20 / −60 | 35.6 / 44.5 | 0.8 | 0.5 / 0.8 | 88.541667° |
| 226 | 20 / −60 | 45.2 / 56.5 | 0.8 | 0.5 / 0.8 | 90° |
| 260 | 20 / −60 | 52 / 65 | 0.8 | 0.5 / 0.8 | 90° |

以下表达式对照了上述 12 次真机采样。断点之间的未采样尺寸由表达式插值。

- 内折射高度 min(20, D/4)，位移 −min(60, D/2)。外折射高度 max(16, D/5)，位移 max(16, D/4)。外侧混合区间 [−1, 0]，最大权重 0.60。
- 设 b = clamp((D − 64)/120, 0, 0.8)。模糊距离是 (−D/2, −1, 0, 0)，四档权重是 (b, b/2, 0.5, 1)。
- 边缘渗色高度和位移是 0.35D。渗色启用时采样半径也是 0.35D。滤镜距离阈值为 (1, 0)。浅色渗色颜色矩阵的黑点、白点、饱和度为 (0.9, 1, 1.2)，启用暗化混合，权重 0.625b。深色为 (0.125, 0.5, 1)，权重 b。
- 玻璃面的黑点、白点、饱和度分别为浅色 (0.4, 1.03, 1.2) 和深色 (0.125, 1.125, 1.3)。浅色 SDR 亮度上限 0.94，深色样本与 max(0.45, 0.60 − 0.45b) 相符。
- 背景 DarkSpecular 高度 0.5、偏移 −0.5、角度 90°、amount 0.4、colorBias −0.25。浅色 spread 96°、spreadSDR 106°，深色两者均为 75°。
- 独立白色 key/fill 层的两束光方向 0°/180°，高度各 1，amount 各 0.5，曲率 0.75，颜色 RGBA (1,1,1,1)，图层 opacity 1。扩散角为 80° + 10° × clamp((D − 96)/96, 0, 1)。diffuseHeightScale 8、diffuseSpreadScale 0.65、diffuseAmountScale 0.15。
- 环影位移 (0,8)、半径 5、线宽 4、opacity 0.06，由轮廓遮罩。独立外阴影滤镜的半径 24、位移 (0,10)、opacity 浅/深 0.70/0.80，阴影填充自身 alpha 0.30。图层外扩、滤镜半径和最终阴影 alpha 各自记录。

窗口几何、完整背景输入及独立层参数见 [运行中的原生菜单采集](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-appkit-popup-layer-audit.json) 和 [采集源代码](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-appkit-popup-layer-audit.swift)。

## 控制中心

ControlCenter Mach-O 在 0x10027ef00 和 0x1004ad02c 调用 SwiftUI 的控制中心 getter。SwiftUICore 入口 0x190e86c08 写入角色值 0x8000000000000048。DesignLibrary 的 ControlCenterRecipe 在 0x195f0b388 按 idiom 分派，mac 分支进入 0x195f0ad5c。ControlCenter 的其他视图还有单独的 slider 和 regular/menu 子变体入口。

同一构建的两个原生探针给出不同的合成分支。

| 字段 | 显式使用 .mac 的 DesignLibrary provider | 通过 SwiftUI 控制中心 getter 提交的普通宿主 |
| --- | --- | --- |
| 内折射 | 高度 min(25, 0.225D)，位移 max(−80, −2D) | 56 点时 12.6 / −80，130 点时 25 / −80 |
| 外折射 | 高度 0.0357L，位移 0.0714L，权重 0.1525 | 高度 0，位移 0，权重仍为 0.1525 |
| 背景倍率 | 0.5 | 0.5 |
| 模糊 | 半径 4，距离 (−100,−1,0,0)，权重 (1,0.1,0.5,1) | 56 点时半径 5.555556，130 点时 10，四档权重均为 1 |
| 表面黑点 / 白点 / 饱和度 | 两种外观均为 0.125 / 0.8 / 1.2 | 浅色 0.20 / 0.95 / 1，深色 0.05 / 0.80 / 1 |
| 独立 key/fill | 两束白光颜色 alpha 均为 1，高度 1、amount 0.5、曲率 0.75。D 为 56 / 130 / 260 时扩散角为 80° / 83.541667° / 90° | 采集到的图层 opacity 和颜色 alpha 均为 0 |

D 为当前轮廓短边，L 为最大面积形状的短边。provider 以 D=L 的 56、130、260 点取样，外折射分别读出 1.9992/3.9984、4.641/9.282、9.282/18.564。V1 静态分支的内折射系数为 0.3125 和 −2.5。两种探针的 DarkSpecular 均为高度 0.5、偏移 −0.5、90°方向、75°扩散、amount 0.4、colorBias −0.30。

显式 mac provider 的 18 组样本覆盖 56、130、260 点、浅深外观及三种辅助功能状态。背景倍率均为 0.5。增加对比度使两束白光 alpha 降至 0.55，浅色表面黑点、白点和饱和度为 (−0.1, 1, 0.8)，深色为 (0.1, 0.75, 0.8)。降低透明度时白光 alpha 为 1，模糊半径为 10，浅色表面三元组为 (−0.125, −0.11, 0.9)，深色为 (0.175, 0.1, 0.7)。[辅助功能原生采集](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-control-center-provider-accessibility.json)

在普通宿主内切换单块、GlassEffectContainer 组合与 SwiftUI appearsActive 标志，独立高光层始终透明。这批窗口的 AppKit 活动状态读回为 false。在相同宿主注入 DesignLibrary 的 .mac idiom 也没有改变提交值。显式 mac provider 在开启和关闭 adaptive 时均返回非透明白光。系统 ControlCenter 进程中每块磁贴实际选择的分支和活动状态仍需直接核对。

证据见 [ControlCenter 调用点](../../artifacts/macos-static/26B131/executables/ControlCenter-glass-callers.txt)、[DesignLibrary ARM64e](../../artifacts/control-center-native-v2/control-center-mac-recipe.txt)、[mac provider](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-control-center-provider.json)、[SwiftUI 图层](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-control-center-swiftui.json) 和 [appearsActive 对照](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-control-center-appears-active.json) 及 [SwiftUI idiom 对照](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-control-center-swiftui-idiom.json)。

## 通知中心

NotificationCenter 的 notificationCenter 角色使用 medium 档位。原生 SwiftUI 探针覆盖 20、48、56、96、112、128、160 点的短边。正常卡片背景倍率 0.25，半径 10，内折射高度 20、位移 −60，外折射高度／位移 0。外侧混合权重字段 0.60。subdued 状态的主模糊增至 20，混合权重为 0.42。两种状态的填充半径为 8，浅色取亮或深色取暗的权重均为 0.675。

- 常规浅色黑点／白点 0.20/0.95，白色填充 alpha 0.10。深色为 0.05/0.80，白色填充 alpha 0.05。subdued 浅色白点降至 0.88，深色黑点降至 0。
- DarkSpecular 高度 0.5、偏移 −0.5、方向 90°、amount 0.4、colorBias −0.25。浅色 spread 96° / SDR 106°，深色 75° / 75°。medium 探针的独立白光层 opacity 和颜色 alpha 均为 0。
- 背景蒙版环影的垂直位移 8、半径 5、线宽 4、opacity 0.06。降低透明度时关闭折射和环影，滤镜半径为 200，subdued 为 400。减少动态效果使内折射高度归零，位移字段仍为 −60。
- 未指定档位的角色探针在 56 点时读出模糊 5.555556、内折射高度 14、位移 −28。该组数值对应不同尺寸分支。

证据见 [medium 参数矩阵](../../artifacts/macos-static/26B131/centers-live-20261201/reference-summary.json)、[56 点图层](../../artifacts/macos-static/26B131/centers-live-20261201/swiftui-notification-medium-56.json) 和 [未指定档位对照](../../artifacts/macos-static/26B131/centers-live-20261201/notification-glass-resolved.json)。

## Dock 底板

Dock 的 ModernFloorLayer 走 Configuration.dock 并指定 medium。应用构造 Material.StatefulContext，使用 dock-bar 背景组。匹配调用参数的 .mac provider 样本在 depth 56、scale 2、diffusion 0.5 下，背景倍率 0.5，DesignLibrary 主模糊半径 3，实际 CAFilter 半径 1.5。内折射高度 13.28、位移 −29.88，外侧高度和位移 0，混合权重 0.20，区间 [−1, 0]。模糊距离为 (−83,−1,0,0)，权重 (1,0.5,0.5,1)。

- 正常浅色表面黑点／白点／饱和度 0.15/0.90/1.25，深色 0.05/0.92/1.25。提高对比度分别为 0.125/0.70/0.8 与 0.10/0.65/0.8。降低透明度时 CAFilter 模糊半径为 50，双路折射关闭。
- 在 2 倍率实例的 CAFilter 中，DarkSpecular 高度 0.5、偏移 −0.5、方向 90°、amount 0.4、colorBias −0.25，spread 120°、spreadSDR 75°。滤镜数值随设备像素长度换算。
- 独立双向白光为 0°/180°，高度 1、amount 0.5、曲率 0.75、spread 1.523526993 弧度，约 87.291667°，三个 diffuse 倍率分别为 8、0.65、0.15。普通样本颜色 alpha 1，提高对比度时为 0.75。底板的连续圆角按图标尺寸分档为 12、15、22、28、48 点。
- QuartzCore 的 GPU 均匀量构造路径在 0x18debcca4 将采样比例乘 1.6，0x18debd050 用该比例换算滤镜半径。背景纹理倍率、DesignLibrary 半径和 GPU 半径属于不同阶段。

证据见 [Dock 台面的调用与参数](Dock与聚焦逆向核对.md#dock-底板光学)、[CAFilter 记录](../../artifacts/macos-static/26B131/dock-search-layout-20261202/native-dock-filter-values.json) 和 [原生高光层记录](../../artifacts/macos-static/26B131/dock-search-layout-20261202/native-dock-rim.json)。

## 聚焦搜索

Spotlight 原生调用链构造 regular/large 玻璃，关闭自适应和外阴影，禁用交互状态，并以 SwiftUI _ShapeSet 提交搜索主体和附属形状。复用这一调用链的原生探针在浅／深色 56 和 500 点高处均读到背景倍率 0.5、主模糊 5、内折射高度 20、位移 −60、外侧折射 0、填充模糊 8。按主题分别以 0.675 做亮化或暗化。背景 DarkSpecular 高度 0.5、偏移 −0.5、方向 90°、扩散角 120°、amount 0.5、colorBias −0.1875。独立白光层存在，四个提交样本的图层 opacity 和颜色 alpha 均为 0。

- 表面黑点／白点／饱和度／SDR 最大亮度，浅色为 0.40/0.96/1.20/0.94，深色为 0.08/1.125/1.30/0.45。
- 内容折射启用时多一层 glassForeground。折射高度 16、位移 −16、偏移 −3.3。像差高度 6.6、位移 −5、方向 90°、偏移 0。开关内容折射时，glassBackground 的折射输入保持相同。

证据见 [聚焦的原生形状和参数](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/native-spotlight-shape-rim.json)、[内容折射开关对照](../../artifacts/spotlight-menu-continuation-20261201/native-spotlight-shape-set-foreground.jsonl) 和 [系统调用绑定](../../artifacts/spotlight-menu-continuation-20261201/native-shape-set-render-bindings.txt)。

## 立体边缘在 QuartzCore 中怎样生成

1. 有符号距离和局部法线来自同一轮廓。每条折射路径先算 t = clamp(轮廓内深度 / 折射高度, 0, 1)，再沿变换后的法线偏移 amount × (1 − sqrt(t × (2 − t)))。以 130 点菜单为例，内折射在边界位移 −60 点，深入 4 点时为 −24 点，深入 20 点时归零。因此贴边的实时背景会产生一条弯曲的取样带，亮暗与颜色随实际背景移动。
2. 原生 AIR 在两个偏移后的坐标分别求模糊层级。内侧样本先叠加两点模糊填充，再与外侧样本混合。启用边缘渗色时还用单独的位移、半径、颜色矩阵重采背景。处理器将菜单输入的渗色模糊半径先乘 0.5，再按与主模糊相同的采样空间倍率换算。设 d 为带符号距离，轮廓外为正，m = clamp(1 − d, 0, 1)，L 为折射混合后的颜色与 (0.2125, 0.7154, 0.0721) 的点积并裁到 [0, 1]。浅色权重为 opacity × m² × L⁴，深色权重为 opacity × m² × (1 − L)⁴。渗色在表面颜色矩阵之前合成。QuartzCore 的颜色矩阵先转到 YCbCr，在 Y 通道应用黑白点，围绕中性点调整 Cb/Cr 的饱和度，再转换回 RGB。
3. DarkSpecular 用两束相反方向的轮廓法线投影，以 cos(spread) 为阈值并乘两侧像素覆盖率。其权重进入颜色函数 C × (1 + colorBias × weight × (3 − 2C))。在相应路径上，AIR 会先取轮廓外的原坐标背景参与合成，再恢复预乘色。负 colorBias 会给亮侧旁边留下暗侧轮廓。
4. 独立白色 key/fill 通过另一套 SDF 着色器计算直射项和漫射项，再求预乘色之和。0.15 是漫射 amountScale 的原生字段。shader 中的漫射项还有自己的权重整形。菜单和 Dock 的正常样本同时包含背景塑形和独立白光。

背景见 [QuartzCore AIR 的 DarkSpecular](../../artifacts/macos-static/26B131/metal-air/glass_background_sdf_all_lpf.ll#L114)、[边缘渗色与颜色合成](../../artifacts/macos-static/26B131/metal-air/glass_background_sdf_all_lpf.ll#L764)、[独立光照 AIR](../../artifacts/spotlight-menu-continuation-20261201/metal-fixed/fixed_frag_lpf_cpf.ll#L6937) 和 [处理器端高光记录](../../artifacts/macos-static/26B131/dock-search-layout-20261202/QuartzCore-Dock-KeyFill-configure.txt)。

## 和现有 Windows 实现对照

- Windows 菜单的主模糊、填充和渗色半径分别换算为背景纹素。渗色先沿轮廓法线重采样，再根据真机的阈值、亮度权重和 YCbCr 矩阵参与混合。用两组不透明的合成颜色在离屏 GPU 上校验浅、深色的输出 RGB。[处理器端反汇编和矩阵](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/QuartzCore-menu-bleed-bindings.txt) · [GPU 数值验证](../../tests/controlcenterglassprobe.h)
- Windows 控制中心选用显式 mac provider 的正常及增加对比度的配方，包括 0.5 背景倍率、折射后的分段模糊及随短边变化的独立白光。采集边距按现有模糊金字塔的实际取样范围计算。系统控制中心各磁贴的实时分支、Windows 上的实际输入延迟以及最终逐像素合成仍待实机验证。[控制中心渲染绑定](../../src/rendering/qtglassflowscene.cpp) · [样本对照](../../tests/fixtures/control-center-blur-26B131.json)

- 通知中心按原生常规通知的 0.25 倍采样，主模糊与填充模糊分别换算为纹素。聚焦搜索也使用 QuartzCore 的半径换算，保留主模糊随过渡变化。Dock 和聚焦搜索的表面颜色使用独立的 Y 通道黑白点与 Cb/Cr 饱和度变换。

Windows Release x64 的离屏验证覆盖 23 组 LOD 与分段模糊采样及 5 组材质输出。默认缩放及 125% 缩放均通过数值检查。Dock 静止指针测试单独运行和排在默认批次首位时通过，排在原默认批次后部时两次超过 3 秒。该测试确认背景更新，实际鼠标输入延迟未测量。[离屏数字结果](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/windows-glass-numeric-125.json) · [默认缩放结果](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/windows-final-default-dock-first.txt) · [超时记录](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/windows-final-default-retest.txt) · [125% 缩放结果](../../artifacts/macos-static/26B131/native-glass-parameters-20261203/windows-final-125.txt)

12 组菜单样本完成 240 项数值与图层字段对照。控制中心、通知与聚焦的参数对应各自列明的 provider 或宿主条件。
