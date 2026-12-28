# 发布流程（1.0.2）

不要上传未经审查或测试的个人安装目录；从干净源码构建，使用新的输出路径。版本号 1.0.2，
Release 标签建议 `v1.0.2-preview.1`，每次公开发布应固定到唯一源码提交，不覆盖已公开同名标签或资产。

## 发布门槛

- 查阅 THIRD-PARTY.md，确认全部再分发许可与对应源码义务。
- 独立构建并运行自动回归，检查 docs/RELEASE-CHECKLIST.md，明确实机未验证场景。
- 检查隐私、安全、源文件收纳与卸载恢复、安装器路径安全及发布源代码。
- 正式签名，验证证书身份、SHA-256 签名和 RFC 3161 时间戳；签名并不能证明无漏洞，也不保证 SmartScreen 立即放行。
- 仅发布已验证的精确文件，由仓库维护者明确批准后在 GitHub Releases 新建发布。

## 可信 Authenticode 签名

需要由受信任的 CA 签发、仍有效且含 Code Signing EKU 的证书，私钥可通过注册的证书存储
提供程序或硬件令牌使用。不要创建/安装自签名根证书冒充发布身份，不要把密码、PFX、私钥上传
仓库。脚本不会导入信任；证书不存在或签名验证失败则立即停止。申请签名服务需经过实际发布者的身份验证。

使用 **PowerShell 7**、安装了 Windows SDK 的构建机。在仓库根目录，准备与签名证书匹配的 RFC 3161
时间戳服务器（来自证书提供商）：

```powershell
$env:AYU_SIGNING_THUMBPRINT = '<40 位证书 SHA-1 指纹（仅用于选取证书）>'
$env:AYU_CERT_STORE = 'CurrentUser' # 也可以显式使用 LocalMachine
$env:AYU_TIMESTAMP_URL = '<证书服务商 RFC 3161 URL>'
# 若 SDK 工具未自动找到，设置 AYU_SIGNTOOL 为受信任 signtool.exe 的绝对路径。
./edition/sign_release.ps1 -Phase PrepareTaskbar
# 新目录必须不存在；签名工具验证固定的原始任务栏二进制后签名副本。
$env:AYU_SIGNED_TASKBAR_SOURCE = (Resolve-Path build-artifacts/signed-taskbar).Path
./edition/run_release_checks.ps1
python edition/package.py build-artifacts/signed-output --sign
if ($LASTEXITCODE -ne 0) { throw 'Signing or packaging failed' }
./edition/test_install_paths.ps1 -Installer build-artifacts/signed-output/Ayu-Desktop-1.0.2-x64-Setup.exe
```

先签名任务栏衍生二进制副本，并重新编译客户端，使其固定到签名后真实内容的摘要；不重新签名
微软运行库、AppX 框架及 WebView2 SDK 文件。打包时签名并验证应用、图标助手、启动器、材质 DLL、
卸载器、安装器后再计算最终校验文件。没有证书时只可用明确的 `--unsigned-test` 选项
创建测试包，不得宣称已签名。CI 不保存证书资料、不会自动签名或发布。
实际签名步骤在获得可用证书后必须实测，不因脚本存在而视作已签名。

签名相关微软参考：https://learn.microsoft.com/windows/win32/seccrypto/signtool

## GitHub Releases 资产

- Ayu-Desktop-1.0.2-x64-Setup.exe（实际测试并核验签名的安装器）
- Ayu-Desktop-1.0.2-source.zip（对应完整源码、第三方许可证、构建命令）
- Ayu-Desktop-1.0.2-SHA256.txt
- docs/RELEASE-1.0.2.md 内容作为发布说明，并如实注明测试范围、已知限制、签名状态。

先草稿、检查文件再正式发布。签名、源代码、文档及检查结果不匹配时不要发布。


## 免费开源签名方案

维护者选择优先申请 SignPath Foundation，具体准备、申请条件和托管签名接入计划见 [SIGNPATH.md](docs/SIGNPATH.md)。未获批前本地签名脚本与 CI 测试不代表已取得基金会证书，也不会自动公开发行。

## 预发行更新版本识别

软件显示版本保持 1.0.2。预发行标签使用 v1.0.2-preview.N（单调增加），本版 CurrentRelease 为 1.0.2.1，对应 v1.0.2-preview.1。正式标签 v1.0.2 排在同版本预发行之后；每次发行前更改对应内部构建标识，勿移动已发布标签。CI 运行 edition/test_rollback.ps1 验证回退。

每次 Release 上传完成后核对 GitHub API 的 digest: sha256 字段与本地 SHA256 一致。更新器仅信任本仓库的版本化安装器 URL 和允许的 HTTPS CDN 跳转，不使用账号凭据，不静默安装。
