param([switch]$SkipBuild)
$ErrorActionPreference='Stop'
Set-Location -LiteralPath (Join-Path $PSScriptRoot '..')
if (-not $SkipBuild) {
    & .\Build.cmd test
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
}
$build = (Resolve-Path 'build-artifacts\hf13').Path
# Explicit non-live release gates. No real game, messenger, taskbar, or user files.
$names = @(
    'lume-taskbar-session-test',
    'lume-taskbar-controller-test',
    'lume-taskbar-runtime-test',
    'lume-taskbar-visibility-test',
    'lume-organizer-model-test',
    'lume-dock-model-test',
    'lume-launchpad-collection-test',
    'lume-ui-integrity-test',
    'lume-diagnostic-report-test',
    'lume-diagnostic-operations-test',
    'lume-diagnostics-collector-test',
    'lume-diagnostic-storage-bounds-test',
    'lume-local-settings-file-store-test',
    'lume-taskbar-pinned-payload-test',
    'lume-island-notification-audio-test',
    'lume-island-reminder-scheduler-test',
    'lume-native-clock-window-test',
    'lume-dynamic-island-test',
    'lume-compatible-material-test',
    'lume-acrylic-background-test',
    'ayu-release-update-test',
    'ayu-update-session-test',
    'lume-update-notification-policy-test',
    'lume-update-notification-session-test',
    'lume-application-settings-update-observer-test',
    'lume-desktop-update-notification-test'
)
$raw = & ctest --test-dir $build --show-only=json-v1
if ($LASTEXITCODE -ne 0) { throw 'CTest discovery failed' }
$registered = ($raw | Out-String | ConvertFrom-Json).tests.name
foreach ($name in $names) { if ($name -notin $registered) { throw "Missing test: $name" } }
$regex = '^(' + ($names -join '|') + ')$'
& ctest --test-dir $build --output-on-failure --no-tests=error --timeout 180 -R $regex
if ($LASTEXITCODE -ne 0) { throw 'CTest release gate failed' }
& (Join-Path $build 'lume-dock-interaction-test.exe') --weixin-routing
if ($LASTEXITCODE -ne 0) { throw 'Messenger routing fixture failed' }
& (Join-Path $build 'lume-dock-interaction-test.exe') --restore-only
if ($LASTEXITCODE -ne 0) { throw 'Window restore fixture failed' }
Write-Host 'PASS: automated release checks'






