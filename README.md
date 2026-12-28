# 阿虞桌面 · Ayu Desktop

**轻量的 Windows 桌面增强工具。** 把常用应用、桌面文件，以及时间、天气等信息集中到桌面上；每个组件均可独立启用。

当前版本：**1.0.2** · Windows 10 / 11 x64（Windows 11 仍需独立实机验证） · AGPL-3.0

> 阿虞桌面是基于 [HloongDev/Lumedesktop](https://github.com/HloongDev/Lumedesktop) 的非官方修改版，拥有独立的名称和图标，与原作者及原项目没有官方从属关系。本项目尚在首发准备阶段；下载请以正式的 GitHub Release 为准。

## 主要功能

| 模块 | 说明 |
| --- | --- |
| Dock 与启动台 | 固定常用应用、多窗口预览、分组与搜索、系统托盘入口；点击单窗口前台应用可最小化，点击后台应用恢复。 |
| Windows 任务栏 | 原生透明效果；支持智能切换（最大化时使用 Windows 任务栏）、始终 Windows 原生和大 Dock（最大化时不显示任务栏）三种模式。 |
| 图标收纳 | 文件和快捷方式分组、拖动排序、自动或手动收纳、实际目录映射、预览整理及还原。 |
| 桌面组件 | 时间、日历、天气、待办清单、黄历、性能、桌面音乐、音频频谱、番茄钟、时光、倒数日。 |
| 桌面增强 | 图标隐藏、灵动岛、透明液态玻璃、磨砂玻璃等材质、可配置快捷键和组件布局。 |

Windows 10 / 11 的液态玻璃、磨砂玻璃和亚克力均直接透出桌面或窗口背景，不读取静态壁纸或实时捕获背景。液态玻璃保留边缘高光，磨砂和亚克力保留透光、色调、亮度和可柔化的纹理；柔化不等于实时背景模糊。

桌面音乐读取和控制 Windows 当前的媒体会话，并非内置在线音乐播放器。壁纸下载、内置壁纸播放器、桌面账号登录、最小化动画助手与实验性的紧凑 Dock 不属于此发布版的功能。部分原有时钟字体、提示音和装饰资源因许可问题替换为有权使用的样式或通用标识，避免影响核心功能；详见第三方许可说明与变更记录。

## 安装与更新

1. 在本项目正式 Release 页下载 `Ayu-Desktop-1.0.2-x64-Setup.exe`，并按同一 Release 提供的 `Ayu-Desktop-1.0.2-SHA256.txt` 核对文件哈希；不要从来源不明的网盘下载。
2. 首次安装选择目标位置。安装器解释选择结果，在专用目录存放程序，不会用任意非空目录覆盖用户文件。
3. 缺少 Microsoft Edge WebView2 运行时，安装器尝试从微软官方下载并验证数字签名后安装；已有运行时则跳过。无法联网时请先通过 [微软官方页面](https://developer.microsoft.com/microsoft-edge/webview2/) 安装。
4. 更新前从系统托盘完全退出旧版，选择原安装目录覆盖更新；不必先卸载。个人数据及归档文件不随安装包分发，更新时保留本机已有个人数据。仍建议备份实际收纳目录和设置。

本版面向 x64 系统，不承诺 32 位 Windows、Windows on ARM 或非 Windows 系统兼容。安装器目前尚未取得发布者数字签名；初次下载可能显示 Windows SmartScreen 提示，也可能受设备策略阻止。请先核实来源、哈希和组织设备策略，不要关闭安全防护来绕过提醒。

## 快速上手

- 首页在「桌面组件」和「桌面增强」间切换；卡片上的开关启停组件，左下「设置」直接进入对应配置。
- 在「Dock 栏美化」选择任务栏模式。默认双击 Alt 唤出 Dock；增强设置中默认 Ctrl + Alt + T 切换系统任务栏锁定状态，两者均可自定义。
- 使用「图标收纳」前，先选择一个专用收纳目录。开启「同步新图标」后，新建的个人桌面项目在确认文件名后自动归类并移动；关闭时，新项目留在 Windows 桌面，可手动拖入。删除源文件与移除图标是两种不同操作。
- 在「设置 → 使用说明」可查看离线指南；完整操作和安全备份方法见 [用户指南](docs/USER-GUIDE.md)。

如遇到组件不显示、任务栏异常或收纳失败，请先查看用户指南。提交问题时即使是最小诊断摘要，也请先人工检查并脱敏；不要公开上传完整诊断报告。详细报告可能含个人路径和名称，只应由用户自行审阅后通过可信私密渠道分享。

## 开发与发布

- [构建与测试](BUILDING.md)：环境、编译命令、测试及打包。
- [变更记录](CHANGELOG.md)：阿虞桌面版本记录。
- [源码来源](SOURCE-REVISION.txt)：上游导出快照与本次修改标识。
- [贡献指南](CONTRIBUTING.md)：复现问题、最小修改与回归验证。
- [发布检查表](docs/RELEASE-CHECKLIST.md)：维护者审核与验收要求；[本地验收记录](docs/VERIFICATION.md)。
- [发布操作与签名](RELEASING.md)：构建产物验证和正式发布流程。
- [许可与第三方声明](THIRD-PARTY.md)：组件、资源、上游来源及各自许可。
- [隐私说明](PRIVACY.md) 与 [安全说明](SECURITY.md)：网络、数据与安全问题的披露处理。
- [关于与分发说明](AYU.md)：项目关系、版权及安装包信息。

对应源码与安装包应在同一版本的 Release 同时提供。本项目不包含私人设置、桌面文件或个人收纳数据。

## 开源许可

原项目版权声明：Copyright (C) 2026 Lume 作者

阿虞桌面是该项目的修改版，修改自原 1.1.7 源码导出快照，修改日期和版本详见 [SOURCE-REVISION.txt](SOURCE-REVISION.txt)。本项目适用 **GNU Affero General Public License 第 3 版（AGPL-3.0）**，完整许可见 [LICENSE](LICENSE)。

第三方组件仍适用各自许可证，详见 [THIRD-PARTY.md](THIRD-PARTY.md) 及相应许可文件。源码许可不代表取得上游名称、标志、图标和独立资源的商标或版权使用权；再分发修改版时应使用有权使用的独立品牌，并保留适用的版权及许可声明。

软件按现状提供，无任何担保，详见许可证。使用第三方服务时须遵守其条款；本项目不提供绕过付费、下载或导出受保护内容的功能。

## 更新与回退

通用设置可控制自动更新；发现新版本后从本项目 GitHub Releases 自动下载，校验完整性，等待用户确认后打开正常安装器。关于页保留手动检查、下载、更新和回退。未签名安装包绝不静默执行，保留 Windows 安全提示；SHA256 只验证完整性，不替代数字签名。回退仅恢复最近一次成功更新的已校验程序文件，不覆盖 Data 或收纳文件。

## Code signing policy

**Application pending; current preview releases are unsigned.**

Planned signing policy, subject to SignPath Foundation approval:

- If accepted: Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).
- Committer, reviewer and signing approver: [ayu045512](https://github.com/ayu045512), the independent project maintainer. Every signing request will require explicit maintainer approval.
- Only verified artifacts built from this public repository will be submitted. Third-party binaries will retain their original signatures and will not be submitted as our own.
- [Privacy policy](PRIVACY.md). The project is independently maintained and derived from LumeDesktop; it is not affiliated with the upstream project.
