// Explicit manual review executable, never an installer or production entry.
// Uses its own synthetic preferences while the installed shell is stopped.
#include "apps/shell/desktop_application.h"
#include "core/organizer/organizer_store.h"
#include "core/organizer/desktop_organization.h"
#include "core/widget/widget_preferences_store.h"
#include "core/settings/settings_store.h"
#include "core/settings/json_settings_codec.h"
#include "core/calendar/calendar_preferences_store.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using namespace lume;
using Json=nlohmann::json;
namespace fs=std::filesystem;
void Write(const fs::path& path,const std::string& data){
    std::ofstream file(path,std::ios::binary);
    file.write(data.data(),static_cast<std::streamsize>(data.size()));
    if(!file)throw std::runtime_error("Could not write isolated preview preferences");
}
void ColorJpeg(const fs::path& path,BYTE r,BYTE g,BYTE b) {
    using Microsoft::WRL::ComPtr;
    const auto com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);if(FAILED(com))throw std::runtime_error("preview art COM");
    struct End{~End(){CoUninitialize();}} end;
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> props;
    WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateStream(&stream))||FAILED(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE))||
       FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder))||FAILED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))||
       FAILED(encoder->CreateNewFrame(&frame,&props))||FAILED(frame->Initialize(props.Get()))||FAILED(frame->SetSize(64,96))||FAILED(frame->SetPixelFormat(&format)))
        throw std::runtime_error("preview art create");
    std::array<BYTE,64u*96u*3u> data{};
    for(size_t i=0;i<data.size();i+=3){data[i]=b;data[i+1]=g;data[i+2]=r;}
    if(FAILED(frame->WritePixels(96,192,static_cast<UINT>(data.size()),data.data()))||FAILED(frame->Commit())||FAILED(encoder->Commit()))
        throw std::runtime_error("preview art encode");
}
// Bounded POD-only trace retained in this manual fixture, never production
// logging. It records HWND metadata only, not titles, paths or window content.
namespace desktop=platform::windows::desktop_level;
struct TraceEntry {
    const char* stage=nullptr;
    LONGLONG qpc=0;
    ULONGLONG tick=0;
    HWND first=nullptr,second=nullptr,foreground=nullptr;
    DWORD thread=0,firstThread=0,secondThread=0;
    DWORD event=0,generated=0;
    LONG object=0,child=0;
    ULONG_PTR detail=0;
    DWORD firstFlags=0,secondFlags=0;
};
constexpr std::size_t TraceCapacity=65536;
std::array<TraceEntry,TraceCapacity> traceRows{};
std::atomic<std::size_t> traceCount{0};
DWORD WindowFlags(HWND window){
    if(!window)return 0;
    return (IsWindowVisible(window)?1u:0u)|(IsIconic(window)?2u:0u)|
        ((GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)?4u:0u)|
        (GetWindow(window,GW_OWNER)?8u:0u);
}
void CaptureTrace(const char* stage,HWND first,HWND second,DWORD event,DWORD generated,
                  LONG object,LONG child,ULONG_PTR detail){
    const auto index=traceCount.fetch_add(1,std::memory_order_relaxed);
    if(index>=traceRows.size())return;
    auto& row=traceRows[index];
    LARGE_INTEGER counter{};QueryPerformanceCounter(&counter);
    row={stage,counter.QuadPart,GetTickCount64(),first,second,GetForegroundWindow(),
        GetCurrentThreadId(),first?GetWindowThreadProcessId(first,nullptr):0,
        second?GetWindowThreadProcessId(second,nullptr):0,event,generated,object,child,detail,
        WindowFlags(first),WindowFlags(second)};
}
HWND observationHost=nullptr;
HWND observationForeground=nullptr;
void CALLBACK ObserveEvent(HWINEVENTHOOK,DWORD event,HWND window,LONG object,LONG child,DWORD,DWORD generated){
    if(!window||child!=CHILDID_SELF)return;
    const HWND active=GetForegroundWindow();
    if(event==EVENT_SYSTEM_FOREGROUND){
        observationForeground=active;
        if(const HWND host=desktop::ForegroundIconHost(active,nullptr))observationHost=host;
        desktop::Trace("observer.foreground",window,active,event,generated,object,child);
    }else if(event==EVENT_SYSTEM_MINIMIZESTART||event==EVENT_SYSTEM_MINIMIZEEND){
        desktop::Trace("observer.minimize",window,active,event,generated,object,child);
    }else if(desktop::detail::DesktopHostReorder(observationHost,window,event,object,child)){
        desktop::Trace("observer.host-reorder",window,observationHost,event,generated,object,child);
    }else if(event==EVENT_OBJECT_HIDE&&(window==active||window==observationForeground||window==observationHost)){
        desktop::Trace("observer.hide",window,active,event,generated,object,child);
    }
}
HANDLE traceStopEvent=nullptr;
shell::DesktopApplication* traceApplication=nullptr;
void CALLBACK PollPreviewStop(HWND,UINT,UINT_PTR id,DWORD){
    if(traceApplication&&traceStopEvent&&WaitForSingleObject(traceStopEvent,0)==WAIT_OBJECT_0){
        KillTimer(nullptr,id);
        auto* app=traceApplication;traceApplication=nullptr;
        desktop::Trace("preview.stop");app->Exit();
    }
}
class PreviewTrace {
public:
    explicit PreviewTrace(fs::path directory):directory_(std::move(directory)){
        const auto name=L"Local\\AyuLivePreviewStop-"+std::to_wstring(GetCurrentProcessId());
        traceStopEvent=CreateEventW(nullptr,TRUE,FALSE,name.c_str());
        if(!traceStopEvent||GetLastError()==ERROR_ALREADY_EXISTS){
            if(traceStopEvent)CloseHandle(traceStopEvent);
            traceStopEvent=nullptr;throw std::runtime_error("Could not create private preview stop event");
        }
        observationHost=desktop::Host();
        observationForeground=GetForegroundWindow();
        desktop::traceSink=CaptureTrace;
        hooks_[0]=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,ObserveEvent,0,0,WINEVENT_OUTOFCONTEXT);
        hooks_[1]=SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART,EVENT_SYSTEM_MINIMIZEEND,nullptr,ObserveEvent,0,0,WINEVENT_OUTOFCONTEXT);
        hooks_[2]=SetWinEventHook(EVENT_OBJECT_HIDE,EVENT_OBJECT_REORDER,nullptr,ObserveEvent,0,0,WINEVENT_OUTOFCONTEXT);
        desktop::Trace("preview.start",observationHost,observationForeground,0,0,0,0,
            (hooks_[0]?1u:0u)|(hooks_[1]?2u:0u)|(hooks_[2]?4u:0u));
    }
    void Start(shell::DesktopApplication& app){
        traceApplication=&app;timer_=SetTimer(nullptr,0,100,PollPreviewStop);
        if(!timer_)throw std::runtime_error("Could not register preview stop timer");
    }
    ~PreviewTrace(){
        if(timer_)KillTimer(nullptr,timer_);
        traceApplication=nullptr;
        for(const auto hook:hooks_)if(hook)UnhookWinEvent(hook);
        if(traceStopEvent)CloseHandle(traceStopEvent);
        traceStopEvent=nullptr;desktop::traceSink=nullptr;
        try{Flush();}catch(...){}
    }
