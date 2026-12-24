# 关于阿虞桌面 1.0.0

阿虞桌面（Ayu Desktop）为独立维护的非官方修改版。它基于 [HloongDev/Lumedesktop](https://github.com/HloongDev/Lumedesktop)（原 1.1.7 源码快照），不代表原作者或上游官方发布。详细来源请见 [SOURCE-REVISION.txt](SOURCE-REVISION.txt)。

原项目版权声明：Copyright (C) 2026 Lume 作者

本修改版的名称、图标和用户可见标识均独立使用 AYU 品牌。本版自 2026 年 12 月进行定制修改，包含 Dock、图标收纳、启动台、桌面增强、设置、安装器及相关测试、资源与文档的改动，具体范围及功能见 [CHANGELOG.md](CHANGELOG.md)。代码遵守 GNU AGPL 第 3 版，原作者版权、第三方许可及来源记录继续保留，见 [LICENSE](LICENSE) 和 [THIRD-PARTY.md](THIRD-PARTY.md)。

## 分发说明

- 本版安装文件为 `Ayu-Desktop-1.0.0-x64-Setup.exe`；对应源代码为 `Ayu-Desktop-1.0.0-source.zip`。两者应与 SHA-256 校验文件同时提供，保持与发布标签一致。
- 安装包不是个人安装目录的复制品，不应将用户的配置、快捷方式、收纳文件、备份或诊断信息作为发布资产分享。
- 本版面向 Windows 10/11 x64；具体实机和自动化验证范围请查看当次 Release 说明。尚不能保证所有软件组合和显卡环境。
- 阿虞桌面安装程序目前未做发布者数字签名；WebView2 安装器单独校验微软有效签名。第三方资源并不因随 AGPL 源码提供而当然获得授权，须遵守其各自许可。
- 软件按现状提供，不作任何担保。问题反馈和改进请使用本项目的 GitHub Issues；安全问题请遵循仓库安全披露说明，不要公开敏感数据。

## 使用与构建

请在设置页查看内置离线使用说明；更多 [用户指南](docs/USER-GUIDE.md)、[项目首页](README.md) 与 [构建说明](BUILDING.md) 随本版对应源码提供。
