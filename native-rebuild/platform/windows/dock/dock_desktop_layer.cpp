#include "platform/windows/dock/dock_desktop_layer.h"
#include "platform/windows/control_center/tray_handoff.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/taskbar/foreground_windows.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/organizer/organizer_text.h"
#include <dwmapi.h>
#include <algorithm>
#include <cwchar>
#include <vector>

namespace lume::platform::windows {
namespace {
thread_local std::vector<DockDesktopLayer*> watchers;
bool TrayForeground(HWND window) {
    if (!window) return false;
    wchar_t name[96]{};
    if (!GetClassNameW(window, name, ARRAYSIZE(name))) return false;
    DWORD pid = 0, shellPid = 0;
    const DWORD tid = GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) {
        if (!wcscmp(name, L"QingyuTrayMenu117") || !wcscmp(name, L"LumeControlCenter") ||
            !wcscmp(name, L"LumeControlCenterPassword")) return true;
        if (!wcscmp(name, L"#32768") && tid) {
            // TrackPopupMenuEx may put focus on the worker's system menu
            // rather than its hidden owner. Do not exempt other popup menus.
            BOOL ownerFound = FALSE;
            EnumThreadWindows(tid, [](HWND candidate, LPARAM data) -> BOOL {
                wchar_t type[40]{};
                if (GetClassNameW(candidate, type, ARRAYSIZE(type)) && !wcscmp(type, L"QingyuTrayMenu117")) {
                    *reinterpret_cast<BOOL*>(data) = TRUE;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ownerFound));
            if (ownerFound) return true;
        }
    }
    GetWindowThreadProcessId(GetShellWindow(), &shellPid);
    if (!shellPid || pid != shellPid) return false;
    constexpr const wchar_t* overflowClasses[] = {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"};
    for (const auto* type : overflowClasses) {
        if (!wcscmp(name, type)) return true;
        if (!wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd")) {
            const HWND overflow = FindWindowW(type, nullptr);
            DWORD cloak = 0;
            if (overflow && IsWindowVisible(overflow) &&
                (!SUCCEEDED(DwmGetWindowAttribute(overflow, DWMWA_CLOAKED, &cloak, sizeof(cloak))) || !cloak)) return true;
        }
    }
    return false;
}

bool OwnOverlay(HWND window) {
    // Do not exempt the whole process: Lume's management/music window must
    // cover the Dock just like a browser or game. Only desktop surfaces and
    // the launchpad's own window family are part of the Dock interaction.
    for (unsigned depth = 0; window && depth < 16; ++depth) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId()) return false;
        if (desktop_level::IsDesktopWidget(window)) return true;
        wchar_t name[64]{};
        if (GetClassNameW(window, name, 64) && (wcscmp(name, lume::window_ids::LaunchpadClass) == 0 ||
            wcscmp(name, lume::window_ids::CollectionPopupClass) == 0)) return true;
        if (const HWND owner = desktop_level::SurfaceOwner(window)) window = owner;
        else window = GetWindow(window, GW_OWNER);
    }
    return false;
}
bool ShellDesktop(HWND window, HWND host, DWORD shellPid) {
    if (window == host) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!shellPid || pid != shellPid) return false;
    wchar_t name[32]{};
    return GetClassNameW(window, name, 32) &&
           (wcscmp(name, L"WorkerW") == 0 || wcscmp(name, L"Progman") == 0);
}
HWND ApplicationCeiling(HWND host, bool desktopForeground) {
    struct Search { HWND host, last; DWORD shellPid; bool desktop; } search{
        host, nullptr, 0, desktopForeground};
    GetWindowThreadProcessId(GetShellWindow(), &search.shellPid);
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        if (result.desktop && window == result.host) return FALSE;
        if (!IsWindowVisible(window) || IsIconic(window) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) ||
            OwnOverlay(window) || ShellDesktop(window, result.host, result.shellPid) ||
            desktop_level::NotificationSink(window)) return TRUE;
        RECT bounds{};
        if (!GetWindowRect(window, &bounds) || IsRectEmpty(&bounds)) return TRUE;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
        // EnumWindows visits top to bottom. The lowest normal application
        // (including its glass/owned popups) is the strict upper boundary.
        result.last = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.last;
}
// Ordinary applications cover a resident Dock through z-order, never SW_HIDE.
// Only the shared foreground fullscreen/exclusive policy suppresses its monitor.
bool FullscreenProtected(HWND bar,bool includeBalancedIdle=true) {
    RECT area{};GetWindowRect(bar,&area);
    return window_layer::enabled && ((includeBalancedIdle&&window_layer::balancedIdle) || window_layer::Protected(area,window_layer::ReadContext()));
}
using foreground_windows::VisibleApplication;
using foreground_windows::VisibleBounds;
using foreground_windows::FillsWorkArea;
constexpr UINT Flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
HWND NextVisible(HWND window) {
    for (window=GetWindow(window,GW_HWNDNEXT);window&&!IsWindowVisible(window);window=GetWindow(window,GW_HWNDNEXT)) {}
    return window;
}
bool OverlayAbove(HWND icons) {
    for (HWND window=GetWindow(icons,GW_HWNDPREV);window;window=GetWindow(window,GW_HWNDPREV))
        if (IsWindowVisible(window) && !(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
            OwnOverlay(window)) return true;
    return false;
}
void Demote(HWND window) {
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        desktop_level::PlacementScope placement(window);
        SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, Flags);
    }
}
}  // namespace

