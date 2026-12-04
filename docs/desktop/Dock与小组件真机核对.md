# Dock 与小组件真机核对

参考机为 Apple Silicon，macOS 27.2.1，构建号 `26B131`，参考屏为 1710×1112 逻辑点、2×。现场读取了 WindowServer 几何、辅助功能几何和磁盘上的系统可执行文件。二进制查询前核对了系统构建号和 SHA-256。

## 小组件

| 系列 | 可见卡片宽 × 高 | 宽高比 | 证据 |
| --- | --- | --- | --- |
| 小 `systemSmall` | 164 × 164 | 1.000 | AX、NotificationCenter 常量 |
| 中 `systemMedium` | 344 × 164 | 2.098 | AX、NotificationCenter 常量 |
| 大 `systemLarge` | 344 × 344 | 1.000 | NotificationCenter 常量 |
| 超大横向 `systemExtraLargeLandscape` | 704 × 344 | 2.047 | NotificationCenter 常量 |
| 超大纵向 `systemExtraLargePortrait` | 344 × 704 | 0.489 | NotificationCenter 内部常量 |

桌面小卡的宿主窗为 180×180，首个实测坐标为 (8,46)。卡片本身四边内缩 8 点，可见范围从 (16,54) 开始，宽高 164。相邻小卡的可见左边缘为 196，下一行卡片的可见顶边缘为 234。横、纵节距均为 180 点，净间隔均为 16 点。中卡的 344 点等于两格 164 点加一个 16 点间隔。大卡的面积约为小卡的 4.40 倍。超大横向的宽度等于四格 164 点加三个 16 点间隔。

NotificationCenter 的 `0x1000117b4` 从 `0x1002ccf88`、`0x1002ccfb0` 读取宽高表并逐轴求比值。默认值 164 位于 `0x1002cce18`。ChronoServices 的 `NSStringFromWidgetFamily` 将 1、2、3、4、5、6 映射为 small、medium、large、extra-large landscape、transparent medium、extra-large portrait。纵向超大项属于内部表。Apple 的 Mac 支持表列出小、中、大和超大横向。 [Apple Widgets HIG](https://developer.apple.com/design/human-interface-guidelines/widgets)

本机菜单栏 AX 高 38 点，普通 Dock 磁贴 AX 宽 43、高 55 点。小卡边长约为菜单栏高度的 4.32 倍、Dock 磁贴宽度的 3.81 倍。Dock 因图标数、首选尺寸和悬停放大而变化，此比例适用于上述现场状态。

Windows 桌面以参考显示器的 1112 逻辑点短边为基准，按目标显示器短边同比缩放卡片和间距，默认系数限制在 0.72 至 1.65。相同逻辑分辨率上的三种卡片分别为 164×164、344×164、344×344；2560×1440 逻辑分辨率上的小卡为 212×212，净间隔为 21 点。显示器适配是 Windows 项目的实现，真机测得的是上述参考屏尺寸。用户缩放叠加在显示器系数上，组件库预览和通知中心继续使用各自的布局尺寸。

## Dock 动画

`DockBar.handleDockEventAddBounce:context:` 在 `0x100091640–0x10009164c` 从 `0x100258680` 取 350 毫秒状态阈值。`Tile.updateBouncing` 在 `0x10002dc70–0x10002dd98` 计算三段抛物线，时长依次为 500、326、212 毫秒，峰值依次为图标跨轴尺寸的 1、0.5、0.25 倍。每段归一化位移为 `4 × 峰值 × t × (1 − t)`，峰顶分别在 250、663、932 毫秒，末次落点为 1038 毫秒。提醒分支的半周期为 2000 毫秒，使用独立的启动和重复计时。详见 [Dock 与聚焦逆向核对](Dock与聚焦逆向核对.md)。

普通启动使用 `handleDockEventAppLaunch:alreadyExists:appLaunch:context:`。在 `0x10008e134` 写入 350 ms 半周期，在 `0x10008e154` 读取 120000 ms 超时。其 `Tile.updateBouncing` 分支每 700 ms 重复一段抛物线，在 350 ms 到达峰顶。绘制路径 `0x100012138–0x1000121f0` 的普通峰高为 `6 + 0.2 × (跨轴磁贴尺寸 − 8)`，43 点磁贴升高 13 点。显式弹跳请求走上一段描述的三段曲线。

Windows 在应用目录实际开始执行打开请求时记录起点，首次检测到匹配窗口后于下一次 700 ms 落点结束。失败立即停止，已经打开的应用激活时不进入弹跳。内置 Finder 与设置使用相同的曲线。包应用优先用应用用户模型 ID 核对窗口。

Genie 继续使用原有网格和 4 点目标内缩。支持 WGC 的窗口，优先用一份窗口表面作为整片纹理，在同一坐标系逐行采样并用亚像素轮廓合成。没有可用纹理时使用 DWM 保留缩略图。可抢占的最小化优先走 CBT；跨位数、权限和窗口类型导致预拦截缺失时，尝试由系统最小化事件触发 Dock 动画。该回退可能与 Windows 已开始的过渡重叠。

## 连接参考 Mac

项目根目录下使用 Python 3.10+，通过已有 LANUse 服务读取元数据。凭据来自现有 `access.key`、`LANUSE_TOKEN` 或单独提供的连接说明。CLI 的固定查询覆盖健康状态、系统版本、几何、Dock 指令、台前调度布局、关于本机窗口和小组件尺寸表。

```powershell
python tools/mac_reference.py --url http://192.168.0.180:8765 --token-file C:/path/to/access.key health
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md system
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md geometry
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md widget-constants
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md dock
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md stage
python tools/mac_reference.py --lanuse-readme C:/Users/aiboqiao6/Downloads/README.md about
```

`geometry` 返回当前会话的显示器、WindowServer 和 AX 几何。开启辅助功能访问后才有 AX 结果。静态命令会先核对对应可执行文件哈希，适用于这次核对的参考构建。
