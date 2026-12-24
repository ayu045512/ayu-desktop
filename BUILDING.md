# 阿虞桌面 1.0.0 构建指南

本项目为 Windows x64 桌面应用。以下步骤使用公开源码及标准工具，不需要原开发电脑、
用户安装目录、私人配置或原项目服务端。源码与第三方许可见 README 和 THIRD-PARTY.md。

## 环境

- Windows 10 / 11 x64；GitHub Actions 使用 Windows Server 2022 构建。
- Visual Studio 2022（或 Build Tools）“使用 C++ 的桌面开发”，含 MSVC x64/x86 与 Windows SDK（验证过 10.0.26100.0，含 C++/WinRT）。
- CMake 3.25+、Ninja、Python 3.10+、PowerShell 7；可执行文件放入 PATH。
- .NET Framework 4.x 编译器（Windows 自带，安装器使用）；WebView2 Evergreen Runtime 用于实际运行网页设置界面。
- 首次编译需从 NuGet 下载固定版本 Microsoft WebView2 SDK 1.0.2903.40，脚本校验 SHA-256。

默认不生成旧的在线音乐播放器、壁纸、通知身份 MSIX。无需 mpv、Inno Setup、原作者目录或账户。
工程目标内部继续保留兼容名称 LumeShell 等，实际产物名为 AyuShell.exe、AyuIconHost.exe、
AyuLauncher.exe、AyuGlass.dll。

## 构建并测试

在仓库根目录、新的源码副本中运行：

```powershell
.\Build.cmd test
if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
.\edition\run_release_checks.ps1 -SkipBuild
```

也可直接运行 `./edition/run_release_checks.ps1`（包含构建）。默认输出到
`build-artifacts/hf13`。不要复制其他源码快照的编译输出。
建议将仓库放在短路径（例如 D:\src\ayu），避免 MSVC 对超长路径的限制。
构建脚本固定 MSVC 英文依赖输出与 UTF-8 控制台，打包会检查 Ninja 确实记录关键头文件依赖。

如果首次下载失败，可从微软 NuGet 官方地址
https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg
获得 SDK；核验 SHA-256
`ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74` 后保存为
`build-artifacts/dependencies/webview2-1.0.2903.40/sdk.zip`，再执行构建。
不要关闭 TLS 校验或使用未经验证的镜像。

## 生成未签名测试安装包（本地/CI）

```powershell
python edition/package.py build-artifacts/test-output --unsigned-test
if ($LASTEXITCODE -ne 0) { throw 'Packaging failed' }
./edition/test_install_paths.ps1 -Installer build-artifacts/test-output/Ayu-Desktop-1.0.0-x64-Setup.exe
```

使用全新的输出目录。打包会检查 UI 内置摘要、关键编译依赖、安装清单、解包内容、
重复项、个人数据路径及非空目标拒绝；不会安装或运行桌面主程序。输出 EXE、对应源码 ZIP、
SHA256 校验文件。未签名测试包不能当作已签名的公开发行版。
签名正式发布流程见 [RELEASING.md](RELEASING.md)。

## 回归测试边界

GitHub Actions 使用只读仓库权限，在独立 Windows runner 编译、运行明确列出的非实机测试、
打包与安装路径隔离测试，不接触签名密钥、不自动发布。不把真实游戏/微信/QQ、窗口切换、
显示器以及 Explorer 透明度工况宣称为 CI 已验证。实机回归另见 docs/RELEASE-CHECKLIST.md。
由于不同编译器和时间戳，重建产物的二进制哈希未必逐字节相同；Release 附带的源码对应
其确切源码快照，SHA256 文件校验所交付的实际文件。

Windows 任务栏衍生组件位于 native-rebuild/vendor/taskbar-runtime/2026.1，固定原始字节、
GPL-3.0 许可及对应源码/修改记录见其 SOURCE.md 和 THIRD-PARTY.md。

