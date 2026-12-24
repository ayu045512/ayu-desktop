# 第三方组件

Lume 客户端整体按 AGPL-3.0 发布（见 `LICENSE`）。其中包含的第三方组件按各自许可使用，
许可原文和来源记录随代码放在对应目录（`licenses/`、`*/licenses/`、`*NOTICE*`、`*SOURCES*`、`manifest.json`）。

## 著佐权（copyleft）组件

| 项目 | 许可 | 位置 | 说明 |
|---|---|---|---|
| Folia Major（chthollyphile/folia-major） | AGPL-3.0 | `native-rebuild/ui/music-visualizers/`、`ui/music-effects/reference/`、`ui/music-background/`、`ui/music-material/`；在线音乐协议 `platform/windows/music_online_provider.cpp`、`platform/windows/music_providers/` | 原始源码保存在各目录的 `source/` 下，`manifest.json` 记录哈希；Lume 的改动见各目录 `README.md`/`SOURCES.md` |
| Folia 在线音乐适配器 | AGPL-3.0 | `native-rebuild/music-runtime/vendor/folia/` | 四个平台适配器源码及上游信息见 `music-runtime/vendor/SOURCES.md`，宿主适配位于 `music-runtime/provider/` |
| Mineradio（XxHuberrr/Mineradio） | GPL-3.0 | 星河粒子着色器与几何：`ui/music-effects/reference/`、`ui/music-visualizers/vendor/` | 经 Folia 移植 |
| TranslucentTB 2026.2 | GPL-3.0 | `native-rebuild/vendor/taskbar-runtime/2026.1/` | Windows 11 任务栏核心，独立进程。上游源码提交 `d4636e439865df0a1a1419db408e055740ce5c74`，保留 2026.1 便携版资源，Lume 补丁 `ayu-taskbar-core.patch`，详见同目录 `NOTICE.md` |
| 组件菜单、颜色选择器、位置编辑器 | GPL（见目录 `LICENSE`） | `native-rebuild/platform/windows/widget_ui/` | 来源见同目录 `SOURCES.md` |

## 宽松许可组件

| 项目 | 许可 | 位置 |
|---|---|---|
| Three.js | MIT | `ui/music-visualizers/vendor/`、`motif-vendor/` |
| PixiJS 及依赖（@pixi/colord、earcut、eventemitter3、ismobilejs、parse-svg-path、tiny-lru、@xmldom/xmldom） | MIT / ISC / BSD-3 | `ui/music-visualizers/lumiere/`、`reference*/` |
| React、react-dom、scheduler、use-sync-external-store、@react-three/fiber、its-fine、suspend-react、react-use-measure、zustand | MIT | `ui/music-visualizers/reference*/` |
| framer-motion、motion-dom、motion-utils、@chenglou/pretext | MIT | `ui/music-visualizers/` |
| tailwindcss、@tailwindcss/oxide、postcss、@babel/parser | MIT | `ui/music-visualizers/reference/` |
| esbuild | MIT | 构建工具 |
| lucide / lucide-react、Feather | ISC / MIT | 界面图标 |
| qrcode | MIT | `ui/music-provider-qr/` |
| Tiptap、ProseMirror、marked、linkifyjs、orderedmap、rope-sequence、w3c-keyname、commander | MIT | `ui/vendor/notes-editor/` |
| KaTeX 代码；KaTeX 数学字体 | MIT；SIL OFL 1.1 | `ui/vendor/notes-math/` |
| lunar-javascript 1.7.7 | MIT | 农历与黄历数据 |
| OpenCC 数据、opencc-js | Apache-2.0 / MIT | 简繁转换 |
| nlohmann/json | MIT | `vendor/nlohmann/` |
| @neteasecloudmusicapienhanced/api 4.41.1 | MIT | 网易云 xeapi 原生移植：`platform/windows/music_providers/netease_playback.cpp`；来源及原许可见同目录 `FOLIA-PLAYBACK-SOURCES.md`、`NETEASE-API-LICENSE.txt` |
| miniz 3.0.2 | MIT | `vendor/miniz/`；仅使用有界 inflate 解压，来源与许可见 `SOURCES.md`、`LICENSE` |
| dr_flac | Public Domain / MIT-0 | `vendor/dr-flac/` |
| ybouane/liquidglass、iyinchao/liquid-glass-studio | MIT | 材质 `platform/windows/material/` |
| macos-minimize-animation（Windhawk 模组） | MIT | 最小化动画 `platform/windows/minimize_animation/` |

## 图标、字体与皮肤资源

