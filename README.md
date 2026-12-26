# NetJail

**Keep the apps in a folder offline.** [中文](README_chs.md)



![MainWnd-en](./res/MainWnd-en.png)



One window lists the app folders you want to control. Jail a folder to cut it off from the network, and release it when you need to.
No background process, no tray icon. NetJail itself never goes online and collects no data.

## Download
Get `NetJail.exe` from [Releases](https://github.com/yongxin-ms/NetJail/releases) and run it. There is nothing to install. It needs 64-bit Windows 10 or 11.

The program isn't code-signed yet, so Windows shows a blue "Windows protected your PC" window the first time you run it. If you downloaded it from the link above, click **More info → Run anyway**. Windows usually won't ask again.

GitHub Actions builds the exe directly from the source in this repository. To check where your copy came from, use the [GitHub CLI](https://cli.github.com/):

    gh attestation verify NetJail.exe --repo yongxin-ms/NetJail

## Use
1. Add the folder an app is installed in (use the button or drag it in), then click **Jail**.
2. To update the app: click **Release**, update it, then click **Jail** again.
3. If the app has gained new programs, the window shows "N programs are still online" when you switch back to it. Click **Jail the rest**.

Right-click a row to open the folder, release it or remove it from the list. NetJail needs administrator rights because only administrators can change the firewall.

## How it works
For every exe, com and scr in the folder and its subfolders, NetJail adds one outbound and one inbound block rule to Windows Firewall, all in the group `NetJail`. The rules stay in effect after you close the window. The folder list is stored in `HKLM\Software\NetJail`.

To see the rules: `Get-NetFirewallRule -Group NetJail`

## Uninstall
Run `NetJail.exe /cleanup` as administrator to delete all rules and settings, then delete the exe.
**Don't just delete the exe**: the rules would remain and the apps would stay offline.

## What it can't block
- DLLs of the app that run inside other programs, as input methods do. That traffic belongs to the other program.
- Apps that go online through programs outside the folder, system services or a local proxy.
- Anything while Windows Firewall is off or replaced by a third-party firewall.
- Apps with administrator rights that delete the rules themselves.

It does not replace antivirus software.

## Build
Visual Studio 2022 (Desktop development with C++) and CMake:

    cmake -S . -B Build -A x64
    cmake --build Build --config Release
    Build\Release\core_tests.exe

## License
[MIT](LICENSE)
