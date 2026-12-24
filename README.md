# 网络小黑屋（NetJail）

**让指定文件夹里的软件不能联网。** [English](README.en.md)



![MainWnd](./res/MainWnd.png)



一个窗口，列出你想管住的软件文件夹，一键关进小黑屋，需要时再放出来。
没有后台进程，没有托盘，自身不联网，不收集任何数据。

## 使用
1. 添加软件所在的文件夹（点按钮或拖进窗口），点“关进小黑屋”。
2. 要更新软件：点“放出来”→ 更新 → 再“关进小黑屋”。
3. 如果软件装了新程序，切回窗口时会显示“N 个程序还能联网”，点“全部关进去”即可。

右键一行可以打开文件夹、放出来或从列表移除。启动时需要管理员权限，因为只有管理员能修改防火墙。

## 原理
给文件夹（含子文件夹）里每个 exe / com / scr 各建一条出站和一条入站的 Windows 防火墙阻止规则，
分组都是 `NetJail`。关掉窗口后规则仍然有效。文件夹列表存在 `HKLM\Software\NetJail`。

查看规则：`Get-NetFirewallRule -Group NetJail`

## 卸载
以管理员身份运行 `NetJail.exe /cleanup`，会删掉所有规则和设置，再删除 exe。
**不要直接删 exe**，否则规则还在，软件会一直连不上网。

## 拦不住的情况
- 软件的 DLL 在别的程序里运行（输入法就是这样），流量算在那个程序头上。
- 软件借用文件夹以外的程序或系统服务联网，或者通过本机代理转发。
- Windows 防火墙被关闭，或者由第三方防火墙接管。
- 有管理员权限的软件自己删掉规则。

它不能代替杀毒软件。

## 编译
Visual Studio 2022（C++ 桌面开发）和 CMake：

    cmake -S . -B Build -A x64
    cmake --build Build --config Release
    Build\Release\core_tests.exe

## 许可证
[MIT](LICENSE)
