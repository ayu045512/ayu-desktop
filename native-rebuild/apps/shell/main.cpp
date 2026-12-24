#include <windows.h>
#include <filesystem>
#include "apps/shell/desktop_application.h"
int RunShell(int argc, wchar_t** argv) {
    (void)argc; (void)argv;
#ifdef LUME_NATIVE_TESTING
    return 0;
#else
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    return RunDesktopApplication(GetModuleHandleW(nullptr));
#endif
}
#ifndef LUME_NATIVE_TESTING
namespace {
lume::shell::DesktopApplication* probe=nullptr;
ULONGLONG limit=0, firstReady=0;
bool passed=false, requireOrganizer=false;
void CALLBACK CheckStartup(HWND,UINT,UINT_PTR timer,DWORD) {
    if(!probe)return;
    const auto now=GetTickCount64();
    const bool ready=probe->ManagerReady() && (!requireOrganizer || probe->OrganizerRunningForStartupProbe());
    if(!ready)firstReady=0;
    else if(!firstReady)firstReady=now;
    if((ready && (!requireOrganizer || now-firstReady>=1500)) || now>=limit){
        passed=ready && (!requireOrganizer || now-firstReady>=1500);
        KillTimer(nullptr,timer);
        probe->Exit();
    }
}
int StartupTest(bool seeded){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    lume::shell::DesktopApplicationOptions settings;
    settings.verification=true;
    settings.startupProbe=true;
    requireOrganizer=seeded;
    if(seeded){
        std::wstring executable(32768,L'\0');
        const auto n=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
        if(!n || n>=executable.size())return 15;
        executable.resize(n);
        const auto data=std::filesystem::path(executable).parent_path()/L"Data";
        const auto organizer=data/L"organizer-preferences.json";
        if(!std::filesystem::is_regular_file(organizer))return 16;
        settings.organizerPreferencesPath=organizer.u8string();
        settings.dock.preferencesPath=(data/L"dock-preferences.json").u8string();
        settings.glassSettingsPath=(data/L"glass-settings.json").u8string();
        settings.applicationSettings.preferencesPath=(data/L"application-settings.json").u8string();
        settings.radialVisible=settings.notesVisible=settings.minimizeVisible=false;
    }
    lume::shell::DesktopApplication app(GetModuleHandleW(nullptr),std::move(settings));
    probe=&app;limit=GetTickCount64()+30000;
    const auto timer=SetTimer(nullptr,0,100,CheckStartup);
    if(!timer)return 11;
    const auto code=app.Run();probe=nullptr;
    KillTimer(nullptr,timer);
    return passed&&code==0?0:12;
}
}
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR args, int) {
    const bool seeded=args&&lstrcmpA(args,"--ayu-startup-profile-test")==0;
    const bool test=seeded||(args&&lstrcmpA(args,"--ayu-startup-test")==0);
    try {return test?StartupTest(seeded):RunShell(0,nullptr);}
    catch(const std::exception& e) {
        if(test)return 13;
        std::wstring msg=L"启动出错，请保留 Data 文件夹并重新运行覆盖修复包。\n\n";
        const int n=MultiByteToWideChar(CP_UTF8,0,e.what(),-1,nullptr,0);
        if(n>1&&n<2048){
            std::wstring details(static_cast<size_t>(n),0);
            MultiByteToWideChar(CP_UTF8,0,e.what(),-1,details.data(),n);
            msg+=details;
        }
        MessageBoxW(nullptr,msg.c_str(),L"阿虞桌面 · 启动失败",MB_OK|MB_ICONERROR);return 14;
    }
}
#endif
