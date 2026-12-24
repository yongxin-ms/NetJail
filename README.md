# 离线文件夹（FolderOffline）

一个窗口，列出你想断网的软件文件夹，逐个断网或恢复联网。没有托盘，没有后台进程，自身不联网。

## 使用
1. 添加软件所在的文件夹（按钮或拖入），点“断网”。
2. 要更新软件：点“恢复联网”→ 更新 → 再点“断网”。
3. 如果忘了先恢复就装了新版本，切回窗口时会显示“N 个程序还能联网”，点“重新断网”即可。

右键一行可以打开文件夹、恢复联网或移除。

## 原理
给文件夹（含子文件夹）里每个 exe / com / scr 各建一条出站和一条入站的 Windows 防火墙阻止规则，
分组都是 `FolderOffline`。关掉窗口后规则仍然有效。文件夹列表存在 `HKLM\Software\FolderOffline`。

查看规则：`Get-NetFirewallRule -Group FolderOffline`
全部清除（删规则和列表）：以管理员身份运行 `FolderOffline.exe /cleanup`

## 拦不住的情况
- 软件的 DLL 在别的程序里运行（输入法就是这样），流量算在那个程序头上。
- 软件借用文件夹以外的程序或系统服务联网，或者通过本机代理转发。
- Windows 防火墙被关闭，或者由第三方防火墙接管。
- 有管理员权限的软件自己删掉规则。

它不能代替杀毒软件。

## 编译
Visual Studio 2022（C++ 桌面开发）：

    cmake -S . -B build -A x64
    cmake --build build --config Release
    build\Release\core_tests.exe
