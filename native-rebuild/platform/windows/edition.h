#pragma once
#include <cwchar>
#include <atomic>
#include <windows.h>
namespace lume::edition {
inline constexpr UINT Refresh = WM_APP + 0x688;
inline constexpr unsigned LaunchpadScope = 0x4c504144u;
inline std::atomic_bool launch{false}, widgets{false};
inline std::atomic_uint launchAlpha{87}, widgetAlpha{81}, blur{72};
inline constexpr wchar_t Key[] = L"Software\\QingyuDesktop\\Appearance";
inline unsigned Read(const wchar_t* name, unsigned fallback, unsigned maximum=100) {
    DWORD bytes=sizeof(DWORD), value=0;
    return RegGetValueW(HKEY_CURRENT_USER,Key,name,RRF_RT_REG_DWORD,nullptr,&value,&bytes)==ERROR_SUCCESS &&
        value<=maximum ? value : fallback;
}
inline bool Write(const wchar_t* name, DWORD value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER,Key,name,REG_DWORD,&value,sizeof(value))==ERROR_SUCCESS;
}
inline std::atomic_bool compat{false};
// Both selectable glass materials are composited translucent panes on every supported OS.
inline bool DrawnGlass(bool){return true;}
inline constexpr wchar_t SurfaceKey[]=L"AyuDesktop.MaterialMode";
inline void Pane(HWND hwnd,bool acrylic,bool frosted){
    if(!hwnd)return;
    const auto value=static_cast<ULONG_PTR>(acrylic?0:frosted?1:2);
    if(reinterpret_cast<ULONG_PTR>(GetPropW(hwnd,SurfaceKey))==value)return;
    if(value)SetPropW(hwnd,SurfaceKey,reinterpret_cast<HANDLE>(value));else RemovePropW(hwnd,SurfaceKey);
}
inline void Load() {
    wchar_t build[24]{};DWORD bytes=sizeof(build);
    if(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",L"CurrentBuildNumber",
        RRF_RT_REG_SZ,nullptr,build,&bytes)==ERROR_SUCCESS)compat=wcstoul(build,nullptr,10)<22000;

    launch=Read(L"Launch",1,1)!=0; widgets=Read(L"Widgets",1,1)!=0;
    launchAlpha=Read(L"LaunchAlpha",87); widgetAlpha=Read(L"WidgetAlpha",81);
    blur=Read(L"Blur",72);
}
inline BOOL CALLBACK RefreshOne(HWND window, LPARAM) {
    DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);
    if(pid==GetCurrentProcessId()) PostMessageW(window,Refresh,0,0);
    return TRUE;
}
inline void RefreshWindows() {
    EnumThreadWindows(GetCurrentThreadId(),RefreshOne,0);
}
}
