# 音乐页资源来源

- 旧版森林封面取自原项目的壁纸动态画面。因未核实该资源的再分发许可，阿虞 1.0.0 改为独立绘制的抽象静态背景。保留 forest.webp 资源路径和 1920×1078 尺寸兼容开发页面和回退行为。生成代码为 tools/generate-ayu-release-art.py，按项目 AGPL-3.0 提供。无旧照片像素或视频。
- music-icons.js 由参考工程的 lucide-react 导出 SVG，保留图标路径、24×24 viewBox、2px 描边及圆端点。许可见 lucide-LICENSE.txt。构建提取脚本 tools/extract-music-reference.mjs。原项目的 Folia 源码及相应 AGPL、第三方许可仍在源码分发中。
- 独立音乐播放器不进入阿虞生产包；桌面媒体会话控制等现有功能不受其停用影响。
