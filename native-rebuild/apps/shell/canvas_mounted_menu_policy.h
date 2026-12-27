#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <cwchar>

namespace lume::shell::canvas_renderer {

// A verified desktop child already received a right click. Explorer can
// leave no foreground, a minimized/cloaked former fullscreen app, or its
// taskbar as foreground until the *next* desktop click. None of those
// represents a visible ordinary app that may be raised. Keep the menu
// passive and in the normal band instead of demanding a focus-stealing click.
inline bool MenuAbove(HWND upper, HWND lower) {
    if(!upper||!lower)return false;
    for(HWND w=GetWindow(upper,GW_HWNDNEXT);w;w=GetWindow(w,GW_HWNDNEXT))
        if(w==lower)return true;
    return false;
}
inline bool MenuCloaked(HWND window) {
    DWORD cloaked=0;
    return SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked)))&&cloaked!=0;
}
inline bool MountedMenuForegroundAllowed(HWND host, HWND shell, DWORD shellPid, HWND foreground) {
    if(!host||!IsWindow(host)||!shellPid)return false;
    if(!foreground)return true;
    const auto root=GetAncestor(foreground,GA_ROOT);
    if(!root||!IsWindow(root))return true;
    if(root==host||root==shell)return true;
    if(!IsWindowVisible(root)||IsIconic(root)||MenuCloaked(root))return true;
    DWORD pid=0;
    GetWindowThreadProcessId(root,&pid);
    wchar_t klass[64]{};
    if(pid==shellPid&&GetClassNameW(root,klass,64)&&
       (!wcscmp(klass,L"Shell_TrayWnd")||!wcscmp(klass,L"Shell_SecondaryTrayWnd")))return true;
    return !(GetWindowLongPtrW(root,GWL_EXSTYLE)&WS_EX_TOPMOST)&&MenuAbove(root,host);
}

} // namespace lume::shell::canvas_renderer
