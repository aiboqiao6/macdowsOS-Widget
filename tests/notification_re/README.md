# Windows 通知栈只读分析工具

用于复现 [通知服务逆向分析](../../docs/desktop/Windows通知服务逆向分析.md)。只读取指定 Windows 模块、COM 注册信息及公开符号，不注入进程、不更改系统设置、不读取真实通知。输出和依赖放在 artifacts/notification-re，避免将系统文件、PDB 或构建产物纳入仓库。

环境：Windows x64、Python 3、Visual Studio 2022 C++ 与 DIA SDK、PowerShell 7。

## 1. 准备隔离依赖

从项目根目录执行：

```powershell
New-Item -ItemType Directory -Force artifacts/notification-re | Out-Null
python -m pip install --target artifacts/notification-re/python pefile==2024.8.26 capstone==5.0.9
```

## 2. 编译符号读取器

在 VS 2022 x64 Native Tools Command Prompt 中进入 artifacts/notification-re 后执行。工具使用 DIA SDK DLL 的类工厂，不需要注册 DLL：

```bat
cl /nologo /EHsc /std:c++17 /W4 /I"%VSINSTALLDIR%DIA SDK\include" ..\..\tests\notification_re\dump_symbols.cpp /Fe:dump_symbols.exe /link /LIBPATH:"%VSINSTALLDIR%DIA SDK\lib\amd64" diaguids.lib ole32.lib oleaut32.lib
otification_redump_symbols.cpp /Fe:dump_symbols.exe /link /LIBPATH:"%VSINSTALLDIR%DIA SDKlibamd64" diaguids.lib ole32.lib oleaut32.lib
```

脚本默认使用 VS Community 的 msdia140.dll。其他安装可设置 MACDOWSOS_DIA_DLL 为其绝对路径；MACDOWSOS_NOTIFICATION_RE_OUTPUT 可指定其他输出目录，需同时放入 python 依赖目录和 dump_symbols.exe。

## 3. 采集、还原和反汇编

回到项目根目录执行：

```powershell
python -B tests/notification_re/inspect_notifications.py
python -B tests/notification_re/analyze_settings.py
python -B tests/notification_re/extract_vtables.py
python -B tests/notification_re/disassemble.py NotificationController.dll "ToastFilter::CalculateSuppressionReason"
python -B tests/notification_re/disassemble.py Windows.UI.ActionCenter.dll "ActionCenter::ToastSink::NotificationToastSlotNew"
```

inspect_notifications.py 记录文件哈希、固定版本、RSDS、导入/延迟导入和导出；按各模块 PDB GUID/Age 从 msdl.microsoft.com 下载符号；调用 DIA 生成公开符号 TSV。下载失败记录在 symbol-downloads.json，不应将部分结果当作完整分析。

analyze_settings.py 的 13 项设置表、extract_vtables.py 的目标类型名均来自本轮文件，其他系统必须重新核对。符号函数长度和地址只是静态证据，不证明注入、私有接口可用性或全部通知路径覆盖。

## 4. 可选的接口探针

```powershell
./tests/notification_re/probe_com.ps1
```

仅 CoCreateInstance、QueryInterface、Release；不调用注册 sink、设置修改或读取通知的方法。成功只表示当前进程可获得接口。
