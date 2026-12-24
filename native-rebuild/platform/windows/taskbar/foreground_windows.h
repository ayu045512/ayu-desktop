#pragma once
#include "core/taskbar/edition_lock.h"
#include "platform/windows/taskbar/capture_overlay.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/control_center/tray_handoff.h"

namespace lume::platform::windows {
namespace compact_shell_focus {
inline bool ExplorerSwitcherClass(const wchar_t* name) {
    return name && (!wcscmp(name,L"ForegroundStaging") || !wcscmp(name,L"MultitaskingViewFrame"));
}
inline bool WindowsSearch(const wchar_t* name, const wchar_t* image, const wchar_t* windowsDirectory) {
    if (!name || !image || !windowsDirectory || !*windowsDirectory ||
        wcscmp(name,L"Windows.UI.Core.CoreWindow")) return false;
    const auto expected=std::wstring(windowsDirectory)+L"\\SystemApps\\Microsoft.Windows.Search_cw5n1h2txyewy\\SearchApp.exe";
    return !_wcsicmp(image,expected.c_str());
}
}  // namespace compact_shell_focus
}  // namespace lume::platform::windows
namespace lume::platform::windows::foreground_windows {
inline bool CompactShellForeground(HWND window) {
    wchar_t name[96]{};
    if (!GetClassNameW(window,name,ARRAYSIZE(name))) return false;
    DWORD pid=0,shell=0;
    GetWindowThreadProcessId(window,&pid);
    if (!pid) return false;
    if (compact_shell_focus::ExplorerSwitcherClass(name)) {
        GetWindowThreadProcessId(GetShellWindow(),&shell);
        return shell && pid==shell;
    }
    if (wcscmp(name,L"Windows.UI.Core.CoreWindow")) return false;
    const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return false;
    wchar_t image[MAX_PATH]{}, windows[MAX_PATH]{};
    DWORD length=ARRAYSIZE(image);
    const bool read=QueryFullProcessImageNameW(process,0,image,&length)!=FALSE;
    CloseHandle(process);
    const auto count=GetWindowsDirectoryW(windows,ARRAYSIZE(windows));
    return read && count && count<ARRAYSIZE(windows) && compact_shell_focus::WindowsSearch(name,image,windows);
}
inline bool GameWindowClass(const wchar_t* name) {
    return !wcscmp(name,L"UnityWndClass") || !wcscmp(name,L"UnrealWindow") ||
        !wcscmp(name,L"UnrealWindowNative") || !wcscmp(name,L"SDL_app") || !wcscmp(name,L"GLFW30");
}
inline bool VisibleApplication(HWND app) {
    if (!app || !IsWindowVisible(app) || IsIconic(app)) return false;
    DWORD cloaked=0;
    return FAILED(DwmGetWindowAttribute(app,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) || !cloaked;
}
inline RECT VisibleBounds(HWND app) {
    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(app,DWMWA_EXTENDED_FRAME_BOUNDS,&bounds,sizeof(bounds))) || IsRectEmpty(&bounds))
        GetWindowRect(app,&bounds);
    return bounds;
}
inline bool FillsWorkArea(HWND app,const RECT& visible,const RECT& work) {
    RECT generous=work;
    const UINT dpi=GetDpiForWindow(app);
    const int seam=MulDiv(2,dpi?static_cast<int>(dpi):96,96);
    InflateRect(&generous,-seam,-seam);
    return !IsRectEmpty(&visible) && window_layer::Covers(visible,generous);
}
inline bool IsCaptureOverlay(HWND app){
    if(!VisibleApplication(app))return false;
    const auto monitor=MonitorFromWindow(app,MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    return monitor&&GetMonitorInfoW(monitor,&info)&&capture_overlay::Matches(app,VisibleBounds(app),info.rcMonitor);
}
inline bool TrueFullscreen(HWND app,const RECT& bounds,const RECT& monitor,bool foreground=false){
    if(IsRectEmpty(&bounds)||!window_layer::Covers(bounds,monitor))return false;
    if(capture_overlay::Matches(app,bounds,monitor))return false;
    const auto style=static_cast<DWORD>(GetWindowLongPtrW(app,GWL_STYLE));
    const bool ordinaryFrame=!(style&WS_POPUP)&&((style&WS_THICKFRAME)||(style&WS_CAPTION)==WS_CAPTION);
    QUERY_USER_NOTIFICATION_STATE state=QUNS_ACCEPTS_NOTIFICATIONS;
    if(foreground&&ordinaryFrame)SHQueryUserNotificationState(&state);
    if(ordinaryFrame&&!window_layer::ExclusiveNotificationState(state))return false;
    return window_layer::ForegroundCoversMonitor(bounds,monitor,IsZoomed(app)!=FALSE,style,state)&&!shell_surface::ShellSurface(app);
}
inline HWND BackgroundMaximized(HMONITOR monitor,const MONITORINFO& info,HWND foreground,
                                bool (*exclude)(HWND)=nullptr, HWND desktop=nullptr,
                                bool includeFullscreen=false,bool includeMaximized=true) {
    struct Scan { HMONITOR monitor; const MONITORINFO* info; HWND foreground,result,desktop; DWORD shellPid; bool (*exclude)(HWND); bool fullscreen,maximized; };
    Scan scan{monitor,&info,foreground,nullptr,desktop,0,exclude,includeFullscreen,includeMaximized};
    GetWindowThreadProcessId(GetShellWindow(),&scan.shellPid);
    EnumWindows([](HWND app,LPARAM param)->BOOL {
        auto& data=*reinterpret_cast<Scan*>(param);
        if (app==data.desktop) return FALSE;
        if(app==data.foreground||MonitorFromWindow(app,MONITOR_DEFAULTTONULL)!=data.monitor||
            !VisibleApplication(app)||(data.exclude&&data.exclude(app)))return TRUE;
        const auto ex=static_cast<DWORD>(GetWindowLongPtrW(app,GWL_EXSTYLE));
        const bool helper=GetWindow(app,GW_OWNER)||(ex&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT));
        if(helper){
            if(data.fullscreen&&capture_overlay::Matches(app,VisibleBounds(app),data.info->rcMonitor)){data.result=app;return FALSE;}
            return TRUE;
        }
        wchar_t name[96]{};
        GetClassNameW(app,name,ARRAYSIZE(name));
        DWORD pid=0; GetWindowThreadProcessId(app,&pid);
        if ((data.shellPid && pid==data.shellPid && shell_surface::ExplorerSurfaceClass(name)) ||
            !wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"Shell_SecondaryTrayWnd") ||
            !wcscmp(name,L"NotifyIconOverflowWindow") || !wcscmp(name,L"#32768")) return TRUE;
        const bool game=GameWindowClass(name);
        const RECT bounds=VisibleBounds(app);
        if(IsRectEmpty(&bounds))return TRUE;
        if(capture_overlay::Matches(app,bounds,data.info->rcMonitor)){
            if(data.fullscreen){data.result=app;return FALSE;}
            return TRUE;
        }
        const bool zoomed=IsZoomed(app)!=FALSE;
        const bool full=TrueFullscreen(app,bounds,data.info->rcMonitor);
        // Normal foreground layouts keep their original policy. In a transient
        // foreground gap, a still-visible fullscreen game must remain protected.
        if(full){
            if(!data.fullscreen)return TRUE;
        }else if(!data.maximized||game||(!zoomed&&!FillsWorkArea(app,bounds,data.info->rcWork)))return TRUE;
        data.result=app; return FALSE;
    },reinterpret_cast<LPARAM>(&scan));
    return scan.result;
}

