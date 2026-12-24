#pragma once
#include <windows.h>
#include <atomic>
#include <cwchar>

namespace lume::platform::windows::control_center::tray_handoff {
// The tray worker and Dock UI thread share only a short-lived desktop
// interaction, not the popup or a foreign application's preferences.
inline std::atomic<HWND> owner{};
inline std::atomic<ULONGLONG> until{};
inline std::atomic<DWORD> menuThread{};
inline std::atomic<HWND> nativePopup{};
inline void Start(HWND window) {
    nativePopup.store(nullptr);
    menuThread.store(0);
    until.store(GetTickCount64()+1800);
    owner.store(window);
}
inline void Stop(HWND window) {
    if(owner.compare_exchange_strong(window,nullptr)) {
        until.store(0);
        menuThread.store(0);
        nativePopup.store(nullptr);
    }
}
inline void TrackPopup(HWND window,HWND popup) {
    if(owner.load()==window)nativePopup.store(popup);
}
inline bool NativeMenu(HWND window) {
    wchar_t name[16]{};
    return window&&GetClassNameW(window,name,16)&&!std::wcscmp(name,L"#32768");
}
enum class MenuAnchor { Unrelated, AlreadyThere, Reposition };
inline MenuAnchor ClassifyMenuAnchor(RECT bounds,POINT shell,POINT row,LONG margin) {
    const auto byEdge=[margin](LONG p,LONG lo,LONG hi){
        return (p>=lo-margin&&p<=lo+margin)||(p>=hi-margin&&p<=hi+margin);
    };
    const bool shellX=byEdge(shell.x,bounds.left,bounds.right);
    const bool shellY=byEdge(shell.y,bounds.top,bounds.bottom);
    const bool rowX=byEdge(row.x,bounds.left,bounds.right);
    const bool rowY=byEdge(row.y,bounds.top,bounds.bottom);
    // Near an edge of a tall menu is not enough. The opening corner
    // itself must be close to the clicked row, on both axes.
    const LONG tolerance=margin/4;
    const auto close=[tolerance](LONG p,LONG lo,LONG hi){
        return (p>=lo-tolerance&&p<=lo+tolerance)||(p>=hi-tolerance&&p<=hi+tolerance);
    };
    if(close(row.x,bounds.left,bounds.right)&&close(row.y,bounds.top,bounds.bottom))return MenuAnchor::AlreadyThere;
    // Some apps (e.g. Wallpaper Engine) use one axis from Explorer and
    // another from the live cursor when avoiding a work-area edge.
    if((shellX&&(shellY||rowY))||(rowX&&shellY))return MenuAnchor::Reposition;
    return MenuAnchor::Unrelated;
}
inline POINT MenuOrigin(POINT click,RECT work,LONG width,LONG height) {
    // Prefer a corner at the click, flipping before clamping on small and
    // negative-coordinate displays. Keep the pointer off menu commands.
    const auto axis=[](LONG at,LONG low,LONG high,LONG size){
        if(high-low<=size)return low;
        if(at+size+2<=high)return at+2;
        if(at-size-2>=low)return at-size-2;
        return at-low<high-at?low:high-size;
    };
    return {axis(click.x,work.left,work.right,width),axis(click.y,work.top,work.bottom,height)};
}
inline bool MenuActive(HWND foreground, DWORD thread) {
    if(!thread)return false;
    GUITHREADINFO info{sizeof(info)};
    return NativeMenu(foreground)||(GetGUIThreadInfo(thread,&info)&&
        (info.flags&(GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE)));
}
inline bool Active(HWND foreground) {
    const auto window=owner.load();
    if(!window||!IsWindowVisible(window))return false;
    if(auto popup=nativePopup.load()) {
        if(IsWindowVisible(popup)&&NativeMenu(popup))return true;
        nativePopup.compare_exchange_strong(popup,nullptr);
    }
    const auto thread=GetWindowThreadProcessId(foreground,nullptr);
    const auto waiting=GetTickCount64()<until.load();
    auto observedThread=menuThread.load();
    if ((waiting || observedThread==thread)&&MenuActive(foreground,thread)) {
        menuThread.store(thread);
        return true;
    }
    if(!waiting&&observedThread)menuThread.compare_exchange_strong(observedThread,0);
    return waiting;
}
}