void DockDesktopLayer::Start(HWND icons, HWND bar) {
    Stop();
    icons_ = icons;
    bar_ = bar;
    watchers.push_back(this);
    constexpr DWORD ranges[][2]{{EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND},
        {EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND},
        {EVENT_OBJECT_DESTROY, EVENT_OBJECT_REORDER},
        {EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED},
        {EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE}};
    for (std::size_t i = 0; i < hooks_.size(); ++i)
        hooks_[i] = SetWinEventHook(ranges[i][0], ranges[i][1], nullptr, Event, 0, 0, WINEVENT_OUTOFCONTEXT);
    // The normal path is event-driven, with no per-frame window enumeration.
    // Keep a bounded fallback only if Windows could not install every hook.
    fallback_ = std::find(hooks_.begin(), hooks_.end(), nullptr) != hooks_.end();
    if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
}
void DockDesktopLayer::Stop() {
    if (summoned_) Restore();
    for (auto& hook : hooks_) { if (hook) UnhookWinEvent(hook); hook = nullptr; }
    if (icons_) KillTimer(icons_, FallbackTimer);
    watchers.erase(std::remove(watchers.begin(), watchers.end(), this), watchers.end());
    icons_ = bar_ = nullptr;
    pending_ = covered_ = fallback_ = summoned_ = taskbarMode_ = foregroundLayout_ = gameBlocked_ = keepDesktopDock_ = desktopOnlyDock_ = false;
    gamePrograms_.clear();
    classified_ = layoutApp_ = nullptr; classifiedPid_ = 0;
    knownGame_ = compactShellActive_ = false;
}
void DockDesktopLayer::ConfigureTaskbar(bool enabled, const std::vector<std::string>& games) {
    if (gamePrograms_ != games) {
        gamePrograms_ = games;
        classified_ = nullptr; classifiedPid_ = 0;
    }
    if (taskbarMode_ == enabled) return;
    taskbarMode_ = enabled;
    const bool bypass = enabled || (summoned_ && summonFullscreenBypass_);
    if (icons_) window_layer::SetFullscreenBypass(icons_, bypass);
    if (bar_) window_layer::SetFullscreenBypass(bar_, bypass);
}
bool DockDesktopLayer::UpdateForegroundLayout() {
    compactShellActive_=false;
    const auto reset = [this] { gameBlocked_ = false; layoutApp_ = nullptr; return foregroundLayout_ = false; };
    if (!taskbarMode_) return reset();
    const auto context = window_layer::ReadContext();
    const HWND foreground = context.foreground;
    const bool dockInput = foreground && (foreground==icons_ || foreground==bar_);
    const bool trayInput = foreground && (TrayForeground(foreground) || control_center::tray_handoff::Active(foreground));
    if (!foreground || dockInput || trayInput) {
        // A missing foreground after a fullscreen window vanished is desktop recovery,
        // not evidence that a stale shell fullscreen hint still protects a game.
        if (!foreground&&!VisibleApplication(layoutApp_)) return reset();
        const auto monitor=MonitorFromWindow(bar_,MONITOR_DEFAULTTONULL);
        MONITORINFO info{sizeof(info)};
        if (!monitor || !GetMonitorInfoW(monitor,&info)) return foregroundLayout_;
        if (context.allDisplays || context.exclusive ||
            std::any_of(context.fullscreen.begin(),context.fullscreen.end(),[&](const RECT& display){
                return window_layer::Intersects(display,info.rcMonitor);
            })) {
            gameBlocked_=true;layoutApp_=nullptr;return foregroundLayout_=false;
        }
        if (Blocked()) return false;
        const auto bounds=VisibleApplication(layoutApp_)?VisibleBounds(layoutApp_):RECT{};
        const HWND host=desktop_level::Host();
        const bool valid=!IsRectEmpty(&bounds)&&MonitorFromWindow(layoutApp_,MONITOR_DEFAULTTONULL)==monitor&&
            (!host||!desktop_level::Above(host,layoutApp_))&&
            (IsZoomed(layoutApp_)||FillsWorkArea(layoutApp_,bounds,info.rcWork))&&
            !foreground_windows::TrueFullscreen(layoutApp_,bounds,info.rcMonitor);
        if (valid) {
            if (foreground_windows::BackgroundMaximized(monitor,info,foreground,nullptr,layoutApp_,true,false)) {
                gameBlocked_=true;layoutApp_=nullptr;return foregroundLayout_=false;
            }
            return foregroundLayout_=true;
        }
        if (!foreground) return reset();
        layoutApp_=foreground_windows::BackgroundMaximized(monitor,info,foreground,[](HWND window){
            return OwnOverlay(window)||TrayForeground(window);
        },host);
        return foregroundLayout_=layoutApp_!=nullptr;
    }
    if (foreground_windows::IsCaptureOverlay(foreground)) return foregroundLayout_;
    if ((compactShellIdentity_ ? compactShellIdentity_ : foreground_windows::CompactShellForeground)(foreground)) {
        // A verified switcher/Search cameo does not own the app's work area.
        // Keep only an already presented compact strip for an ordinary,
        // still-visible maximized app; don't resurrect it over a game.
        if (Blocked()) return false;
        if (!foregroundLayout_ || !VisibleApplication(layoutApp_) ||
            !IsWindowVisible(icons_) || !IsWindowVisible(bar_)) return reset();
        const auto monitor=MonitorFromWindow(bar_,MONITOR_DEFAULTTONULL);
        MONITORINFO info{sizeof(info)};
        if (!monitor || !GetMonitorInfoW(monitor,&info) ||
            MonitorFromWindow(layoutApp_,MONITOR_DEFAULTTONULL)!=monitor) return reset();
        const auto bounds=VisibleBounds(layoutApp_);
        if ((!IsZoomed(layoutApp_) && !FillsWorkArea(layoutApp_,bounds,info.rcWork)) ||
            foreground_windows::TrueFullscreen(layoutApp_,bounds,info.rcMonitor)) return reset();
        // If a game really arrived above the prior app during this focus
        // transfer, hide now. Background windows covered by the prior app
        // don't acquire protection simply because the switcher opened.
        if (foreground_windows::BackgroundMaximized(monitor,info,foreground,nullptr,layoutApp_,true,false)) {
            gameBlocked_=true;layoutApp_=nullptr;
            return foregroundLayout_=false;
        }
        compactShellActive_=true;
        return true;
    }
    if (!IsWindowVisible(foreground) || IsIconic(foreground) ||
        desktop_level::IsDesktopForegroundWindow(foreground, desktop_level::Host())) return reset();
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(foreground, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return reset();
    wchar_t foregroundClass[96]{};
    GetClassNameW(foreground, foregroundClass, ARRAYSIZE(foregroundClass));
    DWORD pid = 0, shellPid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    GetWindowThreadProcessId(GetShellWindow(), &shellPid);
    if (window_layer::ShellDesktop(foreground) ||
        (shellPid && shellPid == pid && shell_surface::ExplorerSurfaceClass(foregroundClass))) return reset();
    // A Dock-owned transient popup leaves the underlying app's policy intact.
    if (OwnOverlay(foreground)) {
        if (foregroundLayout_ && !VisibleApplication(layoutApp_)) return reset();
        return foregroundLayout_;
    }
    if (classified_ != foreground || classifiedPid_ != pid) {
        classified_ = foreground;
        classifiedPid_ = pid;
        knownGame_ = !wcscmp(foregroundClass, L"UnityWndClass") || !wcscmp(foregroundClass, L"UnrealWindow") ||
                     !wcscmp(foregroundClass, L"UnrealWindowNative") || !wcscmp(foregroundClass, L"SDL_app") ||
                     !wcscmp(foregroundClass, L"GLFW30");
        if (const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            std::wstring image(32768, L'\0');
            DWORD size = static_cast<DWORD>(image.size());
            if (QueryFullProcessImageNameW(process, 0, image.data(), &size)) {
                image.resize(size);
                const auto path = OrganizerPathKey(OrganizerUtf8(image));
                const auto separator = path.rfind('\\');
                const auto file = path.substr(separator == std::string::npos ? 0 : separator + 1);
                knownGame_ = knownGame_ || std::find(gamePrograms_.begin(), gamePrograms_.end(), path) != gamePrograms_.end() ||
                    path.find("\\steamapps\\common\\") != std::string::npos ||
                    path.find("\\xboxgames\\") != std::string::npos ||
                    path.find("\\riot games\\") != std::string::npos ||
                    (file != "epicgameslauncher.exe" && path.find("\\epic games\\") != std::string::npos &&
                        (path.find("\\binaries\\win64\\") != std::string::npos || path.find("\\fortnite\\") != std::string::npos)) ||
                    file == "robloxplayerbeta.exe";
            }
            CloseHandle(process);
        }
    }
    // No Dock overlay may obscure any real fullscreen application (including
    // standalone players), and recognized games stay protected while windowed.
    const auto monitor = MonitorFromWindow(bar_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    const bool haveMonitor = GetMonitorInfoW(monitor, &info) != FALSE;
    RECT bounds = context.foregroundBounds;
    if (IsRectEmpty(&bounds) &&
        (FAILED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) ||
         IsRectEmpty(&bounds))) GetWindowRect(foreground, &bounds);
    const auto activeMonitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    gameBlocked_ = context.allDisplays || context.exclusive ||
        std::any_of(context.fullscreen.begin(), context.fullscreen.end(), [&](const RECT& display) {
            return !haveMonitor || window_layer::Intersects(display, info.rcMonitor);
        }) ||
        (knownGame_ && (!haveMonitor || IsRectEmpty(&bounds) || window_layer::Intersects(bounds, info.rcMonitor)));
    if (gameBlocked_ || !haveMonitor) {
        layoutApp_ = nullptr;
        return foregroundLayout_ = false;
    }
    if (activeMonitor == monitor && !IsRectEmpty(&bounds) &&
        (IsZoomed(foreground) || FillsWorkArea(foreground,bounds,info.rcWork)))
        layoutApp_ = foreground;
    else {
        // Small tool/document windows do not undo the larger window's Dock
        // layout. Look for the uppermost maximized app still visible here.
        layoutApp_ = foreground_windows::BackgroundMaximized(monitor,info,foreground,[](HWND window){
            return OwnOverlay(window)||TrayForeground(window);
        });
    }
    return foregroundLayout_ = layoutApp_ != nullptr;
}
bool DockDesktopLayer::ReservedAreaClear(const RECT& strip) const {
    // Do not raise the new bar ahead of Explorer moving the maximized
    // content. A custom window that ignores work-area changes must never
    // end up obscured by the Dock either.
    const auto context = window_layer::ReadContext();
    if (!VisibleApplication(layoutApp_)) return true;
    RECT content = context.foreground == layoutApp_ ? context.foregroundBounds : RECT{};
    if (IsRectEmpty(&content)) content=VisibleBounds(layoutApp_);
    RECT overlap{};
    return IsRectEmpty(&content) || !IntersectRect(&overlap, &content, &strip) || overlap.bottom - overlap.top <= 2;
}
void DockDesktopLayer::Request() {
    if (!pending_ && icons_ && (covered_ || IsWindowVisible(icons_) || IsWindowVisible(bar_) || window_layer::WantsDesktop(icons_)))
        pending_ = PostMessageW(icons_, Message, 0, 0) != FALSE;
}
void CALLBACK DockDesktopLayer::Event(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object,
                                      LONG child, DWORD, DWORD) {
    if (event >= EVENT_OBJECT_CREATE) {
        if (object != OBJID_WINDOW || child != CHILDID_SELF) return;
        // F11/borderless transitions can change the same foreground HWND's
        // bounds without a focus or reorder event. Still watch the exact
        // background app that currently justifies the compact layout.
        if (event == EVENT_OBJECT_LOCATIONCHANGE && window != GetForegroundWindow() &&
            std::none_of(watchers.begin(),watchers.end(),[window](const auto* watcher){return watcher->layoutApp_==window;})) return;
        if (IsWindow(window) && window != GetDesktopWindow() && GetAncestor(window, GA_ROOT) != window) return;
        if (OwnOverlay(window)) return;  // our own placements cannot feed back
    } else if (event == EVENT_SYSTEM_FOREGROUND && window && OwnOverlay(window)) {
        // The launchpad (or a widget) taking the foreground does not move any
        // application. A restack here enumerated every window mid-opening and
        // cost the launchpad's first frames; the next real change still lands.
        return;
    }
    for (auto* watcher : watchers)
        if (std::find(watcher->hooks_.begin(), watcher->hooks_.end(), hook) != watcher->hooks_.end())
            watcher->Request();
}
void DockDesktopLayer::KeepDesktopDock(bool resident, bool desktopOnly) {
    if (keepDesktopDock_ != resident) {
        keepDesktopDock_=resident;
        window_layer::KeepVisibleWhenBalancedIdle(icons_,resident);
        window_layer::KeepVisibleWhenBalancedIdle(bar_,resident);
    }
    desktopOnlyDock_=desktopOnly;
    if (desktopOnlyDock_ && summoned_) Restore();
}
void DockDesktopLayer::Place() {
    if (!icons_ || !bar_) return;
    if(foreground_windows::IsCaptureOverlay(GetForegroundWindow())){
        // Keep existing visibility/size and z-order. Raising a Dock here
        // would obscure the capture surface and could change what it sees.
        SetTimer(icons_,FallbackTimer,180,nullptr);return;
    }
    if (Blocked()) {
        summoned_ = summonFullscreenBypass_ = false;
        covered_ = true;
        // Some fullscreen implementations do not report their final bounds.
        // Recover promptly even if both foreground/location events are lost.
        if (gameBlocked_) SetTimer(icons_, FallbackTimer, 240, nullptr);
        else KillTimer(icons_, FallbackTimer);
        for (const HWND window : {icons_, bar_}) {
            if (!IsWindowVisible(window)) continue;
            desktop_level::PlacementScope placement(window);
            SetWindowPos(window, nullptr, 0, 0, 0, 0, Flags | SWP_NOZORDER | SWP_HIDEWINDOW);
        }
        return;
    }
    if (summoned_ && !foregroundLayout_ && !summonFullscreenBypass_ && FullscreenProtected(bar_)) summoned_ = false;
    if (!keepDesktopDock_ && foregroundLayout_ && compactReady_) {
        covered_ = false;
        const HWND foreground = GetForegroundWindow();
        if (compactShellActive_) return; // hold the slot without raising over the switcher/Search
        if (control_center::tray_handoff::Active(foreground)) {
            SetTimer(icons_, FallbackTimer, 180, nullptr);
            // Preserve the existing compact strip slot. Raising it to
            // HWND_TOPMOST can cover the app's just-opened context menu.
            for (const HWND window : {bar_,icons_}) {
                if (!IsWindowVisible(window) && !IsIconic(window))
                    SetWindowPos(window,nullptr,0,0,0,0,Flags|SWP_NOZORDER|SWP_SHOWWINDOW);
            }
            return;
        }
        if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
        else KillTimer(icons_, FallbackTimer);
        const auto topmost = [](HWND window) { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
        if (!IsWindowVisible(icons_) || !IsWindowVisible(bar_) || IsIconic(icons_) || IsIconic(bar_) ||
            !topmost(icons_) || !topmost(bar_) || !desktop_level::Above(icons_,bar_) ||
            (foreground && !OwnOverlay(foreground) && !TrayForeground(foreground) &&
             topmost(foreground) && !desktop_level::Above(icons_, foreground))) {
            for (const HWND window : {bar_, icons_}) if (IsIconic(window)) ShowWindow(window, SW_SHOWNOACTIVATE);
            desktop_level::PlacementPairScope pairPlacement(bar_,icons_);
            auto placement=BeginDeferWindowPos(2);
            if (placement) placement=DeferWindowPos(placement,bar_,HWND_TOPMOST,0,0,0,0,Flags|SWP_SHOWWINDOW);
            if (placement) placement=DeferWindowPos(placement,icons_,HWND_TOPMOST,0,0,0,0,Flags|SWP_SHOWWINDOW);
            if (!placement || !EndDeferWindowPos(placement)) {
                // Retry on the next sample rather than revealing half a pair.
                SetTimer(icons_,FallbackTimer,25,nullptr);
                return;
            }
            desktop_level::KeepOwnedGlassBelow(bar_);
        }
        return;
    }
    if (summoned_) {
        covered_ = false;
        KillTimer(icons_, FallbackTimer);
        for (const HWND window : {bar_, icons_}) {
            desktop_level::PlacementScope placement(window);
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
        }
        desktop_level::KeepOwnedGlassBelow(bar_);
        return;
    }
    if(window_layer::balancedIdle && !taskbarMode_ && !keepDesktopDock_) {
        // The shared foreground watcher resumes every display. An invisible
        // Dock needs neither its own recovery timer nor a desktop Z-order scan.
        KillTimer(icons_,FallbackTimer);
        covered_=true;
        window_layer::Apply(icons_);
        window_layer::Apply(bar_);
        return;
    }
    window_layer::RestoreDesktop(icons_);
    // The bar follows the icon root, including its minimized state. Its
    // application ceiling and visibility are restored as the same pair below.
    if (desktop_level::DesktopForeground() && !window_layer::Suppressed(icons_) && IsIconic(bar_))
        ShowWindow(bar_, SW_SHOWNOACTIVATE);
    if (const bool covered = !taskbarMode_ && FullscreenProtected(bar_,!keepDesktopDock_); covered != covered_) {
        covered_ = covered;
        // Recheck while protected so a missed foreground event cannot leave it hidden.
        if (covered_) SetTimer(icons_, FallbackTimer, 700, nullptr);
        else if (fallback_) SetTimer(icons_, FallbackTimer, 1500, nullptr);
        else KillTimer(icons_, FallbackTimer);
    }
    const bool compactDesktopPath=taskbarMode_&&!foregroundLayout_;
    const auto foreground = (keepDesktopDock_||compactDesktopPath) ? window_layer::ReadContext().foreground : nullptr;
    const HWND verifiedHost=compactDesktopPath?desktop_level::ForegroundIconHost(foreground,nullptr):nullptr;
    const HWND host=verifiedHost?verifiedHost:desktop_level::Host();
    const auto actualDesktop=[host]{
        const auto active=window_layer::ReadContext().foreground;
        return host && desktop_level::ForegroundIconHost(active,nullptr)==host &&
            desktop_level::IsDesktopForegroundWindow(active,host);
    };
    const bool compactDesktop=verifiedHost&&actualDesktop();
    // A desktop interaction can leave the shared Win+D latch set while an
    // ordinary window has already taken focus. Its actual ceiling wins.
    const bool desktopForeground = compactDesktop || (desktop_level::DesktopForeground(host) &&
        (!foreground || desktop_level::IsDesktopForegroundWindow(foreground, host) || OwnOverlay(foreground) ||
         !VisibleApplication(foreground)));
    const HWND ceiling=covered_?nullptr:compactDesktop?desktop_level::ApplicationCeiling(host,true):
        ApplicationCeiling(host,desktopForeground);
    // Explorer destroys many child/IME HWNDs while navigating. A queued
    // destroy event no longer tells us whether its HWND was a top-level app.
    // Reconcile real changes, but never move an already-correct Dock pair:
    // moving its UI-owned bar makes the worker-owned glass follow later.
    if (!covered_ && host && IsWindowVisible(icons_) && IsWindowVisible(bar_) &&
        !IsIconic(icons_) && !IsIconic(bar_) &&
        !(GetWindowLongPtrW(icons_,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
        !(GetWindowLongPtrW(bar_,GWL_EXSTYLE)&WS_EX_TOPMOST) &&
        NextVisible(icons_)==bar_ && desktop_level::Above(bar_,host) &&
        (!ceiling || desktop_level::Above(ceiling,icons_)) && !OverlayAbove(icons_)) {
        const HWND below=NextVisible(bar_);
        if (!below || desktop_level::SurfaceOwner(below)!=bar_)
            desktop_level::KeepOwnedGlassBelow(bar_);
        return;
    }
    // Show or hide only when visibility changes; even an unchanged show can
    // cause Windows to reorder owned input-method windows.
    for (const HWND window : {icons_, bar_}) {
        if ((IsWindowVisible(window)!=FALSE)==!covered_) continue;
        desktop_level::PlacementScope placement(window);
        SetWindowPos(window, nullptr, 0, 0, 0, 0, Flags | SWP_NOZORDER | (covered_ ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    }
    if (covered_) return;
    Demote(icons_);
    Demote(bar_);
    // A raised/rebuilding Explorer host may be above applications. In that
    // inconsistent state prefer being covered by the desktop over covering an
    // application. Missing hosts likewise fall back to the bottom, never TOP.
    HWND anchor = ceiling ? ceiling : (host ? HWND_TOP : HWND_BOTTOM);
    // While the desktop is shown (Win+D, taskbar corner) Explorer holds the
    // foreground and Windows ignores HWND_TOP from this background process:
    // insert right after the window above the desktop host instead.
    if (!ceiling && host && desktopForeground) {
        HWND above = GetWindow(host, GW_HWNDPREV);
        while (above && (above == icons_ || above == bar_ || desktop_level::InDesktopLayer(above)))
            above = GetWindow(above, GW_HWNDPREV);
        // Inserting after a topmost taskbar/overlay promotes an unowned
        // window into its topmost band. The next idle sweep then demotes
        // icons and bar separately, briefly leaving the glass above icons,
        // before promoting them again. Stay in the normal band instead.
        if (above && !(GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) anchor = above;
        // Only topmost windows (the island, the taskbar) above the raised
        // desktop: HWND_TOP would be ignored and the Dock would stay under it.
        // Join the shared placement anchor at the top of the normal band.
        else if (const HWND sibling = desktop_level::desktopPlacementAnchor.AboveHost(host)) anchor = sibling;
    }
    // When lowering the group below an application, move the background and
    // its worker-owned glass first. Lowering icons first exposes the glass
    // above them until the later calls finish (and can capture the icons).
    // Raising the group retains the opposite order below: icons, bar, glass.
    if (anchor != HWND_TOP && anchor != HWND_BOTTOM && desktop_level::Above(icons_, anchor)) {
        desktop_level::PlacementScope placement(bar_);
        if (SetWindowPos(bar_, anchor, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW))
            desktop_level::KeepOwnedGlassBelow(bar_);
    }
    {
        desktop_level::PlacementScope placement(icons_);
        UINT flags = Flags | SWP_SHOWWINDOW;
        if ((ceiling && desktop_level::Above(ceiling, icons_) &&
             (!host || desktop_level::Above(icons_, host))) ||
            (anchor == HWND_TOP && (!GetWindow(icons_, GW_HWNDPREV) ||
             (GetWindowLongPtrW(GetWindow(icons_, GW_HWNDPREV), GWL_EXSTYLE) & WS_EX_TOPMOST))))
            flags |= SWP_NOZORDER;
        // A lower-integrity process cannot insert a window relative to a
        // higher-integrity or protected one: the ceiling or anchor here can be
        // such a window (a system overlay right above the desktop), and the
        // refused call would leave the Dock hidden. Retry against the desktop
        // host, then show it without a z-order request.
        if (compactDesktop) SetWindowPos(icons_,anchor,0,0,0,0,flags);
        else desktop_level::RequestPlacement(icons_,anchor,flags,host);
    }
    {
        desktop_level::PlacementScope placement(bar_);
        SetWindowPos(bar_, icons_, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW);
    }
    // Explorer can report a successful foreign-anchor insertion while both
    // surfaces still sit behind WorkerW. On a verified compact-mode desktop,
    // try the shared same-thread sibling; don't hide or use a higher ceiling.
    if (compactDesktop && !desktop_level::Above(bar_,host)) {
        if (const HWND sibling=desktop_level::desktopPlacementAnchor.AboveHost(host);
            sibling && actualDesktop()) {
            const HWND currentCeiling=desktop_level::ApplicationCeiling(host,true);
            if (desktop_level::Above(sibling,host) &&
                (!currentCeiling || desktop_level::Above(currentCeiling,sibling))) {
                {
                    desktop_level::PlacementScope placement(icons_);
                    SetWindowPos(icons_,sibling,0,0,0,0,Flags|SWP_SHOWWINDOW);
                }
                if (desktop_level::Above(icons_,host)) {
                    desktop_level::PlacementScope placement(bar_);
                    SetWindowPos(bar_,icons_,0,0,0,0,Flags|SWP_SHOWWINDOW);
                }
            }
        }
    }
    desktop_level::KeepOwnedGlassBelow(bar_);
}
bool DockDesktopLayer::Summon(bool allowFullscreen) {
    if (!icons_ || !bar_ || desktopOnlyDock_) return false;
    UpdateForegroundLayout();
    if (Blocked()) { Place(); return false; }
    if (allowFullscreen) {
        if (!window_layer::SetFullscreenBypass(icons_, true)) return false;
        if (!window_layer::SetFullscreenBypass(bar_, true)) {
            window_layer::SetFullscreenBypass(icons_, taskbarMode_);
            return false;
        }
    } else if (!foregroundLayout_ && FullscreenProtected(bar_)) {
        return false;
    }
    summonFullscreenBypass_ = allowFullscreen;
    summoned_ = true;
    covered_ = false;
    KillTimer(icons_, FallbackTimer);
    bool ok = true;
    for (const HWND window : {bar_, icons_}) {
        desktop_level::PlacementScope placement(window);
        ok = SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, Flags | SWP_SHOWWINDOW) != FALSE && ok;
    }
    if (!ok) { Restore(); return false; }
    desktop_level::KeepOwnedGlassBelow(bar_);
    return true;
}
void DockDesktopLayer::Restore() {
    summoned_ = false;
    if (summonFullscreenBypass_) {
        if (bar_) window_layer::SetFullscreenBypass(bar_, taskbarMode_);
        if (icons_) window_layer::SetFullscreenBypass(icons_, taskbarMode_);
        summonFullscreenBypass_ = false;
    }
    Place();
}
}  // namespace lume::platform::windows