inline HWND OrdinaryCompactApplication(HWND active, bool isForeground) {
    const auto app=GetAncestor(active,GA_ROOTOWNER);
    if (!VisibleApplication(app) || desktop_level::IsDesktopWidget(app) ||
        (GetWindowLongPtrW(app,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE))) return nullptr;
    const auto monitor=MonitorFromWindow(app,MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor,&info)) return nullptr;
    const auto bounds=VisibleBounds(app);
    if ((!IsZoomed(app)&&!FillsWorkArea(app,bounds,info.rcWork)) ||
        TrueFullscreen(app,bounds,info.rcMonitor,isForeground) || shell_surface::ShellSurface(app)) return nullptr;
    return app;
}
inline bool CompactShellKeepsDock(HWND shellFocus, HWND precedingApp) {
    if (!shellFocus || !precedingApp || OrdinaryCompactApplication(precedingApp,false)!=precedingApp) return false;
    const auto monitor=MonitorFromWindow(precedingApp,MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor,&info)) return false;
    RECT stagingBounds{};
    const bool hasArea=GetWindowRect(shellFocus,&stagingBounds)&&!IsRectEmpty(&stagingBounds);
    auto shellMonitor=hasArea?MonitorFromWindow(shellFocus,MONITOR_DEFAULTTONULL):nullptr;
    if (!shellMonitor && !hasArea) {
        // Explorer sometimes focuses a zero-size ForegroundStaging HWND.
        // Its empty rectangle is not a trustworthy monitor assignment.
        POINT cursor{};
        if (GetSystemMetrics(SM_CMONITORS)==1) shellMonitor=monitor;
        else if (GetCursorPos(&cursor)) shellMonitor=MonitorFromPoint(cursor,MONITOR_DEFAULTTONULL);
    }
    if (shellMonitor!=monitor) return false;
    // Only a real fullscreen surface above the verified prior app can win
    // during staging. A covered fullscreen game lower in z-order cannot.
    return !BackgroundMaximized(monitor,info,shellFocus,nullptr,precedingApp,true,false);
}
// Explorer may leave a hidden/minimized HWND, no HWND, or its taskbar as
// foreground after minimizing the last big window. Holding the previous
// Windows owner then sticks until a desktop click. Reconcile from the actual
// visible windows above the desktop rather than relying on a focus event.
// While a menu is genuinely active, keep its existing ownership.
inline taskbar::DockOwner RecoverTransientFocus(HWND active,bool native,taskbar::DockOwner hold,HWND host){
    using Owner=taskbar::DockOwner;
    if(control_center::tray_handoff::Active(active))return hold;
    const auto thread=GetWindowThreadProcessId(active,nullptr);
    GUITHREADINFO gui{sizeof(gui)};
    if(thread&&GetGUIThreadInfo(thread,&gui)&&(gui.flags&(GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE)))return hold;
    HMONITOR monitor=active?MonitorFromWindow(active,MONITOR_DEFAULTTONULL):nullptr;
    if(!monitor){POINT point{};GetCursorPos(&point);monitor=MonitorFromPoint(point,MONITOR_DEFAULTTOPRIMARY);}
    MONITORINFO info{sizeof(info)};
    if(!monitor||!GetMonitorInfoW(monitor,&info))return hold;
    const auto background=BackgroundMaximized(monitor,info,active,desktop_level::IsDesktopWidget,host,true,native);
    if(!background)return Owner::Dock;
    const auto bounds=VisibleBounds(background);
    if(capture_overlay::Matches(background,bounds,info.rcMonitor))return hold;
    return TrueFullscreen(background,bounds,info.rcMonitor)?Owner::Fullscreen:Owner::Windows;
}
// Native handoff follows a visible work-area window on the active display,
// even when a smaller independent window takes focus in front of it.
inline taskbar::DockOwner NativeHandoff(HWND active,bool native,taskbar::DockOwner hold) {
    using Owner=taskbar::DockOwner;
    const HWND host=desktop_level::Host();
    if(desktop_level::IsDesktopForegroundWindow(active,host))return Owner::Dock;
    if(control_center::tray_handoff::Active(active))return hold;
    if(!VisibleApplication(active))return RecoverTransientFocus(active,native,hold,host);
    wchar_t cls[96]{};GetClassNameW(active,cls,96);
    if(!wcscmp(cls,L"NotifyIconOverflowWindow")||!wcscmp(cls,L"#32768")||
       !wcscmp(cls,L"TopLevelWindowForOverflowXamlIsland"))return hold;
    if(!wcscmp(cls,L"Shell_TrayWnd")||!wcscmp(cls,L"Shell_SecondaryTrayWnd"))
        return RecoverTransientFocus(active,native,hold,host);
    // Clipping UIs can be owned, tool-style, or layered. Use their actual
    // surface (not an ordinary Snipping Tool owner/dialog) for this policy.
    if(IsCaptureOverlay(active))return hold;
    const HWND root=GetAncestor(active,GA_ROOTOWNER);
    const HWND app=VisibleApplication(root)?root:active;
    // A screen-sized input-method helper can temporarily receive focus after
    // Explorer minimizes the last application from its task list. It has no
    // taskbar identity and must not win on geometry alone. Reconcile from
    // actual background applications before checking its work-area/fullscreen
    // bounds. An owned helper still resolves to the genuine root application;
    // explicit app windows and recognized fullscreen games remain protected.
    const auto appEx=static_cast<DWORD>(GetWindowLongPtrW(app,GWL_EXSTYLE));
    wchar_t appClass[96]{}; GetClassNameW(app,appClass,ARRAYSIZE(appClass));
    if ((appEx & (WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE)) && !(appEx & WS_EX_APPWINDOW) &&
        !GameWindowClass(appClass))
        return RecoverTransientFocus(active,native,hold,host);
    const HMONITOR monitor=MonitorFromWindow(app,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    const RECT bounds=VisibleBounds(app);
    if(!monitor||!GetMonitorInfoW(monitor,&info)||IsRectEmpty(&bounds))return RecoverTransientFocus(active,native,hold,host);
    const bool zoomed=IsZoomed(app)!=FALSE;
    if(TrueFullscreen(app,bounds,info.rcMonitor,true))return Owner::Fullscreen;
    if(native&&(zoomed||FillsWorkArea(app,bounds,info.rcWork)))return Owner::Windows;
    if(native&&BackgroundMaximized(monitor,info,active,desktop_level::IsDesktopWidget,host))
        return Owner::Windows;
    if(GetWindowLongPtrW(active,GWL_EXSTYLE)&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE))return RecoverTransientFocus(active,native,hold,host);
    return Owner::Dock;
}
}
