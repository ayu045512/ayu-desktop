#pragma once
#include <windows.h>
#include <cwchar>
#include <string>

namespace lume::platform::windows::taskbar_start_surface {
// Only the Windows-owned Start/Search UI, not arbitrary core-window apps or
// screen-sized overlays. Match the real SystemApps installation, not basename.
inline bool Matches(const wchar_t* cls,const wchar_t* image,const wchar_t* windows) {
    if(!cls||!image||!windows||!*windows||wcscmp(cls,L"Windows.UI.Core.CoreWindow"))return false;
    const std::wstring base=std::wstring(windows)+L"\\SystemApps\\";
    for(const auto* relative:{
        L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy\\StartMenuExperienceHost.exe",
        L"Microsoft.Windows.Search_cw5n1h2txyewy\\SearchApp.exe",
        L"Microsoft.Windows.Cortana_cw5n1h2txyewy\\SearchUI.exe",
        L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy\\SearchHost.exe"})
        if(!_wcsicmp(image,(base+relative).c_str()))return true;
    return false;
}
inline bool Active(HWND foreground) {
    wchar_t cls[96]{};
    if(!foreground||!IsWindowVisible(foreground)||!GetClassNameW(foreground,cls,96)||
       wcscmp(cls,L"Windows.UI.Core.CoreWindow"))return false;
    DWORD pid=0;GetWindowThreadProcessId(foreground,&pid);
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return false;
    wchar_t image[1024]{},windows[MAX_PATH]{}; DWORD count=ARRAYSIZE(image);
    const auto n=GetWindowsDirectoryW(windows,ARRAYSIZE(windows));
    const bool result=n&&n<ARRAYSIZE(windows)&&QueryFullProcessImageNameW(process,0,image,&count)&&
        Matches(cls,image,windows);
    CloseHandle(process);
    return result&&GetForegroundWindow()==foreground;
}
}