private:
    void Flush(){
        const auto total=traceCount.load(std::memory_order_relaxed);
        const auto count=(std::min)(total,traceRows.size());
        LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
        std::ofstream out(directory_/L"layer-trace.csv",std::ios::binary);
        out<<"qpcFrequency,"<<frequency.QuadPart<<",stored,"<<count<<",total,"<<total<<"\n";
        out<<"index,qpc,tick,stage,first,second,foreground,thread,firstThread,secondThread,event,generated,ageMs,object,child,detail,firstFlags,secondFlags\n";
        for(std::size_t i=0;i<count;++i){
            const auto& row=traceRows[i];
            if(!row.stage)continue;
            out<<i<<','<<row.qpc<<','<<row.tick<<','<<row.stage<<','
                <<reinterpret_cast<ULONG_PTR>(row.first)<<','<<reinterpret_cast<ULONG_PTR>(row.second)<<','
                <<reinterpret_cast<ULONG_PTR>(row.foreground)<<','<<row.thread<<','<<row.firstThread<<','<<row.secondThread
                <<','<<row.event<<','<<row.generated<<','<<(row.generated?static_cast<DWORD>(row.tick)-row.generated:0)
                <<','<<row.object<<','<<row.child<<','<<row.detail<<','<<row.firstFlags<<','<<row.secondFlags<<'\n';
        }
    }
    fs::path directory_;
    std::array<HWINEVENTHOOK,3> hooks_{};
    UINT_PTR timer_=0;
};
int Run(HINSTANCE instance,bool hidden,bool legacyOnly){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleton=CreateMutexW(nullptr,TRUE,L"Local\\QingyuDesktopShell117");
    if(!singleton)return 2;
    struct Guard{HANDLE handle;~Guard(){ReleaseMutex(handle);CloseHandle(handle);}} lock{singleton};
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        MessageBoxW(nullptr,L"\u8bf7\u5148\u9000\u51fa\u5f53\u524d\u5b89\u88c5\u7684\u963f\u865e\u684c\u9762\uff0c\u518d\u6253\u5f00\u72ec\u7acb\u9884\u89c8\u3002\u4e0d\u4f1a\u66ff\u6362\u539f\u7248\u3002",
            L"\u963f\u865e\u684c\u9762 \u6d4b\u8bd5\u9884\u89c8",MB_OK|MB_ICONINFORMATION);return 3;
    }
    wchar_t exe[32768]{};const DWORD length=GetModuleFileNameW(nullptr,exe,32768);
    if(!length||length>=32768)return 4;
    const auto root=fs::path(exe).parent_path()/L"verification"/L"manual-live-preview"/std::to_wstring(GetCurrentProcessId());
    if(!fs::create_directories(root))return 5;
    const auto path=[&](const char* file){return (root/file).u8string();};
    platform::windows::LocalSettingsFileStore files;
    const auto sample=root/L"SampleFolder";fs::create_directory(sample);
    for(int i=1;i<=4;++i)Write(sample/(L"Example-"+std::to_wstring(i)+L".txt"),"Isolated preview sample. No original user files.");
    // Monitor work area; the test profile uses modest normal-band widgets.
    RECT area{};SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
    POINT top{area.left+32,area.top+50};
    const auto seedWidget=[&](const char* name,widget::Limits limits,int x,int y,int w,int h){
        widget::PreferencesStore store(files,limits);auto p=widget::Defaults(limits);
        p.enabled=!(legacyOnly&&std::string_view(name).substr(0,6)=="canvas");p.placed=true;p.x=x;p.y=y;p.width=w;p.height=h;p.frosted=true;
        if(!store.Save(path(name),widget::Clamped(p,limits)))throw std::runtime_error("Could not seed preview widget");
    };
    seedWidget("performance.json",{400,190,152,152,720,720},top.x+1100,top.y,400,190);
    settings::JsonSettingsCodec clockCodec;settings::SettingsStore clockStore(files,clockCodec);
    settings::SettingsSnapshot clockSeed;clockSeed.clock.enabled=true;clockSeed.clock.style="digitalCard";
    clockSeed.clock.Active().x=top.x+1100;clockSeed.clock.Active().y=top.y+210;
    clockSeed.clock.Active().material=clock::kMaterialFrosted;clockSeed.clock.Active().width=190;clockSeed.clock.Active().height=190;
    if(!clockStore.Save(path("clock.json"),clockSeed))throw std::runtime_error("preview clock seed");
    calendar::CalendarPreferencesStore calendarStore(files);calendar::Preferences calendarSeed;calendarSeed.enabled=true;
    auto* calendarBounds=calendarSeed.Active();calendarBounds->x=top.x+1100;calendarBounds->y=top.y+425;
    calendarBounds->width=400;calendarBounds->height=190;calendarBounds->hasPosition=true;
    calendarSeed.ActiveAppearance().material=calendar::Material::FrostedGlass;
    if(!calendarStore.Save(path("calendar.json"),calendarSeed))throw std::runtime_error("preview calendar seed");
    seedWidget("canvasRing.json",{340,340,240,240,1000,1000},top.x,top.y,280,280);
    seedWidget("canvasSystem.json",{420,152,140,120,1400,700},top.x+306,top.y,420,152);
    seedWidget("canvasContainer.json",{400,280,120,112,1200,1000},top.x+306,top.y+176,160,120);
    Write(root/L"canvasRing.json.apps",R"({"version":1,"apps":["","","","","","","",""]})");
    const auto steam=root/L"SampleSteam",steamApps=steam/L"steamapps",cache=steam/L"appcache"/L"librarycache";
    fs::create_directories(steamApps/L"common"/L"SampleA");fs::create_directories(steamApps/L"common"/L"SampleB");fs::create_directories(cache);
    Write(steam/L"steam.exe","non-executable test fixture");
    Write(steamApps/L"appmanifest_4294967001.acf",R"("AppState" { "appid" "4294967001" "name" "Sample A" "installdir" "SampleA" })");
    Write(steamApps/L"appmanifest_4294967002.acf",R"("AppState" { "appid" "4294967002" "name" "Sample B" "installdir" "SampleB" })");
    ColorJpeg(cache/L"4294967001_library_600x900.jpg",48,84,115);ColorJpeg(cache/L"4294967002_library_600x900.jpg",113,77,46);
    seedWidget("canvasSteam.json",{688,434,300,220,1600,1100},top.x,top.y+330,688,300);
    Write(root/L"canvasSteam.json.games",Json{{"version",2},{"automatic",false},{"folders",Json::array({steam.u8string()})}}.dump());
    seedWidget("canvasGameCover.json",{320,380,140,160,1600,1100},top.x+748,top.y+310,200,280);
    seedWidget("canvasGameCover.instance-1.json",{320,380,140,160,1600,1100},top.x+970,top.y+310,200,280);
    Write(root/L"canvasGameCover.json.gamecover",Json{{"version",2},{"automatic",false},{"folders",Json::array({steam.u8string()})},{"selectedId","4294967001"},{"customCover",""},{"aliases",Json::object()}}.dump());
    Write(root/L"canvasGameCover.instance-1.json.gamecover",Json{{"version",2},{"automatic",false},{"folders",Json::array({steam.u8string()})},{"selectedId","4294967002"},{"customCover",""},{"aliases",Json::object()}}.dump());
    Write(root/L"canvasContainer.json.container",Json{{"version",1},{"name","Preview folder"},{"folder",sample.u8string()},
        {"layout","preview"},{"list",false},{"width",400},{"height",280}}.dump());
    // Only our generated reference files are installed into the organizer.
    organizer::Store organizerStore(files,[](std::string_view value){return std::string(value);});
    auto organizerState=organizer::Defaults();
    if(!organizerState.collections.empty()){
        auto& c=organizerState.collections.front();c.enabled=true;c.bounds=organizer::Bounds{top.x+748,top.y,320,280};c.frosted=true;c.iconScale=90;
        c.title=u8"\u6d4b\u8bd5\u6536\u7eb3\u7bee";
        for(int i=1;i<=4;++i){const auto file=sample/(L"Example-"+std::to_wstring(i)+L".txt");
            const auto normalized=organizer::NormalizeLocalPath(file.u8string());
            if(!normalized)throw std::runtime_error("Invalid preview sample path");
            c.items.push_back({"00000000-0000-0000-0000-00000000000"+std::to_string(i),*normalized,
                organizer::DisplayName(*normalized,organizer::ItemKind::File),organizer::ItemKind::File,false});}
    }
    organizer::SyncGroups(organizerState);
    if(!organizerStore.Save(path("organizer.json"),organizerState))throw std::runtime_error("Could not seed preview organizer");
    dock::Preferences dockSeed;dockSeed.enabled=true;dockSeed.transparent=true;dockSeed.controlCenter=false;dockSeed.lumeVisible=true;
    std::string encoded;if(!dock::Encode(dockSeed,encoded))return 6;
    Write(root/L"dock.json",encoded);
    shell::DesktopApplicationOptions o;
    o.verification=true;o.verificationLiveDesktopLayer=true;o.verificationMountedCanvasRenderer=true;o.verificationLegacyVisualMirror=true;o.startHidden=hidden;o.radialVisible=o.notesVisible=o.minimizeVisible=false;
    o.clockPreferencesPath=path("clock.json");o.calendarPreferencesPath=path("calendar.json");
    o.performancePreferencesPath=path("performance.json");o.pomodoroPreferencesPath=path("pomodoro.json");
    o.countdownPreferencesPath=path("countdown.json");o.momentsPreferencesPath=path("moments.json");
    o.spectrumPreferencesPath=path("spectrum.json");o.almanacPreferencesPath=path("almanac.json");
    o.weatherPreferencesPath=path("weather.json");o.todayTodoPreferencesPath=path("today-todo.json");
    o.dynamicIslandPreferencesPath=path("island.json");o.glassSettingsPath=path("glass-settings.json");
    o.organizerPreferencesPath=path("organizer.json");o.radial.preferencesPath=path("radial.json");o.dock.preferencesPath=path("dock.json");
    o.desktopIconsPreferencesPath=path("desktop-icons.json");o.taskbarPaths.stateFile=path("taskbar.json");
    o.minimizePreferencesPath=path("minimize.json");o.diagnosticsPath=path("diagnostics.json");
    o.wallpaperOptions.root=path("wallpaper");o.applicationSettings.preferencesPath=path("application-settings.json");
    o.applicationSettings.dataDirectory=root.u8string();
    o.updateNotification.statePath=path("update-notification.json");o.accountOptions.storageDirectory=path("account");
    o.musicPreferencesPath=path("music-preferences.json");o.musicBackground.root=path("music-background");o.musicBackground.statePath=path("music-bg.json");
    o.musicAccounts.root=root/"music-accounts";o.musicLibrary.root=root/"music-library";o.musicDesktop.path=path("music-widget.json");
    o.musicFonts.root=root/"music-fonts";o.notesPath=path("notes.json");o.notesWidgetPath=path("notes-widget.json");
    PreviewTrace trace(root);
    shell::DesktopApplication app(instance,std::move(o));
    trace.Start(app);
    return app.Run();
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int){
    const bool legacyOnly=args&&wcscmp(args,L"--legacy-only-layer-check")==0;
    try{return Run(instance,legacyOnly||(args&&wcscmp(args,L"--auto-layer-check")==0),legacyOnly);}catch(const std::exception& error){
        try{
            wchar_t executable[32768]{};
            if(GetModuleFileNameW(nullptr,executable,32768)){
                const auto errorPath=fs::path(executable).parent_path()/L"verification"/L"manual-live-preview"/std::to_wstring(GetCurrentProcessId())/L"preview-error.txt";
                Write(errorPath,error.what());
            }
        }catch(...){}

        MessageBoxW(nullptr,L"\u6d4b\u8bd5\u9884\u89c8\u542f\u52a8\u5931\u8d25\uff0c\u539f\u5b89\u88c5\u548c\u914d\u7f6e\u672a\u4fee\u6539\u3002",
            L"\u963f\u865e\u684c\u9762 \u6d4b\u8bd5\u9884\u89c8",MB_OK|MB_ICONERROR);
        return 7;
    }
}
