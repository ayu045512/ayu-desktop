#include "apps/shell/desktop_application.h"
#include "apps/shell/glass_settings_session.h"
#include "platform/windows/material/glass_scope.h"
#include "core/organizer/organizer_store.h"
#include "core/organizer/desktop_organization.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
#include <filesystem>
#include <cmath>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

namespace {
using namespace lume;
using Json=nlohmann::json;
bool passed=true;
void Check(bool value,const char* message) {
    if(!value){passed=false;std::cerr<<"FAIL: "<<message<<'\n';}
}
Json Read(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    if(!file)return Json(nullptr);
    return Json::parse(file,nullptr,false);
}
struct Probe {
    shell::DesktopApplication* app=nullptr;
    ULONGLONG deadline=0,doneAt=0;
    Json theme;
    Json outline,independent,variant;
    bool sawIndependentClock=false;
    std::map<std::string,Json> latest;
    void Message(const std::wstring& raw) {
        const auto message=Json::parse(raw,nullptr,false);
        if(!message.is_object()||!message.contains("type")||!message["type"].is_string())return;
        const auto type=message["type"].get<std::string>();
        latest[type]=message;
        if(type=="settings"&&message.contains("clock")&&message["clock"].value("material","")=="acrylic"&&!message["clock"].value("enabled",true))sawIndependentClock=true;
        if(type!="glass-settings-state"||!message.contains("theme")||message["theme"].is_null()||!message.contains("variants"))return;
        if(message["theme"].value("preset",0)!=2)return;
        const auto clockVariant=message["variants"].value("clock",false);
        const auto clockColor=message["components"]["clock"].value("acrylicColor",0u);
        if(message["outline"].value("mode",0)==0&&clockVariant)theme=message;
        if(message["outline"].value("mode",0)==1&&clockVariant&&clockColor==3368601u)outline=message;
        if(message["outline"].value("mode",0)==1&&!clockVariant&&clockColor==1056816u)independent=message;
        if(message["outline"].value("mode",0)==1&&clockVariant&&clockColor==1056816u&&independent.is_object()) {variant=message;if(!doneAt)doneAt=GetTickCount64();}
    }
    void Tick() {
        const auto now=GetTickCount64();
        if(doneAt&&now-doneAt>=200){app->Exit();return;}
        if(now>=deadline){Check(false,"global theme/outline manager lifecycle deadline");app->Exit();}
    }
};
Probe* active=nullptr;
void CALLBACK Tick(HWND,UINT,UINT_PTR,DWORD){if(active)active->Tick();}
}
int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr,executable,32768);
    const auto root=std::filesystem::path(executable).parent_path()/"verification"/"canvas-theme-host"/std::to_wstring(GetCurrentProcessId());
    std::filesystem::create_directories(root);
    const auto path=[&](const char* filename){return (root/filename).u8string();};
    shell::DesktopApplicationOptions o;
    o.verification=true;o.startupProbe=true;o.radialVisible=true;o.notesVisible=true;o.minimizeVisible=false;
    o.clockPreferencesPath=path("clock.json");
    o.calendarPreferencesPath=path("calendar.json");
    o.performancePreferencesPath=path("performance.json");
    o.pomodoroPreferencesPath=path("pomodoro.json");
    o.countdownPreferencesPath=path("countdown.json");
    o.momentsPreferencesPath=path("moments.json");
    o.spectrumPreferencesPath=path("spectrum.json");
    o.almanacPreferencesPath=path("almanac.json");
    o.weatherPreferencesPath=path("weather.json");
    o.todayTodoPreferencesPath=path("today-todo.json");
    o.dynamicIslandPreferencesPath=path("island.json");
    o.glassSettingsPath=path("glass-settings.json");
    o.organizerPreferencesPath=path("organizer.json");
    o.radial.preferencesPath=path("radial.json");
    o.dock.preferencesPath=path("dock.json");
    o.desktopIconsPreferencesPath=path("desktop-icons.json");
    o.taskbarPaths.stateFile=path("taskbar.json");
    o.minimizePreferencesPath=path("minimize.json");
    o.diagnosticsPath=path("diagnostics.json");
    o.wallpaperOptions.root=path("wallpaper");
    o.applicationSettings.preferencesPath=path("application-settings.json");
    o.updateNotification.statePath=path("update-notification.json");
    o.accountOptions.storageDirectory=path("account");
    o.musicPreferencesPath=path("music-preferences.json");
    o.musicBackground.root=path("music-background");o.musicBackground.statePath=path("music-bg.json");
    o.musicAccounts.root=root/"music-accounts";o.musicLibrary.root=root/"music-library";
    o.musicDesktop.path=path("music-widget.json");o.musicFonts.root=root/"music-fonts";
    o.notesPath=path("notes.json");o.notesWidgetPath=path("notes-widget.json");
    // Never create desktop organizer windows nor discover user desktop items:
    // seed its isolated collections explicitly disabled, verification disables
    // the automatic desktop source.
    platform::windows::LocalSettingsFileStore fixtureFiles;
    organizer::Store organizerStore(fixtureFiles,[](std::string_view value){return std::string(value);});
    auto organizerFixture=organizer::DesktopDefaults();
    for(auto& collection:organizerFixture.collections){collection.enabled=false;collection.items.clear();}
    organizer::SyncGroups(organizerFixture);
    Check(organizerStore.Save(o.organizerPreferencesPath,organizerFixture),"seed disabled isolated organizer");
    if(!passed)return 1;
    Probe probe;
    o.onMessage=[&](const std::wstring& message){probe.Message(message);};
    o.readyScript=LR"JS((()=>{
      let stage=0;
      chrome.webview.addEventListener('message',event=>{
        const message=event.data;
        if(message?.type!=='glass-settings-state')return;
        const clock=message.components?.clock,variants=message.variants;
        if(stage===0&&message.theme===null&&clock?.acrylicColor===1056816){
          stage=1;
          const theme={version:1,scope:'glass-settings',action:'theme',preset:2,material:'blur-glass',color:3368601,saturation:100,brightness:100,transparency:40,detail:88,parameters:{blurGlassOpacity:0.31,blurGlassSoftness:74,blurGlassBrightness:63,blurGlassRed:101,blurGlassGreen:135,blurGlassBlue:179}};
          for(const softness of [69,71])chrome.webview.postMessage({...theme,parameters:{...theme.parameters,blurGlassSoftness:softness},final:false});
          chrome.webview.postMessage({...theme,final:true});
        } else if(stage===1&&message.theme?.preset===2&&variants?.clock===true&&clock?.acrylicColor===3368601&&clock?.blurGlassSoftness===74){
          stage=2;
          chrome.webview.postMessage({version:1,scope:'glass-settings',action:'outline',mode:1,colorA:1193046,colorB:5614165});
        } else if(stage===2&&message.outline?.mode===1&&variants?.clock===true){
          stage=3;
          chrome.webview.postMessage('v1|clock|material|acrylic');
        } else if(stage===3&&variants?.clock===false&&clock?.acrylicColor===1056816){
          stage=4;
          chrome.webview.postMessage({version:1,scope:'glass-settings',action:'variant',component:'clock',blurGlass:true});
        }
      });
      chrome.webview.postMessage({version:1,scope:'glass-settings',action:'set',component:'clock',key:'acrylicColor',value:1056816,final:true});
    })();)JS";
    int result=1;
    {
        shell::DesktopApplication app(GetModuleHandleW(nullptr),std::move(o));
        probe.app=&app;probe.deadline=GetTickCount64()+30000;active=&probe;
        const auto timer=SetTimer(nullptr,0,50,Tick);Check(timer!=0,"fixture lifecycle timer");
        if(timer){result=app.Run();KillTimer(nullptr,timer);}
        active=nullptr;
    }
    Check(result==0&&probe.doneAt!=0,"manager receives real native theme and outline replies and exits");
    Check(probe.theme.is_object()&&probe.outline.is_object()&&probe.independent.is_object()&&probe.variant.is_object(),"global theme, outline, individual material and variant native replies received");
    if(probe.theme.is_object()&&probe.outline.is_object()){
        Check(probe.theme.value("themeApplied",false)&&probe.outline.value("themeApplied",false)&&probe.outline.value("saved",false),
            "all component mode handlers succeed and persist");
        Check(probe.theme["theme"]==probe.outline["theme"]&&probe.theme["components"]==probe.outline["components"]&&
              probe.outline["outline"].value("mode",0)==1,"outline cannot modify the global material or palette");
        for(const auto& color:probe.outline["components"].items())
            Check(color.value().value("acrylicColor",0u)==3368601u,"all named material scopes adopt palette");
        for(const auto& v:probe.outline["variants"].items())Check(v.value()==true,"all scopes use actual global diffuse variant");
        for(const auto& values:probe.outline["components"].items())
            Check(values.value().value("blurGlassOpacity",0.)==0.31&&values.value().value("blurGlassSoftness",0)==74&&values.value().value("blurGlassBrightness",0)==63&&values.value().value("blurGlassRed",0)==101,
                  "specialized global controls propagate to all native material scopes");
    }
    if(probe.independent.is_object()&&probe.variant.is_object()){
        Check(probe.sawIndependentClock&&probe.independent["variants"].value("clock",true)==false&&probe.independent["variants"].value("calendar",false)==true&&
            probe.independent["components"]["clock"].value("acrylicColor",0u)==1056816u,"actual native individual acrylic mode restores independent palette without changing others");
        Check(probe.independent["components"]["calendar"]==probe.outline["components"]["calendar"]&&probe.variant["components"]["calendar"]==probe.outline["components"]["calendar"],"other component's global style remains unchanged");
        Check(probe.variant["variants"].value("clock",false)&&probe.variant["theme"]==probe.outline["theme"]&&probe.variant["outline"]==probe.outline["outline"],"individual new blur mode round trip preserves independent theme and outline");
    }
    const auto canvas=probe.latest.find("canvas-state");
    if(canvas==probe.latest.end())Check(false,"canvas state posted");
    else{
        const auto items=canvas->second["items"];
        Check(items.is_array()&&items.size()==5,"all five canvas widgets posted");
        for(const auto& item:items){
            Check(item.value("material","")=="frosted-glass"&&!item.value("enabled",true)&&!item.value("running",true),"new component mode changed without activation");
            const auto file=Read(root/(item.value("id",std::string{})+".json"));
            Check(file.is_object()&&file.value("material","")=="frosted-glass"&&!file.value("enabled",true),"new component material persisted in isolated profile");
        }
    }
    const auto clock=probe.latest.find("settings");
    if(clock==probe.latest.end()||!clock->second.contains("clock"))Check(false,"old Clock state posted");
    else Check(clock->second["clock"].value("material","")=="frosted-glass"&&!clock->second["clock"].value("enabled",true),"existing Clock material changed without activation");
    const auto oldWidget=Read(root/"performance.json");
    Check(oldWidget.is_object()&&oldWidget.value("material","")=="frosted-glass"&&!oldWidget.value("enabled",true),"existing widget mode persisted without activation");
    const auto settings=Read(root/"glass-settings.json");
    Check(settings.is_object()&&settings["outline"].value("mode",0)==1&&settings["theme"].value("preset",0)==2,"theme and outline durable on disk");
    if(settings.is_object()&&settings.contains("components")){
        const auto clockSettings=settings["components"]["clock"];
        Check(clockSettings.value("blurGlassEnabled",false)&&clockSettings.value("acrylicColor",0u)==1056816u&&!clockSettings.contains("themeOverlay"),"individual blur variant and formerly independent acrylic parameters persist without global overlay");
        Check(settings["components"]["calendar"].contains("themeOverlay"),"untouched calendar remains in global theme after individual mode switch");
        Check(settings["theme"]["parameters"].value("blurGlassBrightness",0)==63&&settings["components"]["calendar"]["themeOverlay"].value("blurGlassSoftness",0)==74,
            "global specialized material parameters survive persisted host state");
    }
    // The runtime renderer inherits the kind when a slot is absent. Check
    // explicit independent defaults before the base is edited, then reload.
    {
        namespace scopes=platform::windows::glass_scope;
        const auto base=scopes::CanvasGameCover,second=scopes::ForInstance(base,1);
        auto selected=base;
        const auto ownPath=path("cover-independent-glass.json");
        shell::GlassSettingsSession glass(ownPath);glass.Restore();
        glass.SetResolver([&](uint32_t kind){return kind==base?selected:kind;});
        glass.CopyIndependentScope(base,second);Check(glass.Flush(),"game cover instance defaults persisted");
        const auto set=[&](double value){
            const auto json=Json{{"version",1},{"scope","glass-settings"},{"action","set"},
                {"component","canvasGameCover"},{"key","refFactor"},{"value",value},{"final",true}}.dump();
            const auto reply=glass.Handle(std::wstring(json.begin(),json.end()));
            Check(reply.has_value(),"game cover instance parameter accepted");
        };
        const auto value=[&]{return Json::parse(glass.State())["components"]["canvasGameCover"].value("refFactor",0.);};
        set(2.1);Check(std::abs(value()-2.1)<.015,"base cover changed");
        selected=second;Check(std::abs(value()-1.4)<.015,"second independent default never inherits later base change");
        set(2.8);Check(std::abs(value()-2.8)<.015,"second cover can edit its own parameter");
        selected=base;Check(std::abs(value()-2.1)<.015,"second edit leaves first intact");
        shell::GlassSettingsSession restored(ownPath);restored.Restore();restored.SetResolver([&](uint32_t kind){return kind==base?selected:kind;});
        selected=second;Check(std::abs(Json::parse(restored.State())["components"]["canvasGameCover"].value("refFactor",0.)-2.8)<.015,"second independent material persists after reload");
    }
    if(passed)std::cout<<"PASS isolated DesktopApplication WebView material theme, outline and independent game-card scopes\n";
    return passed?0:1;
}
