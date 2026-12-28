@echo off
setlocal
cd /d "%~dp0"
rem Native x64 toolchain, CMake >= 3.25, Ninja on PATH.
if not defined VCToolsInstallDir (
 for /f "usebackq tokens=*" %%a in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_HOME=%%a"
)
if not defined VCToolsInstallDir call "%VS_HOME%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
where cl >nul || exit /b 1
where cmake >nul || exit /b 1
where ninja >nul || exit /b 1
set "VSLANG=1033"
rem Retain the compiler include-prefix code page established by CMake.
cd native-rebuild
cmake --preset windows-release -DLUME_NOTIFICATION_IDENTITY=OFF -DCMAKE_NINJA_CMCLDEPS_RC=0 "-DLUME_SIGNED_TASKBAR_SOURCE=%AYU_SIGNED_TASKBAR_SOURCE%"
if errorlevel 1 exit /b 1
set "TEST_TARGETS="
if /i "%~1"=="test" set "TEST_TARGETS=lume-taskbar-session-test lume-taskbar-controller-test lume-taskbar-runtime-test lume-taskbar-visibility-test lume-organizer-model-test lume-organizer-motion-test lume-organizer-collapse-test lume-dock-model-test lume-dock-context-menu-test lume-desktop-dock-settings-test lume-desktop-application-test lume-frame-clock-test lume-dock-interaction-test lume-launchpad-collection-test lume-ui-integrity-test lume-diagnostic-report-test lume-diagnostic-operations-test lume-diagnostics-collector-test lume-diagnostic-storage-bounds-test lume-local-settings-file-store-test lume-taskbar-payload-test lume-organizer-session-test lume-organizer-desktop-test lume-radial-window-test lume-organizer-interaction-test lume-organizer-icon-host-test lume-dock-application-layer-test lume-live-desktop-interaction-test lume-window-layer-policy-test lume-native-widget-window-test lume-desktop-dynamic-island-test lume-desktop-island-notifications-test lume-island-notification-audio-test lume-island-reminder-scheduler-test lume-dynamic-island-test lume-native-clock-window-test lume-widget-menu-font-test lume-clock-interaction-test lume-manager-startup-performance-test lume-compatible-material-test lume-acrylic-background-test ayu-release-update-test ayu-update-session-test lume-update-notification-policy-test lume-update-notification-session-test lume-application-settings-update-observer-test lume-desktop-update-notification-test lume-canvas-widgets-test ayu-canvas-renderer-test lume-widget-instances-test lume-widget-preferences-test lume-widget-display-restore-test lume-material-studio-shader-test lume-canvas-theme-host-test lume-whats-new-session-test lume-weather-session-test lume-spectrum-session-test lume-spectrum-capture-test"
cmake --build --preset windows-release -j 5 --target LumeShell LumeIconHost LumeLauncher %TEST_TARGETS%
exit /b %errorlevel%



