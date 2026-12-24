#pragma once
#include <windows.h>
#include <cwchar>
#include <string>
#include <string_view>
#include <algorithm>
#include <cwctype>

namespace lume::platform::windows::capture_overlay {
inline bool HasCaptureClass(const wchar_t* name){
    if(!name||!*name)return false;
    std::wstring lower(name);
    std::transform(lower.begin(),lower.end(),lower.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
    for(const auto* tag:{L"screenshot",L"screenclipping",L"captureoverlay",L"screencapture",L"clipoverlay"})
        if(lower.find(tag)!=std::wstring::npos)return true;
    return false;
}
inline bool QtCaptureClass(const wchar_t* name){
    if(!name)return false;
    const std::wstring_view cls(name),tail=L"QWindowIcon";
    if(cls.size()<=2+tail.size()||cls.substr(0,2)!=L"Qt"||cls.substr(cls.size()-tail.size())!=tail)return false;
    const auto version=cls.substr(2,cls.size()-2-tail.size());
    return std::all_of(version.begin(),version.end(),[](wchar_t c){return c>=L'0'&&c<=L'9';});
}
inline bool Shape(const wchar_t* image,const RECT& bounds,const RECT& monitor,DWORD style,
    DWORD exStyle=0,const wchar_t* cls=nullptr){
    if(!image||IsRectEmpty(&bounds)||IsRectEmpty(&monitor)||
       bounds.left>monitor.left||bounds.top>monitor.top||bounds.right<monitor.right||bounds.bottom<monitor.bottom)return false;
    const auto* name=image;for(auto p=image;*p;++p)if(*p==L'\\'||*p==L'/')name=p+1;
    const auto named=[name](const wchar_t* wanted){return !_wcsicmp(name,wanted);};
    const bool framed=!(style&WS_POPUP)&&((style&WS_THICKFRAME)||(style&WS_CAPTION)==WS_CAPTION);
    if(named(L"SnippingTool.exe")||named(L"ScreenClippingHost.exe")||named(L"ScreenSketch.exe"))return !framed;
    if(!EqualRect(&bounds,&monitor)||!(style&WS_POPUP)||(style&WS_CAPTION)||(exStyle&WS_EX_TOPMOST)==0)return false;
    const bool specific=HasCaptureClass(cls);
    // The observed Win32 messenger surface is a topmost exact-screen Qt
    // popup. Never classify a framed or in-window messenger video by name.
    if(named(L"Weixin.exe")||named(L"WeChat.exe")||named(L"QQ.exe")||named(L"TIM.exe"))
        return specific||QtCaptureClass(cls);
    for(const auto* tool:{L"QQScreenShot.exe",L"Snipaste.exe",L"PixPin.exe",L"ShareX.exe",L"Greenshot.exe",
        L"Flameshot.exe",L"Lightshot.exe",L"PicPick.exe",L"Screenpresso.exe",L"Snagit.exe",L"SnagitCapture.exe"})
        if(named(tool))return true;
    return specific;
}
inline bool Matches(HWND app,const RECT& bounds,const RECT& monitor){
    if(!app||IsRectEmpty(&bounds)||IsRectEmpty(&monitor)||
       bounds.left>monitor.left||bounds.top>monitor.top||bounds.right<monitor.right||bounds.bottom<monitor.bottom)return false;
    DWORD pid=0;GetWindowThreadProcessId(app,&pid);if(!pid)return false;
    const auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return false;
    wchar_t image[MAX_PATH]{},cls[128]{};DWORD size=ARRAYSIZE(image);
    GetClassNameW(app,cls,ARRAYSIZE(cls));
    const bool detected=QueryFullProcessImageNameW(process,0,image,&size)&&
        Shape(image,bounds,monitor,static_cast<DWORD>(GetWindowLongPtrW(app,GWL_STYLE)),
            static_cast<DWORD>(GetWindowLongPtrW(app,GWL_EXSTYLE)),cls);
    CloseHandle(process);return detected;
}
}