# 阿虞桌面 v1.0.0 首发说明（发布准备稿）

这是一份发布说明稿；发布前应依据最终安装器重新填写测试环境、结果和哈希。当前不表示 GitHub 已经公开此版本。本地发布准备验收范围与未验证事项见 [验收记录](VERIFICATION.md)。

## 新功能与改进

- 独立品牌、桌面组件与桌面增强管理界面。
- 大 Dock、常用应用、启动台与系统托盘；智能切换、Windows 原生模式和大 Dock 模式三种任务栏选择，支持 Windows 原生任务栏透明效果，设置页附模式说明。
- 三种透明材质统一 Win10/Win11 合成路径，无静态壁纸取样或实时背景捕获；保留色调、亮度、透明度与可柔化纹理。
- 自动和手动图标收纳、分类目录、直接选择收纳位置、刷新与还原。
- 时间、日历、天气、性能等组件，以及灵动岛与图标隐藏。
- 微信与 QQ 已运行实例唤醒、普通程序窗口恢复、文件操作与任务栏切换的稳定性改进。
- 纯净安装包、覆盖升级及备份保护，不会把制作电脑的私人数据传给使用者。
- 为公开分发调整部分授权不明的时钟字体、提示音、装饰图、通知图标及徽章；保留配置键和核心操作，详细授权及替换清单见第三方许可说明。
- 诊断默认最小化，详细报告须额外确认，不自动附加内存转储或上传；生产 WebView2 限定本地资源、拒绝默认网页权限。天气的第三方请求和定位选项详见 [隐私说明](../PRIVACY.md)。

详细说明见 [变更记录](../CHANGELOG.md) 与 [用户指南](USER-GUIDE.md)。

## 拟提供的 Release 资产

- `Ayu-Desktop-1.0.0-x64-Setup.exe`
- `Ayu-Desktop-1.0.0-source.zip`
- `Ayu-Desktop-1.0.0-SHA256.txt`

下载后核对同一 Release 中公布的 SHA-256，勿从来源不明的网站下载。

## 测试范围

上一轮开发包已在一台 Windows 10 x64 电脑上执行实机回归（微信、QQ 已运行实例恢复，普通程序恢复，Dock、Win+D、收纳和原生任务栏矩阵）。其中全屏为可控的无边框全屏窗口，并非真实游戏。旧包的测试结果不自动等于最终发布包结果；本次发布整理后仍须从最终对应源码重新构建与验证。

未在该轮实机验证 Windows 11、其他通讯软件，以及真实游戏全屏和全部多显示器/缩放组合。最终测试报告应列出新的覆盖范围，不把未验证环境标记为通过。

## 使用与许可

本工具可能移动实际的桌面文件，使用前请设置专用收纳目录并备份重要数据。升级前退出旧版并核对目录。安装程序目前未做发布者数字签名，安全设备可能提示或拒绝运行；请先核对可信来源及校验值。

本项目是 [HloongDev/Lumedesktop](https://github.com/HloongDev/Lumedesktop) 的独立修改版，采用 AGPL-3.0；第三方组件分别适用其许可。原作者版权声明与对应源码保留，详情见 [许可](../LICENSE)、[第三方许可](../THIRD-PARTY.md)。

## Code signing policy

**Application pending; current preview releases are unsigned.**

Planned signing policy, subject to SignPath Foundation approval:

- If accepted: Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).
- Committer, reviewer and signing approver: [ayu045512](https://github.com/ayu045512), the independent project maintainer. Every signing request will require explicit maintainer approval.
- Only verified artifacts built from this public repository will be submitted. Third-party binaries will retain their original signatures and will not be submitted as our own.
- [Privacy policy](https://github.com/ayu045512/ayu-desktop/blob/main/PRIVACY.md). The project is independently maintained and derived from LumeDesktop; it is not affiliated with the upstream project.