| 资源 | 许可 |
|---|---|
| Font Awesome Free 7.1.0 图标 | CC BY 4.0，署名见 `ui/assets/sources/` |
| Microsoft Fluent Emoji 3D 天气图标 | MIT，Copyright (c) Microsoft Corporation；8 个 PNG 与微软官方仓库逐字节一致，许可见 native-rebuild/licenses/fluentui-emoji-LICENSE.txt，来源见 platform/windows/weather/assets/SOURCES.md |
| 字体 Allura v1.004、Quicksand Bold v1.002 | SIL OFL 1.1（原字体未改，保留名称；完整许可及原字体版权见 ui/assets/fonts/*-OFL.txt） |

## 微软组件

| 组件 | 条件 |
|---|---|
| WebView2 SDK（构建时从 nuget.org 下载） | Microsoft WebView2 SDK BSD-3-Clause 许可与第三方 NOTICE；完整原文见 native-rebuild/licenses/webview2-sdk-1.0.2903.40-* |
| Visual C++ 运行库（`vendor/taskbar-runtime/`） | Visual C++ 可再分发组件许可，见 `MSVC-RUNTIME-LICENSE.docx` |
| Microsoft.VCLibs.140.00 与 Microsoft.UI.Xaml.2.8 框架（`vendor/taskbar-runtime/2026.1/*/frameworks/`） | 微软原始签名 AppX，按当前用户补齐任务栏启动依赖；来源和哈希见 `FRAMEWORKS-SOURCES.md`，WinUI 许可见 `WINUI-LICENSE.txt` |

## 阿虞桌面 1.0.0 公开发行合规修订（2026-12-24）

保留原项目 HloongDev/Lumedesktop 的作者署名和代码许可证；上游源码快照 f1711d705f760070d8e2162026c8114359aaddac。二次开发代码及原创替代界面素材仍按 AGPL-3.0 发布，不以品牌更名改变原项目版权归属。原版名称、标志和商标不作为阿虞产品品牌使用。

### 源码与二进制

- 随发布源码包含两份完整的 TranslucentTB 官方固定提交源 ZIP、GPL 文本、现有本地 patch 及构建指令：native-rebuild/vendor/translucenttb-source/SOURCES.md。两份源包分别对应 2026.2 重建后的运行组件及 2026.1 保留资源。单独提供应用对应源码、修改说明和构建脚本，不把 Microsoft 专有再分发组件声称为 AGPL/GPL。公开下载二进制时对应源码须在同一发布页面无偿可取得。
- mpv / FFmpeg / libplacebo 内置壁纸播放程序已经从阿虞生产安装包移除。相关历史源码及其保留的许可只在开发源树中出现。
- 内置在线播放器、独立富文本便签已停用，其历史代码继续作为对应源树保留，但不随生产页运行资源分发；各依赖及许可证仍遵循原许可。KaTeX 20 款 WOFF2 文件与上游 0.19.0 官方 npm 包逐字节一致，配套原 TTF 的 name 表明示 OFL。原版权、保留字体名称和 OFL 全文见 ui/vendor/notes-math/fonts/OFL.txt。
- Folia Cappella 头像、表情是上游作者声明的生成图片，原作者明确允许复制、修改和分发。两份上游 README 已按固定提交 a44758bbc02929225ca7304b5a4c4580d7b4e87b 恢复于 music-runtime/vendor/folia/src/components/visualizer/cappella/{avatar,emo}/README.md，并与原 reference-next/manifest.json 的来源 SHA256 一致。保留其独立素材声明，不擅自称其为 AGPL 代码。上游： https://github.com/chthollyphile/folia-major/tree/a44758bbc02929225ca7304b5a4c4580d7b4e87b/src/components/visualizer/cappella 。

### 不明或受限资源

| 历史资产 | 核验 | 公开发行处理 |
|---|---|---|
| Futurist Fixed-width | 原文件 name 表明示 WSI 1992 版权、禁止再分发 | 删除 |
| Anurati | 作者仅授权个人使用，https://www.behance.net/gallery/33704618/ANURATI-Free-Font | 删除 |
| Ruthligos | 作者仅授权个人使用，https://www.dafont.com/ruthligos.font | 删除 |
| GeosansLight | 原文件仅有 M Klein 版权，无明确再分发授权；不依赖第三方下载站的免费标签 | 删除 |
| Welfare、Mond、Inside Dream | 原皮肤的独立再分发权未能核实 | 三个历史设置键兼容，改为新排版、系统字体及已许可字体 |
| 早期下班角色提醒图片、录音与对白 | 用户提供的第三方素材，未核实再分发授权 | 已移除，兼容旧设置键并改为五秒倒计时、现有自有通用图标与 Windows 系统通知声音 |
| QQ、微信品牌图标 | 早期由已安装第三方程序提取，未获得独立再分发授权 | 通知中改用原创通用聊天气泡；第三方名称仅标识用户的本机软件来源 |
| 森林、时光、封面预览、黑纹理与 VIP 徽章 | 未能核实图片级许可，代码许可不当然等于所有图片许可 | 替换为原创几何 UI 占位图，保留路径和接口 |
 
原创替代界面图片的可复现绘制代码见 native-rebuild/tools/generate-ayu-release-art.py，采用 AGPL-3.0。保留的 Allura、Quicksand 文件原名称表声明 SIL OFL 1.1，保留完整原版权与保留字体名称。直接读取系统已装字体与系统提示音，不复制或分发 Windows 字体/提示音文件。旧资产的固定 SHA256 已纳入 UI retired manifest，升级只识别已知原文件。

GeoNames 天气地点数据依据 CC BY 4.0，具体归属、数据来源及生成脚本见 native-rebuild/ui/assets/sources/GeoNames-China-weather-locations.md。原作者和第三方声明分散在源树 LICENSE、NOTICE、SOURCES 文件；这些声明及原许可全文与对应资源一起提供。

Microsoft Visual Studio、VC Runtime、WinUI、WebView2 以其官方许可及已注明的再分发条件为准。微软再分发清单 https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution 。发布者须使用其有效的软件授权并满足微软的分发条款。

样式一的后续独立排版改进使用已保留的 SIL OFL 1.1 Allura 字体绘制半透明星期背景；使用其合法字体不代表取得旧第三方皮肤的布局或其他字体的再分发授权。
