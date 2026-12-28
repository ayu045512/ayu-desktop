param(
    [Parameter(Mandatory=$true)][ValidateSet('PrepareTaskbar','SignFile','VerifyTaskbar')][string]$Phase,
    [string]$Path
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $root 'native-rebuild/tools/signing/Signing-Common.ps1')
. (Join-Path $root 'native-rebuild/tools/signing/Sign-TaskbarPayload.ps1')
if (-not $env:AYU_SIGNING_THUMBPRINT -or -not $env:AYU_TIMESTAMP_URL) { throw 'Trusted code-signing certificate thumbprint and RFC 3161 timestamp URL required.' }
$store=if($env:AYU_CERT_STORE){$env:AYU_CERT_STORE}else{'CurrentUser'}
$context=New-LumeCodeSigningContext -CertificateThumbprint $env:AYU_SIGNING_THUMBPRINT -CertificateStoreLocation $store -TimestampUrl $env:AYU_TIMESTAMP_URL -SignToolPath $env:AYU_SIGNTOOL
$buildRoot=Join-Path $root 'build-artifacts'
if ($Phase -eq 'PrepareTaskbar') {
    $destination=Join-Path $buildRoot 'signed-taskbar'
    New-LumeSignedTaskbarPayload -SourceDirectory (Join-Path $root 'native-rebuild/vendor/taskbar-runtime/2026.1') -DestinationDirectory $destination -Context $context | Out-Host
    Write-Host "Prepared signed taskbar: $destination"
    exit 0
}
if (-not $Path) { throw 'Path is required' }
$resolved=(Resolve-Path -LiteralPath $Path).Path
if (-not $resolved.StartsWith($buildRoot+'\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Signing outside the build output is forbidden' }
Assert-LumeTaskbarOrdinaryPath $resolved
if ($Phase -eq 'VerifyTaskbar') {
    foreach ($file in (Get-LumeTaskbarSigningFiles)) {
        Assert-LumeSignedFile -Path (Join-Path $resolved $file) -Context $context | Out-Host
    }
    exit 0
}
$allowed=@('AyuShell.exe','AyuIconHost.exe','AyuLauncher.exe','AyuCanvasRenderer.exe','AyuGlass.dll','Uninstall.exe','Ayu-Desktop-1.0.2-x64-Setup.exe')
if ((Split-Path -Leaf $resolved) -cnotin $allowed) { throw 'Unknown signing target' }
Invoke-LumeCodeSignFile -Path $resolved -Context $context -Description 'Ayu Desktop' | Out-Host

