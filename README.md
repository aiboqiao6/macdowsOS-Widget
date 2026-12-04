本项目隶属于 [macdowsOS](https://github.com/aiboqiao6/macdowsOS)

<div align="center">

# macdowsOS Desktop

带液态玻璃小组件、程序坞、菜单栏与控制中心的 Windows 桌面扩展

![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%7C%2011-0A84FF?style=flat-square)
![Qt](https://img.shields.io/badge/Qt-6.4%2B-41CD52?style=flat-square)
![Language](https://img.shields.io/badge/C%2B%2B-17-5C6BC0?style=flat-square)
![Renderer](https://img.shields.io/badge/Renderer-OpenGL-8A7CFF?style=flat-square)
![License](https://img.shields.io/badge/License-GPL--3.0-EF5350?style=flat-square)

</div>

# 简介

基于 Qt 的 Windows 桌面扩展。原有电池、天气、时钟、词典、音乐、倒数日和自定义 HTML 小组件继续保留。

## 桌面外壳

- 程序坞与 Finder 风格菜单栏可独立开启。支持应用固定、拖拽排序、运行窗口、文件夹、自动隐藏、三边布局和悬停放大。
- 聚焦搜索与启动台提供应用、文件、系统操作与分类；控制中心提供磁贴到详情的共享元素动画。
- 通知中心整合本项目实际事件与已有小组件。
- 调度中心与台前调度使用真实窗口及 DWM 缩略图；支持平铺、还原、快捷键和触发角。
- 设置增加桌面与程序坞、菜单栏、窗口与调度、通知与专注，继续复用已有玻璃参数、字体渲染和性能设置。

使用方式、系统能力范围与验收证据见 [Desktop 使用说明](docs/desktop/使用说明.md)、[功能细节](docs/desktop/功能细节.md) 和 [验收矩阵](docs/desktop/验收矩阵.md)。

项目内编辑器、提示、文件与颜色选择、日期弹层等统一使用 macOS / 设置页风格，覆盖范围和验证见 [全项目 UI 覆盖](docs/desktop/全项目UI覆盖.md)。

## 构建

仅支持 Visual Studio 2022 构建。安装“使用 C++ 的桌面开发”、Windows SDK、Qt VS Tools 和 Qt 6 MSVC x64，在 Qt VS Tools 中注册 Qt 并为工程选择安装路径。打开 `macdowsOS Desktop.sln`，选择 `x64 / Release`，将 `macdowsOS Desktop` 设为启动项目后生成、运行。输出为 `x64/Release/macdowsOSDesktop.exe`，Qt DLL、QML 模块和 WebView2 Loader 由工程自动部署。编译前请退出正在运行的同配置程序。

回归测试同样使用解决方案中的 `macdowsOS Desktop.Tests` 工程，默认不参与主程序生成；右键该工程选择“生成”。测试产物为 `x64/Release/tests/widget_regression.exe`，运行方式见 [测试说明](tests/README.md)。

本项目仅提供解压后直接运行的桌面程序。Windows 通知横幅默认由 macdowsOS 接管，已有设置中的「关闭」和「随 Finder 启用」仍可使用。授权并成功读取通知后，程序将 Windows 勿扰切换到「仅闹钟」，并由 macdowsOS 弹出后续收到的普通通知。关闭接管、退出或通知读取失败时会恢复原勿扰配置。闹钟等特殊通知仍可能由 Windows 弹出。接口和展示链路见 [Windows 通知服务逆向分析](docs/desktop/Windows通知服务逆向分析.md)。

目录用途与清理规则见 [目录说明](docs/project-layout.md)。

## Finder 集成

已将相邻 macdowsOS Files 项目的文件窗口、导航、预览、文件信息与原生文件操作源码集成到 Desktop。程序坞 Finder 和常用目录入口使用该窗口。Desktop 正常启动后默认将可识别的 Explorer 文件夹和磁盘窗口转交给 Finder，并迁移标签页和选中项。可在 Finder 工具栏的更多菜单关闭接管，后续启动会记住选择。临时跳过启动时的接管可使用 `--no-finder-takeover`。Finder 和程序坞的文件复制、移动使用项目内的进度和冲突弹窗。选中文件后按空格可快速查看，画廊和预览侧栏也可显示实际文本及 XLSX 首张工作表的内容。来源和待验收项见[Finder 集成说明](src/finder/INTEGRATION.md)。

## macOS 真机一致性开发

本轮对比范围、差异、实施顺序与最终验收见[真机一致性开发大纲](docs/desktop/macOS真机一致性开发大纲.md)。当前实现见[功能对照大纲](docs/desktop/macOS功能对照大纲.md)，本轮进度见[一致性待办](docs/desktop/macOS一致性待办.md)。外壳参数覆盖方式见[外壳主题参数](docs/desktop/外壳主题参数.md)。

## 自定义小组件

创建流程、低代码示例、HTML 交互示例和常见问题见 [自定义小组件使用指南](docs/custom-widget-guide.md)。联网行为、容量限制和 JSON 文件格式见 [自定义组件说明](docs/custom-widgets.md)。


# 鸣谢

设计基础来自 [QtGlassFlow](https://github.com/SuperSiyer/QtGlassFlow)。
