#include "apps/shell/canvas_widgets.h"
#include "platform/windows/material/glass_scope.h"
#include "apps/shell/canvas_ring.h"
#include "apps/shell/canvas_folder_location.h"
#include "apps/shell/canvas_system.h"
#include "apps/shell/canvas_steam.h"
#include "apps/shell/canvas_container.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "platform/windows/widget_ui/native_widget_window.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "vendor/nlohmann/json.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <windowsx.h>
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <set>
#include <thread>
#include <tuple>
#include <iterator>
#include <exception>
#include <vector>

namespace {
using namespace lume;
using namespace lume::shell;
using namespace lume::platform::windows;
namespace fs=std::filesystem;
using Json=nlohmann::json;
using Microsoft::WRL::ComPtr;
using ui::PageCommand;
void Check(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
struct Com {
    Com(){Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialize");}
    ~Com(){CoUninitialize();}
};
struct Temp {
    fs::path parent,root;
    explicit Temp(){
        wchar_t temp[32768]{};const DWORD n=GetTempPathW(static_cast<DWORD>(std::size(temp)),temp);
        Check(n>0&&n<std::size(temp),"locate temporary test directory");
        parent=fs::weakly_canonical(fs::path(temp));
        GUID guid{};wchar_t id[40]{};Check(SUCCEEDED(CoCreateGuid(&guid))&&StringFromGUID2(guid,id,40)>0,"new temporary test GUID");
        root=parent/(std::wstring(L"AyuCanvasWidgetTest-")+id);
        Check(fs::create_directory(root),"create unique owned fixture root");
    }
    ~Temp(){
        // Exact freshly-created GUID directory only. Never use a wildcard or
        // any path from config/registry; never remove the parent directory.
        std::error_code ec;
        if(root.parent_path()==parent&&root.filename().native().find(L"AyuCanvasWidgetTest-{")==0&&
           !fs::is_symlink(fs::symlink_status(root,ec))&&!ec)fs::remove_all(root,ec);
    }
};
void Text(const fs::path& file,const std::string& text){
    std::ofstream stream(file,std::ios::binary);Check(static_cast<bool>(stream),"open isolated fixture file");stream.write(text.data(),static_cast<std::streamsize>(text.size()));Check(static_cast<bool>(stream),"write isolated fixture file");
}
void ColorJpeg(const fs::path& file,BYTE red,BYTE green,BYTE blue,UINT width=16,UINT height=24){
    ComPtr<IWICImagingFactory> f;ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> properties;WICPixelFormatGUID fmt=GUID_WICPixelFormat24bppBGR;
    Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&f)))&&SUCCEEDED(f->CreateStream(&stream))&&SUCCEEDED(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE))&&SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder))&&SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))&&SUCCEEDED(encoder->CreateNewFrame(&frame,&properties))&&SUCCEEDED(frame->Initialize(properties.Get()))&&SUCCEEDED(frame->SetSize(width,height))&&SUCCEEDED(frame->SetPixelFormat(&fmt))&&IsEqualGUID(fmt,GUID_WICPixelFormat24bppBGR),"prepare local synthetic JPEG");
    std::vector<BYTE> data(static_cast<size_t>(width)*height*3);for(size_t i=0;i<data.size();i+=3){data[i]=blue;data[i+1]=green;data[i+2]=red;}
    Check(SUCCEEDED(frame->WritePixels(height,width*3,static_cast<UINT>(data.size()),data.data()))&&SUCCEEDED(frame->Commit())&&SUCCEEDED(encoder->Commit()),"write local synthetic JPEG");
}
void SeedEmptyCover(const fs::path& profile){
    const auto empty=Json{{"version",2},{"folder",""},{"folders",Json::array()},{"automatic",false},{"selectedId",""},
        {"customCover",""},{"aliases",Json::object()}}.dump();
    Text(profile/L"canvasGameCover.json.gamecover",empty);
    for(unsigned slot=1;slot<16;++slot)Text(profile/(L"canvasGameCover.instance-"+std::to_wstring(slot)+L".json.gamecover"),empty);
}
constexpr std::array<const wchar_t*,5> ids{L"canvasRing",L"canvasSystem",L"canvasSteam",L"canvasContainer",L"canvasGameCover"};
constexpr std::array<const char*,5> idsUtf8{"canvasRing","canvasSystem","canvasSteam","canvasContainer","canvasGameCover"};
constexpr std::array<PageCommand,5> enable{PageCommand::CanvasRingEnable,PageCommand::CanvasSystemEnable,PageCommand::CanvasSteamEnable,PageCommand::CanvasContainerEnable,PageCommand::CanvasGameCoverEnable};
constexpr std::array<const wchar_t*,7> suffix{L"enabled|true",L"enabled|false",L"configure",L"material|liquid-glass",L"material|frosted-glass",L"material|acrylic",L"material|none"};
PageCommand Command(size_t type,size_t command){return static_cast<PageCommand>(static_cast<int>(enable[type])+static_cast<int>(command));}
void Protocol(){
    for(size_t type=0;type<ids.size();++type){
        for(size_t action=0;action<suffix.size();++action){
            const std::wstring message=std::wstring(L"v1|")+ids[type]+L"|"+suffix[action];
            Check(ui::ParsePageCommand(message)==Command(type,action),"every canvas command matches its enum");
            Check(ui::ParsePageJson(L"\""+message+L"\"")==Command(type,action),"canonical JSON command accepted");
            Check(ui::ParsePageCommand(message+L"|unexpected")==PageCommand::Invalid,"extra command field rejected");
        }
        Check(ui::ParsePageCommand(std::wstring(L"v1|")+ids[type]+L"|material|unknown")==PageCommand::Invalid,"unknown material rejected");
    }
    Check(ui::ParsePageCommand(L"v1|canvasSteam|enabled|yes")==PageCommand::Invalid,"noncanonical enabled value rejected");
    Check(ui::ParsePageJson(L"{\"type\":\"canvasSteam\"}")==PageCommand::Invalid,"non-string command rejected");
}
Json State(const CanvasWidgets& widgets){
    auto value=Json::parse(widgets.State(),nullptr,false);
    Check(value.is_object()&&value.value("type","")=="canvas-state"&&value.contains("items")&&value["items"].is_array()&&value["items"].size()==5,"canvas state contains five separate components");
    for(size_t i=0;i<ids.size();++i){const auto& item=value["items"][i];Check(item.is_object()&&item.value("id","")==idsUtf8[i],"state item IDs match protocol");Check(!item.value("enabled",true)&&!item.value("running",true),"isolated widgets remain disabled");}
    Check(!widgets.Running(),"no desktop widget window created");
    return value["items"];
}
void Materials(const fs::path& folder){
    SeedEmptyCover(folder);
    const auto path=(folder/L"isolated.json").u8string();unsigned notifications=0;auto notify=[&](const std::wstring&){++notifications;};
    {
        CanvasWidgets widgets(GetModuleHandleW(nullptr),path,notify);widgets.Restore();auto state=State(widgets);
        for(size_t i=0;i<4;++i){Check(widgets.HandlePage(Command(i,4),nullptr).has_value(),"set frosted widget material");state=State(widgets);Check(state[i].value("material","")=="frosted-glass","per-widget material retained");}
        Check(widgets.HandlePage(Command(0,5),nullptr).has_value(),"set ring acrylic");
        Check(widgets.HandlePage(Command(1,6),nullptr).has_value(),"set status transparent");
        Check(widgets.HandlePage(Command(2,3),nullptr).has_value(),"set Steam liquid");
        state=State(widgets);Check(state[0].value("material","")=="acrylic"&&state[1].value("material","")=="none"&&state[2].value("material","")=="liquid-glass"&&state[3].value("material","")=="frosted-glass","per-widget changes independent");
        Check(!widgets.HandlePage(PageCommand::Invalid,nullptr).has_value(),"unrelated command ignored");
        Check(notifications>=7,"material changes notify host");
        widgets.Shutdown();
    }
    {
        CanvasWidgets widgets(GetModuleHandleW(nullptr),path,notify);widgets.Restore();auto state=State(widgets);
        Check(state[0].value("material","")=="acrylic"&&state[1].value("material","")=="none"&&state[2].value("material","")=="liquid-glass"&&state[3].value("material","")=="frosted-glass","material persists across session");
        Check(widgets.SetAllMaterial(true,false),"global frosted material applies");state=State(widgets);
        for(const auto& item:state)Check(item.value("material","")=="frosted-glass","global material independent of enable");
        Check(widgets.SetAllMaterial(false,false,true),"global transparent material applies");state=State(widgets);
        for(const auto& item:state)Check(item.value("material","")=="none","global none independent of enable");
        for(size_t i=0;i<4;++i)Check(widgets.HandlePage(Command(i,1),nullptr).has_value(),"disable already inactive widget");
        State(widgets);widgets.Shutdown();
    }
    {CanvasWidgets widgets(GetModuleHandleW(nullptr),path,notify);auto state=State(widgets);for(const auto& item:state)Check(item.value("material","")=="none","global setting survives reload");}
}
WidgetBitmap Render(CanvasFeature& feature,unsigned w,unsigned h){
    WidgetCanvas canvas;WidgetBitmap bitmap;
    Check(canvas.Begin(static_cast<float>(w),static_cast<float>(h),96),"real native canvas begins");
    feature.Draw(canvas,static_cast<float>(w),static_cast<float>(h));
    Check(canvas.Finish(bitmap)&&bitmap.width==w&&bitmap.height==h&&bitmap.pixels.size()==static_cast<size_t>(w)*h,"native canvas finishes at expected DIP size");
    const auto ink=std::count_if(bitmap.pixels.begin(),bitmap.pixels.end(),[](uint32_t p){return (p>>24)!=0;});
    Check(ink>100,"native component renders nonempty foreground");
    return bitmap;
}
struct HiddenWindow{
    HWND hwnd=nullptr;
    explicit HiddenWindow(CanvasFeature& feature){
        WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"AyuCanvasFixtureMessageOnly";c.lpfnWndProc=Wnd;
        const ATOM registered=RegisterClassW(&c);
        Check(registered!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"fixture-only message class");
        hwnd=CreateWindowExW(0,c.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,c.hInstance,&feature);
        Check(hwnd!=nullptr&&!IsWindowVisible(hwnd),"fixture hidden message-only window");
    }
    ~HiddenWindow(){if(hwnd)DestroyWindow(hwnd);UnregisterClassW(L"AyuCanvasFixtureMessageOnly",GetModuleHandleW(nullptr));}
    static LRESULT CALLBACK Wnd(HWND h,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_NCCREATE){const auto* create=reinterpret_cast<const CREATESTRUCTW*>(l);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));}
        if(msg==WM_TIMER||msg==WM_MOUSEMOVE||msg==WM_MOUSELEAVE||msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL){
            auto* f=reinterpret_cast<CanvasFeature*>(GetWindowLongPtrW(h,GWLP_USERDATA));
            if(f)if(const auto handled=f->Event(h,msg,w,l))return *handled;
        }
        return DefWindowProcW(h,msg,w,l);
    }
    void Pump(){MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){if(msg.message!=WM_QUIT)DispatchMessageW(&msg);}}
};
void Steam(const fs::path& folder){
    const auto steam=folder/L"SteamFixture",apps=steam/L"steamapps",cache=steam/L"appcache"/L"librarycache";
    const auto second=folder/L"SteamSecondFixture",secondApps=second/L"steamapps",secondCache=second/L"appcache"/L"librarycache";
    fs::create_directories(apps/L"common"/L"FixtureGame");fs::create_directories(apps/L"common"/L"HiddenGame");fs::create_directories(cache);
    fs::create_directories(secondApps/L"common"/L"DuplicateGame");fs::create_directories(secondApps/L"common"/L"SecondGame");fs::create_directories(secondCache);
    Text(apps/L"appmanifest_4294967000.acf",R"("AppState" { "appid" "4294967000" "name" "Visible fixture" "installdir" "FixtureGame" })");
    Text(apps/L"appmanifest_4294967001.acf",R"("AppState" { "appid" "4294967001" "name" "Hidden fixture" "installdir" "HiddenGame" })");
    Text(apps/L"appmanifest_4294967002.acf",R"("AppState" { "appid" "4294967002" "name" "Not installed" "installdir" "MissingGame" })");
    Text(secondApps/L"appmanifest_4294967000.acf",R"("AppState" { "appid" "4294967000" "name" "Duplicate fixture" "installdir" "DuplicateGame" })");
    Text(secondApps/L"appmanifest_4294967003.acf",R"("AppState" { "appid" "4294967003" "name" "Second fixture" "installdir" "SecondGame" })");
    // A selected Steam installation must not implicitly remap another folder
    // which the user explicitly removed. Only auto-detection expands VDF.
    Text(steam/L"steam.exe","fixture only; never executes");
    Text(apps/L"libraryfolders.vdf","\"libraryfolders\" { \"1\" { \"path\" "+Json(second.u8string()).dump()+" } }");
    ColorJpeg(cache/L"4294967000_library_600x900.jpg",220,25,18);
    ColorJpeg(cache/L"4294967001_library_600x900.jpg",15,220,25);
    ColorJpeg(cache/L"4294967002_library_600x900.jpg",15,220,25);
    ColorJpeg(secondCache/L"4294967000_library_600x900.jpg",220,220,15);
    ColorJpeg(secondCache/L"4294967003_library_600x900.jpg",15,25,220);
    const auto legacy=folder/L"steam-legacy.json";
    Text(fs::path(legacy.wstring()+L".games"),Json{{"version",1},{"folder",(steam/L"steamapps").u8string()}}.dump());
    {
        auto old=MakeSteamCanvasFeature(legacy.u8string());const auto state=old->Settings();
        Check(!state.value("automatic",true)&&state["folders"].size()==1&&state["folders"][0]==fs::canonical(steam).u8string(),"legacy single Steam library migrates to canonical folder list");
    }
    const auto file=folder/L"steam.json",prefs=fs::path(file.wstring()+L".games");
    const Json initial={{"version",2},{"automatic",false},{"folders",Json::array({steam.u8string(),(steam/L"steamapps").u8string(),second.u8string()})},{"hidden",Json::array({"4294967001"})},{"order",Json::array({"4294967000","4294967003"})}};
    Text(prefs,initial.dump());
    auto feature=MakeSteamCanvasFeature(file.u8string());unsigned settingsRequested=0;
    HiddenWindow window(*feature);
    feature->SetHost({[]{},[&]{++settingsRequested;},[]{},{}});
    const auto waitIdle=[&]{
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
        while(feature->Settings().value("loading",true)&&std::chrono::steady_clock::now()<deadline){window.Pump();Sleep(10);}
        Check(!feature->Settings().value("loading",true),"local Steam fixture async scan completed");
    };
    feature->Configure(window.hwnd);
    Check(settingsRequested==1,"disabled Steam configure routes to secondary settings");
    struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*feature,window.hwnd};
    waitIdle();Check(feature->Settings().value("detected",false),"local mapped Steam roots detected while disabled");
    feature->Running(window.hwnd,true);
    auto normal=Render(*feature,688,434);
    const auto redPixels=[](const WidgetBitmap& image){return std::count_if(image.pixels.begin(),image.pixels.end(),[](uint32_t p){return (p>>24)>220&&((p>>16)&255)>170&&((p>>8)&255)<70;});};
    const auto greenPixels=[](const WidgetBitmap& image){return std::count_if(image.pixels.begin(),image.pixels.end(),[](uint32_t p){return (p>>24)>220&&((p>>8)&255)>170&&((p>>16)&255)<70;});};
    const auto bluePixels=[](const WidgetBitmap& image){return std::count_if(image.pixels.begin(),image.pixels.end(),[](uint32_t p){return (p>>24)>220&&(p&255)>170&&((p>>16)&255)<70&&((p>>8)&255)<70;});};
    const auto artDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(6);
    while((redPixels(normal)<=900||bluePixels(normal)<=900)&&std::chrono::steady_clock::now()<artDeadline){window.Pump();Sleep(15);normal=Render(*feature,688,434);}
    const auto red=redPixels(normal),green=greenPixels(normal),blue=bluePixels(normal);

    Check(red>900&&blue>900,"two mapped libraries paint real decoded cached artwork");
    Check(green==0,"hidden and not-installed game covers never rendered");
    uint64_t redX=0,redY=0,redN=0;
    for(unsigned y=0;y<normal.height;++y)for(unsigned x=0;x<normal.width;++x){
        const auto pixel=normal.pixels[static_cast<size_t>(y)*normal.width+x];
        if((pixel>>24)>220&&((pixel>>16)&255)>170&&((pixel>>8)&255)<70){redX+=x;redY+=y;++redN;}
    }
    Check(redN>0,"locate actual installed cover from native bitmap");
    const auto hitX=static_cast<int>(redX/redN),hitY=static_cast<int>(redY/redN);
    Check(feature->InteractiveAt(static_cast<float>(hitX),static_cast<float>(hitY)),"rendered game cover has actual native click target without activating it");
    const auto dpi=std::max(96u,GetDpiForWindow(window.hwnd));
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,MAKELPARAM(MulDiv(hitX,static_cast<int>(dpi),96),MulDiv(hitY,static_cast<int>(dpi),96)));

    const auto animationEnd=std::chrono::steady_clock::now()+std::chrono::milliseconds(300);
    while(std::chrono::steady_clock::now()<animationEnd){window.Pump();Sleep(10);}
    auto hover=Render(*feature,688,434);
    size_t revealed=0;for(size_t i=0;i<hover.pixels.size();++i)if(!(normal.pixels[i]>>24)&&(hover.pixels[i]>>24)>80)++revealed;
    Check(revealed>80,"hover animates a visible title strip outside the normal cover bounds");
    const auto localState=feature->Settings();
    Check(!localState.value("automatic",true)&&localState["folders"].size()==2&&localState["folders"][0]==fs::canonical(steam).u8string()&&localState["folders"][1]==fs::canonical(second).u8string(),"settings list distinct canonical mapped folders");
    Check(localState["folder"]==localState["folders"][0]&&localState.value("visibleCount",0)==2&&localState.value("hiddenCount",0)==1,"legacy first folder and visible/hidden counts");
    Check(localState["games"].size()==3&&localState["games"][0]["id"]=="4294967000"&&localState["games"][1]["id"]=="4294967003"&&localState["games"][2]["hidden"]==true,"settings deduplicates installed game IDs across folders");
    for(const auto& game:localState["games"]){
        Check(game.size()==7&&game["id"].is_string()&&game["name"].is_string()&&game["hidden"].is_boolean()&&
            game["hasCover"].is_boolean()&&game["customCover"]==""&&game["customCoverReady"]==false&&
            (game["coverSource"]=="steam"||game["coverSource"]==""),"settings exposes only exact cover status fields, never artwork or installation file paths");
        const auto publicRow=game.dump();
        Check(publicRow.find("librarycache")==std::string::npos&&publicRow.find("steamapps")==std::string::npos&&publicRow.find(".jpg")==std::string::npos,"Steam artwork and installation paths remain private");
    }
    for(unsigned y=410;y<434;++y)for(unsigned x=250;x<440;++x)Check((normal.pixels[static_cast<size_t>(y)*688+x]>>24)==0,"cover-only wall has no footer controls/page count");
    for(unsigned y=0;y<30;++y)for(unsigned x=620;x<680;++x)Check((normal.pixels[static_cast<size_t>(y)*688+x]>>24)==0,"cover-only wall has no settings button");
    Check(!feature->HandleSetting("addFolder",Json{{"path",second.u8string()}},window.hwnd),"reject browser-supplied path; picker only");
    Check(!feature->HandleSetting("removeFolder",Json{{"index",-1}},window.hwnd),"reject negative folder index");
    Check(!feature->HandleSetting("removeFolder",Json{{"index",2}},window.hwnd),"reject out-of-range folder index");
    Check(!feature->HandleSetting("removeFolder",Json{{"index",0},{"extra",true}},window.hwnd),"reject extra folder action fields");
    Check(!feature->HandleSetting("hide",Json{{"id","4294967000"},{"extra",true}},window.hwnd),"reject extra Steam settings fields");
    Check(!feature->HandleSetting("hide",Json{{"id","not-an-id"}},window.hwnd),"reject malformed game ID");
    Check(!feature->HandleSetting("restore",Json{{"id","4294967002"}},window.hwnd),"reject uninstalled game ID");
    Check(feature->HandleSetting("restore",Json{{"id","4294967001"}},window.hwnd),"settings restores hidden cover");
    auto restored=Render(*feature,688,434);
    const auto restoreDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(6);
    while(greenPixels(restored)<=900&&std::chrono::steady_clock::now()<restoreDeadline){window.Pump();Sleep(15);restored=Render(*feature,688,434);}
    const auto restoredGreen=greenPixels(restored);

    Check(restoredGreen>900,"restored cover artwork rendered");
    Check(feature->HandleSetting("move",Json{{"from","4294967001"},{"to","4294967000"}},window.hwnd)&&feature->Settings()["games"][0]["id"]=="4294967001","settings reorders covers using validated IDs");
    Check(feature->HandleSetting("hide",Json{{"id","4294967000"}},window.hwnd)&&feature->Settings().value("hiddenCount",0)==1,"settings hides cover only");
    Check(feature->HandleSetting("restoreAll",Json::object(),window.hwnd)&&feature->Settings().value("hiddenCount",0)==0,"settings restores all hidden covers");
    Check(feature->HandleSetting("hide",Json{{"id","4294967003"}},window.hwnd),"hide second mapped game");
    Check(feature->HandleSetting("removeFolder",Json{{"index",1}},window.hwnd),"remove second mapped folder only");
    waitIdle();auto remaining=feature->Settings();
    Check(remaining["folders"].size()==1&&remaining["games"].size()==2&&remaining.value("hiddenCount",0)==0,"removed folder no longer scanned, even with VDF reference");
    Check(feature->HandleSetting("move",Json{{"from","4294967000"},{"to","4294967001"}},window.hwnd),"reorder remaining games");
    {
        std::ifstream stream(prefs,std::ios::binary);const auto saved=Json::parse(stream,nullptr,false);
        Check(saved.is_object()&&saved["folders"].size()==1&&std::find(saved["hidden"].begin(),saved["hidden"].end(),Json("4294967003"))!=saved["hidden"].end()&&std::find(saved["order"].begin(),saved["order"].end(),Json("4294967003"))!=saved["order"].end(),"removed library hidden and order preferences persist after subsequent reorder");
    }
    Check(feature->HandleSetting("removeFolder",Json{{"index",0}},window.hwnd),"remove final manual mapping");
    waitIdle();const auto none=feature->Settings();
    Check(!none.value("automatic",true)&&none["folders"].empty()&&none["games"].empty(),"removing last manual folder does not silently auto-discover");
    Check(fs::is_regular_file(apps/L"appmanifest_4294967000.acf")&&fs::is_directory(apps/L"common"/L"HiddenGame")&&fs::is_regular_file(secondApps/L"appmanifest_4294967003.acf")&&fs::is_directory(secondApps/L"common"/L"SecondGame"),"both fixture Steam libraries untouched");
    // Restore only this synthetic preferences fixture for opt-in native
    // window smoke; never write to either game library.
    Text(prefs,initial.dump());
}

void SteamHorizontal(const fs::path& folder){
    const auto root=folder/L"SteamScrollFixture",apps=root/L"steamapps",cache=root/L"appcache"/L"librarycache";
    fs::create_directories(apps/L"common");fs::create_directories(cache);
    auto order=Json::array();
    for(unsigned i=0;i<14;++i){
        const auto id=std::to_string(4294967100ull+i);const std::wstring wid(id.begin(),id.end());
        const auto name="ScrollFixture"+std::to_string(i);const std::wstring wname(name.begin(),name.end());
        fs::create_directory(apps/L"common"/wname);
        Text(apps/(L"appmanifest_"+wid+L".acf"),"\"AppState\" { \"appid\" \""+id+"\" \"name\" \""+name+"\" \"installdir\" \""+name+"\" }");
        const BYTE red=i==1||i==2?15:185,green=i==1?20:i==2?220:90,blue=i==1?220:12;
        ColorJpeg(cache/(wid+L"_library_600x900.jpg"),red,green,blue);
        order.push_back(id);
    }
    const auto file=folder/L"steam-scroll.json",prefs=fs::path(file.wstring()+L".games");
    const auto initial=Json{{"version",2},{"automatic",false},{"folders",Json::array({root.u8string()})},{"order",order}}.dump();
    Text(prefs,initial);
    auto feature=MakeSteamCanvasFeature(file.u8string());HiddenWindow window(*feature);
    unsigned repaintCount=0;feature->SetHost({[&]{++repaintCount;},[]{},[]{},{}});
    feature->Running(window.hwnd,true);feature->Visible(true);
    struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*feature,window.hwnd};
    const auto pump=[&](int ms){const auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);
        do{window.Pump();Sleep(8);}while(std::chrono::steady_clock::now()<end);};
    struct Stats{float x=-1,y=-1;size_t n=0;};
    const auto stats=[](const WidgetBitmap& b,bool green)->Stats{
        uint64_t sx=0,sy=0;size_t n=0;
        for(unsigned y=0;y<b.height;++y)for(unsigned x=0;x<b.width;++x){
            const auto p=b.pixels[static_cast<size_t>(y)*b.width+x];
            const auto red=(p>>16)&255,gr=(p>>8)&255,bl=p&255;
            if((p>>24)>220&&red<70&&((green&&gr>170&&bl<70)||(!green&&bl>170&&gr<70))){sx+=x;sy+=y;++n;}
        }
        return n>500?Stats{static_cast<float>(static_cast<double>(sx)/static_cast<double>(n)),static_cast<float>(static_cast<double>(sy)/static_cast<double>(n)),n}:Stats{};
    };
    const auto readyEnd=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(feature->Settings().value("loading",true)&&std::chrono::steady_clock::now()<readyEnd)pump(25);
    Check(feature->Settings()["games"].size()==14,"Steam strip has actual installed fixture cards");
    auto frame=Render(*feature,480,220);
    const auto artEnd=std::chrono::steady_clock::now()+std::chrono::seconds(6);
    while((stats(frame,false).n==0||stats(frame,true).n==0)&&std::chrono::steady_clock::now()<artEnd){pump(25);frame=Render(*feature,480,220);}
    const auto blue=stats(frame,false),green=stats(frame,true);
    Check(blue.x>100&&blue.x<260&&green.x>blue.x,"single row initially renders distinct selected and neighboring cover");
    // Fixture posters 0,3,4 use the same orange but occupy separate
    // runs along the baseline. Detect more than the large-frame limit.
    const auto orangeRuns=[](const WidgetBitmap& b,unsigned y){
        unsigned runs=0;bool last=false;
        for(unsigned x=0;x<b.width;++x){const auto p=b.pixels[static_cast<size_t>(y)*b.width+x];
            const bool orange=(p>>24)>220&&((p>>16)&255)>150&&((p>>8)&255)>65&&((p>>8)&255)<130&&(p&255)<50;
            if(orange&&!last)++runs;last=orange;
        }
        return runs;
    };
    const auto allArtEnd=std::chrono::steady_clock::now()+std::chrono::seconds(4);
    while(orangeRuns(frame,150)<3&&std::chrono::steady_clock::now()<allArtEnd){pump(25);frame=Render(*feature,480,220);}
    Check(orangeRuns(frame,150)>=3,"Steam wall renders five or more real cached posters, not three media frames");
    const auto dpi=GetDpiForWindow(window.hwnd);const auto effective=dpi?dpi:96u;
    const auto clientPoint=[&](float x,float y){return MAKELPARAM(MulDiv(static_cast<int>(std::lround(x)),static_cast<int>(effective),96),MulDiv(static_cast<int>(std::lround(y)),static_cast<int>(effective),96));};
    const auto screenPoint=[&](LPARAM client){POINT screen{GET_X_LPARAM(client),GET_Y_LPARAM(client)};ClientToScreen(window.hwnd,&screen);return MAKELPARAM(screen.x,screen.y);};
    // Visual affordances use painted poster edges, not the canvas's
    // reserved hover headroom or the title gutter.
    const auto guide=feature->ResizeGuideBounds();
    Check(guide&&guide->y>20&&guide->y+guide->height<210,"wall visual resize guide excludes both headroom and title gutter");
    Check((feature->ResizeEdgesAt(blue.x,guide->y)&4u)!=0&&(feature->ResizeEdgesAt(blue.x,guide->y+guide->height)&8u)!=0,"top and bottom painted edges are resize targets");
    Check(feature->ResizeEdgesAt(blue.x,2)==0&&feature->ResizeEdgesAt(blue.x,218)==0&&feature->DragBodyAt(blue.x,blue.y),"far outer frame no longer resizes; poster center remains movable");
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,clientPoint(blue.x,guide->y));pump(130);Render(*feature,480,220);
    const auto stableGuide=feature->ResizeGuideBounds();
    Check(stableGuide&&std::abs(stableGuide->y-guide->y)<.5f,"approaching resize edge does not shift the resting poster");
    auto client=clientPoint(blue.x,blue.y);auto wheelPoint=screenPoint(client);
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,client);
    const auto immediateHover=stats(Render(*feature,480,220),false);
    const auto beforeTick=repaintCount;const auto beforeTime=std::chrono::steady_clock::now();pump(55);const auto tickCount=repaintCount-beforeTick;const auto tickMs=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-beforeTime).count();const auto middleHover=stats(Render(*feature,480,220),false);
    pump(300);const auto enlarged=Render(*feature,480,220);const auto enlargedBlue=stats(enlarged,false),enlargedGreen=stats(enlarged,true);
    std::cout<<"STEAM_HOVER_AREAS "<<blue.n<<" "<<immediateHover.n<<" "<<middleHover.n<<" "<<enlargedBlue.n<<" ticks="<<tickCount<<" elapsed="<<tickMs<<std::endl;
    Check(immediateHover.n<blue.n*1.1&&middleHover.n>blue.n*1.04&&enlargedBlue.n>middleHover.n*1.05&&enlargedBlue.n>blue.n*1.3,"selected card magnifies progressively over real Dock spring frames");
    Check(enlargedGreen.n>green.n*1.1&&enlargedGreen.x>green.x+4,"adjacent card eases larger and shifts aside in actual rendered layout");
    Check(feature->InteractiveAt(enlargedBlue.x,enlargedBlue.y),"magnified cover uses transformed hitbox");
    namespace outline=lume::platform::windows::selection_outline;
    const auto savedOutline=outline::Get();
    struct RestoreOutline{outline::Settings s;~RestoreOutline(){outline::Set(s);}} restoreOutline{savedOutline};
    outline::Set({outline::Mode::Off,0xff00ff,0xff00ff});
    widget_hover::Settings noItem{0,0,144};widget_hover::Set(glass_scope::CanvasSteam,&noItem);
    Render(*feature,480,220);pump(340);
    const auto zeroArt=stats(Render(*feature,480,220),false);
    Check(zeroArt.n>0&&std::abs(static_cast<double>(zeroArt.n)-static_cast<double>(blue.n))<blue.n*.09,"zero game-wall item amplitude keeps real poster at resting size");
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,clientPoint(green.x,green.y));Render(*feature,480,220);pump(60);
    const auto settledNoItem=repaintCount;pump(100);
    Check(repaintCount==settledNoItem,"zero item hover uses no repeating animated frames");
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,clientPoint(blue.x,blue.y));Render(*feature,480,220);
    widget_hover::Settings halfItem{0,50,144};widget_hover::Set(glass_scope::CanvasSteam,&halfItem);
    Render(*feature,480,220);pump(340);
    const auto halfArt=stats(Render(*feature,480,220),false);
    Check(halfArt.n>zeroArt.n&&halfArt.n<enlargedBlue.n,"half game-wall item amplitude scales actual poster between idle and original hover");
    widget_hover::Set(glass_scope::CanvasSteam,nullptr);Render(*feature,480,220);pump(340);
    const auto withoutRim=Render(*feature,480,220);
    outline::Set({outline::Mode::Solid,0xff00ff,0xff00ff});
    const auto withRim=Render(*feature,480,220);
    outline::Set(savedOutline);
    struct Bounds{int minX=480,minY=220,maxX=-1,maxY=-1;void add(int x,int y){minX=std::min(minX,x);minY=std::min(minY,y);maxX=std::max(maxX,x);maxY=std::max(maxY,y);}};
    Bounds actualArt,selectedRim;
    for(int y=0;y<220;++y)for(int x=0;x<480;++x){
        const auto k=static_cast<size_t>(y)*480+static_cast<size_t>(x);
        const auto p=withoutRim.pixels[k];
        if((p>>24)>220&&((p>>16)&255)<70&&((p>>8)&255)<70&&(p&255)>170)actualArt.add(x,y);
        if(withRim.pixels[k]!=withoutRim.pixels[k])selectedRim.add(x,y);
    }
    Check(selectedRim.maxX>selectedRim.minX&&std::abs(selectedRim.minX-actualArt.minX)<=4&&std::abs(selectedRim.maxX-actualArt.maxX)<=4&&
        std::abs(selectedRim.minY-actualArt.minY)<=4&&std::abs(selectedRim.maxY-actualArt.maxY)<=4,
        "selection rim matches actual currently enlarged poster bounds, excluding title gutter");
    // Sample actual timer-driven frames on a persistent native canvas, not
    // one fixed 55 ms point (Windows can deliver only one timer in 66 ms).
    WidgetCanvas scrollCanvas;WidgetBitmap scrollFrame;
    const auto sampleScroll=[&](unsigned h){
        std::vector<float> xs;const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(300);
        while(std::chrono::steady_clock::now()<deadline){
            const auto old=repaintCount;window.Pump();
            if(repaintCount!=old){
                Check(scrollCanvas.Begin(480,static_cast<float>(h),96),"scroll sample native surface");
                feature->Draw(scrollCanvas,480,static_cast<float>(h));
                Check(scrollCanvas.Finish(scrollFrame),"scroll sample real frame");
                xs.push_back(stats(scrollFrame,false).x);
            }
            Sleep(2);
        }
        return xs;
    };
    const auto between=[](const std::vector<float>& x,float a,float b){
        const float low=std::min(a,b)+4,high=std::max(a,b)-4;
        // Allow the small under-damped overshoot, not a backwards jump.
        float previous=a;
        for(float p:x){
            if(p<0||(b<a?p>previous+12:p<previous-12))return false;
            previous=p;
        }
        return std::any_of(x.begin(),x.end(),[&](float p){return p>low&&p<high;});
    };
    const auto scrollDiagnostic=[](const char* label,float start,float immediate,float settled,const std::vector<float>& x){
        std::cout<<label<<" "<<start<<" "<<immediate<<" "<<settled<<" frames:";
        for(float px:x)std::cout<<" "<<px;std::cout<<std::endl;
    };
    const float start=enlargedBlue.x;
    SendMessageW(window.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),wheelPoint);
    const float immediate=stats(Render(*feature,480,220),false).x;
    Check(std::abs(immediate-start)<10,"single-row wheel does not jump to another page");
    const auto during=sampleScroll(220);
    pump(570);const float after=stats(Render(*feature,480,220),false).x;
    scrollDiagnostic("STEAM_VERTICAL_SCROLL",start,immediate,after,during);
    Check(after>0&&start-after>55&&between(during,start,after),"vertical wheel progresses left through real intermediate cover positions");
    SendMessageW(window.hwnd,WM_MOUSEHWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),wheelPoint);
    const auto reverse=sampleScroll(220);
    pump(570);const float end=stats(Render(*feature,480,220),false).x;
    scrollDiagnostic("STEAM_REVERSE_SCROLL",after,after,end,reverse);
    Check(between(reverse,after,end)&&std::abs(end-start)<14,"horizontal reverse wheel smoothly restores prior row position");
    SendMessageW(window.hwnd,WM_MOUSELEAVE,0,0);pump(420);
    const auto regular=Render(*feature,480,220);const auto resting=stats(regular,false);
    Check(std::abs(static_cast<double>(resting.n)-static_cast<double>(blue.n))<static_cast<double>(blue.n)*.08,"leaving returns selected and adjacent cards to rest size");
    client=clientPoint(resting.x,resting.y);SendMessageW(window.hwnd,WM_MOUSEMOVE,0,client);pump(320);
    const auto hovering=Render(*feature,480,220);
    // Only pixels below the idle cover baseline are counted: a title reveal
    // still occurs below the magnified image, not just a larger poster.
    size_t revealed=0;for(unsigned y=190;y<220;++y)for(unsigned x=0;x<480;++x){
        const auto i=static_cast<size_t>(y)*480+x;if(!(regular.pixels[i]>>24)&&(hovering.pixels[i]>>24)>80)++revealed;
    }
    Check(revealed>30,"single-row magnification retains downward separate title reveal");
    SendMessageW(window.hwnd,WM_MOUSELEAVE,0,0);pump(350);
    auto multi=Render(*feature,480,434);const auto multiRest=stats(multi,false);
    Check(multiRest.n>500,"two-row mode paints actual cover continuously");
    const auto multiGuide=feature->ResizeGuideBounds();
    Check(multiGuide&&multiGuide->y>15&&multiGuide->y+multiGuide->height<424,"multi-row guide also excludes blank canvas margins");
    Check((feature->ResizeEdgesAt(50,multiGuide->y)&4u)!=0&&(feature->ResizeEdgesAt(50,multiGuide->y+multiGuide->height)&8u)!=0,"outer first/last row poster edges resize");
    Check(feature->ResizeEdgesAt(50,2)==0&&feature->ResizeEdgesAt(50,432)==0,"multi-row distant frame is no longer a resize target");
    client=clientPoint(multiRest.x,multiRest.y);wheelPoint=screenPoint(client);
    SendMessageW(window.hwnd,WM_MOUSEMOVE,0,client);pump(320);
    const float multiStart=stats(Render(*feature,480,434),false).x;
    SendMessageW(window.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),wheelPoint);
    const float multiImmediate=stats(Render(*feature,480,434),false).x;
    const auto multiMiddle=sampleScroll(434);
    pump(570);const float multiEnd=stats(Render(*feature,480,434),false).x;
    scrollDiagnostic("STEAM_MULTI_SCROLL",multiStart,multiImmediate,multiEnd,multiMiddle);
    Check(std::abs(multiImmediate-multiStart)<10&&multiEnd>0&&multiStart-multiEnd>45&&between(multiMiddle,multiStart,multiEnd),"multi-row wall also scrolls continuously, no full-page jump");
    SendMessageW(window.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(WHEEL_DELTA)),wheelPoint);
    pump(570);Check(std::abs(stats(Render(*feature,480,434),false).x-multiStart)<14,"multi-row reverse returns prior content position");
    // Real WIC/D2D render target stays allocated across a short scrolling
    // burst, matching production lifetime rather than isolated test frames.
    lume::platform::windows::WidgetCanvas persistent;
    WidgetBitmap rendered;
    SendMessageW(window.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-WHEEL_DELTA)),wheelPoint);
    const auto paintStarted=std::chrono::steady_clock::now();
    for(int i=0;i<24;++i){
        window.Pump();
        Check(persistent.Begin(480,434,96),"persistent Steam paint target");
        feature->Draw(persistent,480,434);
        Check(persistent.Finish(rendered)&&!rendered.pixels.empty(),"persistent Steam scrolling frame");
        Sleep(5);
    }
    const auto paintMs=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-paintStarted).count();
    Check(paintMs<1800,"24 cached scrolling frames complete without lengthy per-frame asset work");
    std::cout<<"STEAM_WALL_PAINT_24_MS "<<paintMs<<std::endl;
    std::ifstream in(prefs,std::ios::binary);
    Check(std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>())==initial,"scroll and hover never modify game mappings/order preferences");
}

void SteamManualAndEdges(const fs::path& folder){
    const auto steam=folder/L"SteamManualFixture",apps=steam/L"steamapps",cache=steam/L"appcache"/L"librarycache";
    fs::create_directories(apps/L"common");fs::create_directories(cache);
    const auto custom=folder/L"steam-wall-custom.jpg",invalid=folder/L"steam-wall-invalid.jpg";
    ColorJpeg(custom,200,20,200);Text(invalid,"not an image");
    const auto file=folder/L"steam-manual.json",prefs=fs::path(file.wstring()+L".games");
    auto order=Json::array();
    for(unsigned i=0;i<7;++i){
        const auto id=std::to_string(4294967200ull+i),name="WallFixture"+std::to_string(i);
        const std::wstring wid(id.begin(),id.end()),wname(name.begin(),name.end());
        fs::create_directory(apps/L"common"/wname);
        Text(apps/(L"appmanifest_"+wid+L".acf"),"\"AppState\" { \"appid\" \""+id+"\" \"name\" \""+name+"\" \"installdir\" \""+name+"\" }");
        if(i!=1)ColorJpeg(cache/(wid+L"_library_600x900.jpg"),i==0?220:15,i==6?220:20,i>0&&i<6?220:15);
        order.push_back(id);
    }
    const auto first=order[0].get<std::string>(),missing=order[1].get<std::string>(),last=order[6].get<std::string>();
    Text(prefs,Json{{"version",2},{"automatic",false},{"folders",Json::array({steam.u8string()})},{"order",order}}.dump());
    std::wstring chosen=custom.native();
    const auto row=[](CanvasFeature& f,const std::string& id){const auto state=f.Settings();for(const auto& g:state["games"])if(g["id"]==id)return g;return Json::object();};
    const auto wait=[](HiddenWindow& win,int ms){const auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);do{win.Pump();Sleep(8);}while(std::chrono::steady_clock::now()<end);};
    struct Bounds{int minX=480,maxX=-1;size_t n=0;};
    const auto colorBounds=[](const WidgetBitmap& b,int color){
        Bounds out;
        for(unsigned y=0;y<b.height;++y)for(unsigned x=0;x<b.width;++x){
            const auto p=b.pixels[static_cast<size_t>(y)*b.width+x];const auto r=(p>>16)&255,g=(p>>8)&255,bl=p&255;
            if((p>>24)>220&&((color==0&&r>170&&g<70&&bl<70)||(color==1&&r<70&&g>170&&bl<70)||(color==2&&r>150&&g<70&&bl>150))){
                out.minX=std::min(out.minX,static_cast<int>(x));out.maxX=std::max(out.maxX,static_cast<int>(x));++out.n;
            }
        }
        return out;
    };
    const auto drawReady=[&](CanvasFeature& f,HiddenWindow& win,int color){
        auto b=Render(f,480,220);
        const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(colorBounds(b,color).n<1000&&std::chrono::steady_clock::now()<end){wait(win,25);b=Render(f,480,220);}
        return b;
    };
    const auto loaded=[&](CanvasFeature& f,HiddenWindow& win){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);while(f.Settings().value("loading",true)&&std::chrono::steady_clock::now()<end)wait(win,25);Check(f.Settings()["games"].size()==7,"manual wall fixture loaded");};
    {
        auto f=MakeSteamCanvasFeatureForTest(file.u8string(),[&](HWND){return chosen;});HiddenWindow win(*f);
        f->SetHost({[]{},[]{},[]{},{}});f->Running(win.hwnd,true);f->Visible(true);
        struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*f,win.hwnd};
        loaded(*f,win);
        Check(!row(*f,missing).value("hasCover",true)&&row(*f,missing)["customCover"]=="","missing poster explicit in game list");
        Check(!f->HandleSetting("pickCover",Json{{"id",missing},{"path",custom.u8string()}},win.hwnd),"reject unapproved raw path");
        Check(!f->HandleSetting("pickCover",Json{{"id","1"}},win.hwnd),"reject unknown game id");
        Check(f->HandleSetting("pickCover",Json{{"id",missing}},win.hwnd),"manual wall cover chosen via real handler");
        const auto customRow=row(*f,missing);
        Check(customRow["coverSource"]=="custom"&&customRow.value("customCoverReady",false)&&customRow["customCover"]=="selected",
            "manual wall cover settings show valid status only");
        Check(customRow.dump().find("steam-wall-custom.jpg")==std::string::npos&&customRow.dump().find(custom.u8string())==std::string::npos,
            "custom poster path and filename stay in private preferences");
        auto b=drawReady(*f,win,2);Check(colorBounds(b,2).n>1000,"manual poster renders for missing game");
        chosen=invalid.native();
        Check(!f->HandleSetting("pickCover",Json{{"id",missing}},win.hwnd)&&row(*f,missing)["coverSource"]=="custom","invalid image rejected without replacing prior cover");
        Check(fs::exists(custom)&&fs::exists(invalid),"original images preserved");
    }
    {
        auto f=MakeSteamCanvasFeature(file.u8string());HiddenWindow win(*f);
        f->SetHost({[]{},[]{},[]{},{}});f->Running(win.hwnd,true);f->Visible(true);
        struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*f,win.hwnd};
        loaded(*f,win);
        Check(row(*f,missing)["coverSource"]=="custom"&&colorBounds(drawReady(*f,win,2),2).n>1000,"manual game poster persisted and reloaded");
        Check(f->HandleSetting("resetCover",Json{{"id",missing}},win.hwnd)&&row(*f,missing)["customCover"]=="","revert to missing Steam cache");
        Check(colorBounds(Render(*f,480,220),2).n==0&&fs::exists(custom),"revert removes only reference, not source file");
        auto idle=drawReady(*f,win,0);
        const auto restFirst=colorBounds(idle,0);
        Check(restFirst.n>1000&&!(idle.pixels[0]>>24)&&!(idle.pixels[479]>>24)&&!(idle.pixels[100*480+2]>>24),"no full wall alpha background, only individual cards");
        const UINT dpi=std::max(96u,GetDpiForWindow(win.hwnd));
        const auto client=[&](int x,int y){return MAKELPARAM(MulDiv(x,static_cast<int>(dpi),96),MulDiv(y,static_cast<int>(dpi),96));};
        SendMessageW(win.hwnd,WM_MOUSEMOVE,0,client(restFirst.minX+8,150));wait(win,480);
        auto firstHot=colorBounds(Render(*f,480,220),0);
        Check(firstHot.n>restFirst.n*1.20&&firstHot.minX>=8&&firstHot.maxX-firstHot.minX>(restFirst.maxX-restFirst.minX)*1.12,"leftmost hover enlarges full artwork, not clipped by left edge");
        SendMessageW(win.hwnd,WM_MOUSELEAVE,0,0);wait(win,400);
        POINT pt{GET_X_LPARAM(client(460,150)),GET_Y_LPARAM(client(460,150))};ClientToScreen(win.hwnd,&pt);
        SendMessageW(win.hwnd,WM_MOUSEHWHEEL,MAKEWPARAM(0,static_cast<WORD>(8*WHEEL_DELTA)),MAKELPARAM(pt.x,pt.y));wait(win,650);
        SendMessageW(win.hwnd,WM_MOUSELEAVE,0,0);wait(win,400);
        const auto restLast=colorBounds(drawReady(*f,win,1),1);
        Check(restLast.n>1000&&restLast.maxX>370,"last game reached by actual continuous scroll");
        SendMessageW(win.hwnd,WM_MOUSEMOVE,0,client(restLast.maxX-8,150));wait(win,480);
        const auto lastHot=colorBounds(Render(*f,480,220),1);
        Check(lastHot.n>restLast.n*1.20&&lastHot.maxX<=471&&lastHot.maxX-lastHot.minX>(restLast.maxX-restLast.minX)*1.12,"rightmost hover enlarges full artwork, not clipped by right edge");
        Check(row(*f,first)["coverSource"]=="steam"&&row(*f,last)["coverSource"]=="steam","manual override leaves other Steam posters alone");
    }
}
void GameCoverFixture(const fs::path& folder){
    const auto root=folder/L"GameCoverFixture",apps=root/L"steamapps",cache=root/L"appcache"/L"librarycache";
    const auto gameA=apps/L"common"/L"LocalPosterGame",gameB=apps/L"common"/L"CachedPosterGame",gameC=apps/L"common"/L"MissingPosterGame";
    fs::create_directories(gameA);fs::create_directories(gameB);fs::create_directories(gameC);fs::create_directories(cache);
    const auto jpeg=[](const fs::path& file,UINT w,UINT h,BYTE red,BYTE green,BYTE blue){
        ComPtr<IWICImagingFactory> f;ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> properties;WICPixelFormatGUID fmt=GUID_WICPixelFormat24bppBGR;
        Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&f)))&&SUCCEEDED(f->CreateStream(&stream))&&SUCCEEDED(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE))&&SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder))&&SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))&&SUCCEEDED(encoder->CreateNewFrame(&frame,&properties))&&SUCCEEDED(frame->Initialize(properties.Get()))&&SUCCEEDED(frame->SetSize(w,h))&&SUCCEEDED(frame->SetPixelFormat(&fmt))&&IsEqualGUID(fmt,GUID_WICPixelFormat24bppBGR),"prepare synthetic standalone game art");
        std::vector<BYTE> data(static_cast<size_t>(w)*h*3);for(size_t i=0;i<data.size();i+=3){data[i]=blue;data[i+1]=green;data[i+2]=red;}
        Check(SUCCEEDED(frame->WritePixels(h,w*3,static_cast<UINT>(data.size()),data.data()))&&SUCCEEDED(frame->Commit())&&SUCCEEDED(encoder->Commit()),"write synthetic game cover");
    };
    Text(apps/L"appmanifest_4294967200.acf",u8"\"AppState\" { \"appid\" \"4294967200\" \"name\" \"Actual local title\" \"name_localized\" { \"schinese\" \"\u672c\u5730\u4e2d\u6587\u540d\" } \"installdir\" \"LocalPosterGame\" }");
    Text(apps/L"appmanifest_4294967201.acf",R"("AppState" { "appid" "4294967201" "name" "Steam cached title" "installdir" "CachedPosterGame" })");
    Text(apps/L"appmanifest_4294967202.acf",R"("AppState" { "appid" "4294967202" "name" "No actual cover" "installdir" "MissingPosterGame" })");
    jpeg(gameA/L"cover.jpg",20,32,225,18,22);
    jpeg(gameA/L"library_hero.jpg",32,20,15,220,25);
    jpeg(cache/L"4294967200_library_600x900.jpg",20,32,18,22,225);
    jpeg(cache/L"4294967200_library_hero.jpg",32,20,225,220,15);
    jpeg(cache/L"4294967201_library_600x900.jpg",20,32,18,22,225);
    jpeg(cache/L"4294967201_library_hero.jpg",32,20,225,220,15);
    jpeg(gameC/L"random_texture.jpg",20,32,220,18,22);
    const auto custom=folder/L"manual-game-cover.jpg",bad=folder/L"invalid-game-cover.jpg",moved=folder/L"manual-game-cover-moved.jpg";
    jpeg(custom,36,18,210,18,220);Text(bad,"not an image");
    const auto fileA=folder/L"cover-instance-a.json",fileB=folder/L"cover-instance-b.json";
    const auto seed=[&](const fs::path& file,const char* selected,const char* customAlias){
        Text(fs::path(file.wstring()+L".gamecover"),Json{{"version",2},{"automatic",false},{"folders",Json::array({root.u8string()})},{"selectedId",selected},{"customCover",""},{"aliases",Json{{selected,customAlias}}}}.dump());
    };
    seed(fileA,"4294967200",u8"\u6211\u7684\u5c01\u9762");seed(fileB,"4294967201","Other card");
    std::wstring nextPick=custom.wstring();std::vector<std::string> launches;
    auto a=MakeGameCoverCanvasFeatureForTest(fileA.u8string(),[&](const std::string& id){launches.push_back(id);},[&](HWND){return nextPick;});
    auto b=MakeGameCoverCanvasFeatureForTest(fileB.u8string(),[&](const std::string& id){launches.push_back(id);});
    HiddenWindow wa(*a),wb(*b);
    const auto highest=glass_scope::ForInstance(glass_scope::CanvasGameCover,glass_scope::LimitOf(glass_scope::CanvasGameCover)-1);
    const auto base=glass_scope::CanvasGameCover;const float round28=28,square0=0;
    struct ResetCorner{uint32_t a,b;~ResetCorner(){widget_corner::Set(a,nullptr);widget_corner::Set(b,nullptr);}} restoreCorner{highest,base};
    widget_corner::Set(highest,&round28);widget_corner::Set(base,&square0);
    Check(widget_corner::Resolve(highest,22)==28&&widget_corner::Resolve(base,22)==0,"highest valid game-cover instance corner scope is independently stored");
    CanvasFeatureHost firstHost,secondHost;
    firstHost.repaint=[]{};
    firstHost.cornerRadius=[highest](float w,float h){return widget_corner::PanelRadius(highest,w,h);};
    secondHost.repaint=[]{};
    secondHost.cornerRadius=[base](float w,float h){return widget_corner::PanelRadius(base,w,h);};
    a->SetHost(std::move(firstHost));b->SetHost(std::move(secondHost));

    a->Running(wa.hwnd,true);b->Running(wb.hwnd,true);
    struct Stop{CanvasFeature& f;HWND hwnd;~Stop(){f.Running(hwnd,false);}} stopA{*a,wa.hwnd},stopB{*b,wb.hwnd};
    const auto pump=[&](int ms){const auto end=std::chrono::steady_clock::now()+std::chrono::milliseconds(ms);do{wa.Pump();Sleep(10);}while(std::chrono::steady_clock::now()<end);};
    const auto catalogEnd=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while((a->Settings().value("loading",true)||b->Settings().value("loading",true))&&std::chrono::steady_clock::now()<catalogEnd)pump(25);
    const auto initialA=a->Settings(),initialB=b->Settings();
    Check(initialA["games"].size()==3&&initialB["games"].size()==3&&initialA["selectedId"]=="4294967200"&&initialB["selectedId"]=="4294967201","two independent single-game instances read same installed catalog");
    Check(initialA["selectedTitle"]==u8"\u6211\u7684\u5c01\u9762"&&initialB["selectedAlias"]=="Other card","aliases and selection independent per instance");
    bool localized=false,missing=false;
    for(const auto& game:initialA["games"]){
        if(game["id"]=="4294967200")localized=game["name"]==u8"\u672c\u5730\u4e2d\u6587\u540d";
        if(game["id"]=="4294967202")missing=!game.value("hasCover",true);
    }
    Check(localized&&missing,"actual local Chinese manifest name preferred and random texture not treated as cover");
    const auto pixels=[&](const WidgetBitmap& b,unsigned channel)->size_t{
        return static_cast<size_t>(std::count_if(b.pixels.begin(),b.pixels.end(),[&](uint32_t p){
            const auto red=(p>>16)&255,green=(p>>8)&255,blue=p&255;
            if((p>>24)<220)return false;
            switch(channel){
                case 0:return red>160&&green<70&&blue<70;
                case 1:return green>160&&red<70&&blue<70;
                case 2:return blue>160&&red<70&&green<70;
                case 3:return red>160&&green>160&&blue<70;
                default:return red>160&&green<70&&blue>160;
            }
        }));
    };
    const auto waitArt=[&](CanvasFeature& feature,unsigned w,unsigned h,unsigned color){
        auto bitmap=Render(feature,w,h);const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(6);
        while(pixels(bitmap,color)<2000&&std::chrono::steady_clock::now()<end){pump(25);bitmap=Render(feature,w,h);}
        Check(pixels(bitmap,color)>=2000,"render actual selected local artwork, expected source color");
        Check(feature.Settings().value("coverReady",false),"selected real cover marked ready");
        return bitmap;
    };
    auto portrait=waitArt(*a,320,380,0);
    Check(a->Settings()["coverSource"]=="installed","actual installation portrait preferred over Steam cache");
    Check((portrait.pixels[1*320+1]>>24)==0&&(portrait.pixels[30*320+40]>>24)>220,"actual large artwork alpha clipped at configured radius 28");
    widget_corner::Set(highest,&square0);
    auto square=Render(*a,320,380);
    Check((square.pixels[1*320+1]>>24)>220,"radius 0 immediately restores square artwork, same decoded poster");
    widget_corner::Set(highest,&round28);
    portrait=Render(*a,320,380);
    Check((portrait.pixels[1*320+1]>>24)==0&&widget_corner::Resolve(base,22)==0,"radius changes highest slot only, no image reload or sibling changes");

    for(unsigned y=352;y<380;++y)for(unsigned x=0;x<320;++x)Check((portrait.pixels[static_cast<size_t>(y)*320+x]>>24)==0,"cover idle title gutter is entirely transparent");
    const auto dpi=GetDpiForWindow(wa.hwnd);const auto effective=dpi?dpi:96u;
    const auto center=MAKELPARAM(MulDiv(160,static_cast<int>(effective),96),MulDiv(150,static_cast<int>(effective),96));
    SendMessageW(wa.hwnd,WM_MOUSEMOVE,0,center);pump(300);
    const auto hover=Render(*a,320,380);
    size_t titleInk=0;for(unsigned y=352;y<380;++y)for(unsigned x=0;x<320;++x)if((hover.pixels[static_cast<size_t>(y)*320+x]>>24)>30)++titleInk;
    Check(titleInk>40,"standalone cover hover reveals separate name in reserved gutter");
    Check(a->Event(wa.hwnd,WM_LBUTTONDOWN,0,center).has_value()&&a->Event(wa.hwnd,WM_LBUTTONUP,0,center).has_value()&&launches.empty(),"single click never launches selected game");
    Check(a->Event(wa.hwnd,WM_LBUTTONDBLCLK,0,center).has_value()&&launches==std::vector<std::string>{"4294967200"},"double-click dispatch validates selected ID using inert launch fixture");
    SendMessageW(wa.hwnd,WM_MOUSELEAVE,0,0);pump(250);
    waitArt(*a,520,300,1);Check(a->Settings()["coverSource"]=="installed","landscape uses known game installation hero art");
    const auto sibling=waitArt(*b,320,380,2);Check(b->Settings()["coverSource"]=="steam"&&(sibling.pixels[1*320+1]>>24)>220,"independent sibling remains square, actual cached Steam portrait");
    waitArt(*b,520,300,3);Check(b->Settings()["coverSource"]=="steam","landscape fallback uses actual cached Steam hero");
    Check(!a->HandleSetting("pickCover",Json{{"path",custom.u8string()}},wa.hwnd),"manual cover accepts native picker only");
    Check(a->HandleSetting("pickCover",Json::object(),wa.hwnd),"pick validated synthetic local custom image");
    waitArt(*a,320,380,4);Check(a->Settings()["coverSource"]=="custom"&&a->Settings().value("customCoverReady",false),"manual cover highest priority even portrait geometry");
    nextPick=bad.wstring();Check(!a->HandleSetting("pickCover",Json::object(),wa.hwnd)&&a->Settings()["customCover"]==fs::canonical(custom).u8string(),"reject invalid image without replacing valid custom reference");
    Check(a->HandleSetting("resetCover",Json::object(),wa.hwnd),"reset custom cover reference");
    waitArt(*a,320,380,0);Check(fs::is_regular_file(custom)&&a->Settings()["coverSource"]=="installed","reset reverts to actual installed cover without deleting image");
    nextPick=custom.wstring();Check(a->HandleSetting("pickCover",Json::object(),wa.hwnd),"restore manual fixture reference");
    fs::rename(custom,moved); // simulate missing reference, only owned temp fixture
    Check(a->HandleSetting("refresh",Json::object(),wa.hwnd),"refresh after local custom fixture moved");
    waitArt(*a,320,380,0);Check(a->Settings()["coverSource"]=="installed"&&!a->Settings().value("customCoverReady",true)&&fs::is_regular_file(moved),"missing custom automatically falls back actual installation cover");
    fs::rename(moved,custom);
    Check(a->HandleSetting("resetCover",Json::object(),wa.hwnd),"clear missing-custom reference");
    Check(!a->HandleSetting("selectGame",Json{{"id","invalid"}},wa.hwnd)&&!a->HandleSetting("setAlias",Json{{"id","4294967200"},{"value","bad\nalias"}},wa.hwnd),"reject invalid selected ID and control-character alias");
    Check(a->HandleSetting("setAlias",Json{{"id","4294967200"},{"value",u8"\u65b0\u6807\u9898"}},wa.hwnd),"save per-card Chinese title alias");
    Check(a->Settings()["selectedTitle"]==u8"\u65b0\u6807\u9898"&&b->Settings()["selectedTitle"]=="Other card","alias edit is instance-scoped");
    Check(a->HandleSetting("selectGame",Json{{"id","4294967202"}},wa.hwnd),"select actual installed game without cached artwork");
    Render(*a,320,380);Check(!a->Settings().value("coverReady",true)&&a->Settings()["coverSource"]=="","missing cover remains explicit empty state, no fabricated art");
    Check(a->HandleSetting("selectGame",Json{{"id","4294967200"}},wa.hwnd),"reselect earlier game");
    waitArt(*a,320,380,0);
    auto reloaded=MakeGameCoverCanvasFeature(fileA.u8string());auto reloadedB=MakeGameCoverCanvasFeature(fileB.u8string());
    Check(reloaded->Settings()["selectedId"]=="4294967200"&&reloaded->Settings()["selectedAlias"]==u8"\u65b0\u6807\u9898"&&reloadedB->Settings()["selectedId"]=="4294967201"&&reloadedB->Settings()["selectedAlias"]=="Other card","independent selected IDs and alias preferences persist");
    Check(fs::is_regular_file(custom)&&fs::is_regular_file(bad)&&fs::is_regular_file(gameA/L"cover.jpg")&&fs::is_regular_file(cache/L"4294967201_library_600x900.jpg"),"all source cover files remain intact");
}

void LocalProgramCoverFixture(const fs::path& folder){
    const auto game=folder/L"NonSteamGame",bin=game/L"Binaries"/L"Win64",links=folder/L"LocalProgramLinks",missing=folder/L"NonSteamNoArt";
    fs::create_directories(bin);fs::create_directories(links);fs::create_directories(missing);
    const auto exe=bin/L"GameClient.exe",emptyExe=missing/L"NoArt.exe",bad=missing/L"not-launchable.txt";
    Text(exe,"inert executable filename fixture, never launched");Text(emptyExe,"inert missing-art fixture");Text(bad,"not an executable");
    ColorJpeg(game/L"cover.jpg",225,18,20,36,54);ColorJpeg(game/L"library_hero.jpg",18,220,25,54,36);
    const auto custom=folder/L"local-program-manual.jpg";ColorJpeg(custom,23,25,225,36,54);
    const auto link=links/L"ShortcutTitle.lnk",invalidLink=links/L"NotExe.lnk";
    const auto shortcut=[&](const fs::path& from,const fs::path& target){
        ComPtr<IShellLinkW> shell;ComPtr<IPersistFile> persist;
        Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell)))&&
              SUCCEEDED(shell->SetPath(target.c_str()))&&SUCCEEDED(shell->SetArguments(L"--inert-test-argument"))&&
              SUCCEEDED(shell.As(&persist))&&SUCCEEDED(persist->Save(from.c_str(),TRUE)),"create real isolated Windows shortcut");
    };
    shortcut(link,exe);shortcut(invalidLink,bad);
    Check(canvas_location::ProgramFolder(link)==fs::canonical(bin)&&canvas_location::ProgramFolder(exe)==fs::canonical(bin),"file location resolves real local shortcut target without execution");
    Check(canvas_location::ProgramFolder(folder/L"missing.exe").empty(),"missing file location cannot open unrelated folder");
    const auto config=folder/L"manual-program.json";
    Text(fs::path(config.wstring()+L".gamecover"),Json{{"version",2},{"automatic",false},
        {"folders",Json::array({(folder/L"GameCoverFixture").u8string()})},{"selectedId",""},{"customCover",""},{"aliases",Json::object()}}.dump());
    std::wstring programPick=exe.wstring(),coverPick=custom.wstring();std::vector<std::string> launches;
    auto card=MakeGameCoverCanvasFeatureForTest(config.u8string(),[&](const std::string& v){launches.push_back(v);},[&](HWND){return coverPick;},[&](HWND){return programPick;});
    HiddenWindow win(*card);CanvasFeatureHost host;host.repaint=[]{};card->SetHost(std::move(host));
    card->Running(win.hwnd,true);struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*card,win.hwnd};
    const auto pump=[&]{win.Pump();Sleep(10);};
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(card->Settings().value("loading",true)&&std::chrono::steady_clock::now()<deadline)pump();
    Check(!card->Settings().value("loading",true),"local picker fixture Steam catalog settled");
    Check(!card->HandleSetting("pickProgram",Json{{"path",exe.u8string()}},win.hwnd),"local program accepts native picker only");
    Check(card->HandleSetting("pickProgram",Json::object(),win.hwnd),"choose local executable with no Steam mapping");
    Check(card->Settings()["selectedId"]=="local"&&card->Settings()["programPath"]==fs::canonical(exe).u8string()&&
        card->Settings()["selectedTitle"]=="GameClient"&&card->Settings().value("selectedAvailable",false),"manual local selection published through settings");
    const auto waitArt=[&](unsigned w,unsigned h,unsigned channel,const char* source){
        auto bitmap=Render(*card,w,h);const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(6);
        const auto colorCount=[&]{return std::count_if(bitmap.pixels.begin(),bitmap.pixels.end(),[&](uint32_t p){
            const unsigned r=(p>>16)&255,g=(p>>8)&255,b=p&255;
            return (p>>24)>220&&(channel==0?r>160&&g<70&&b<70:channel==1?g>160&&r<70&&b<70:b>160&&r<70&&g<70);
        });};
        while(colorCount()<1000&&std::chrono::steady_clock::now()<end){pump();bitmap=Render(*card,w,h);}
        Check(colorCount()>=1000&&card->Settings().value("coverReady",false)&&card->Settings()["coverSource"]==source,"manual program renders actual selected local image");
    };
    waitArt(320,380,0,"installed");waitArt(520,300,1,"installed");
    Check(card->DragBodyAt(120,130),"local artwork remains draggable");
    const auto dpi=GetDpiForWindow(win.hwnd);const auto point=MAKELPARAM(MulDiv(120,dpi?dpi:96,96),MulDiv(130,dpi?dpi:96,96));
    Check(card->Event(win.hwnd,WM_LBUTTONDOWN,0,point).has_value()&&card->Event(win.hwnd,WM_LBUTTONUP,0,point).has_value()&&launches.empty(),"local single click never launches");
    Check(card->Event(win.hwnd,WM_LBUTTONDBLCLK,0,point).has_value()&&launches.size()==1&&launches[0]==fs::canonical(exe).u8string(),"double click invokes only inert local launch hook");
    for(const auto& rejected:{bad.wstring(),invalidLink.wstring(),(missing/L"Absent.exe").wstring(),std::wstring(L"\\\\invalid.example\\share\\remote.exe"),std::wstring(L"https://invalid.example/app.exe")}){
        programPick=rejected;
        Check(!card->HandleSetting("pickProgram",Json::object(),win.hwnd)&&card->Settings()["programPath"]==fs::canonical(exe).u8string(),"reject invalid or remote local target without changing current game");
    }
    programPick.clear();Check(card->HandleSetting("pickProgram",Json::object(),win.hwnd)&&card->Settings()["programPath"]==fs::canonical(exe).u8string(),"cancel picker keeps the program");
    programPick=link.wstring();Check(card->HandleSetting("pickProgram",Json::object(),win.hwnd)&&card->Settings()["programPath"]==fs::canonical(link).u8string()&&card->Settings()["selectedTitle"]=="ShortcutTitle","select actual local shortcut and retain original link");
    waitArt(320,380,0,"installed");
    Check(card->Event(win.hwnd,WM_LBUTTONDBLCLK,0,point).has_value()&&launches.size()==2&&launches[1]==fs::canonical(link).u8string(),"launch hook receives original shortcut rather than its target and preserves arguments");
    Check(card->HandleSetting("setAlias",Json{{"id","local"},{"value",u8"\u672c\u5730\u6e38\u620f"}},win.hwnd),"save local display title");
    auto restored=MakeGameCoverCanvasFeature(config.u8string());
    Check(restored->Settings()["selectedId"]=="local"&&restored->Settings()["programPath"]==fs::canonical(link).u8string()&&restored->Settings()["selectedTitle"]==u8"\u672c\u5730\u6e38\u620f","manual shortcut and title survive reload");
    programPick=emptyExe.wstring();Check(card->HandleSetting("pickProgram",Json::object(),win.hwnd),"choose local executable without artwork");
    Render(*card,320,380);Check(!card->Settings().value("coverReady",true)&&card->Settings()["coverSource"]==""&&card->DragBodyAt(120,130),"missing artwork is explicit and remains draggable");
    Check(card->Event(win.hwnd,WM_LBUTTONDBLCLK,0,point).has_value()&&launches.size()==3&&launches[2]==fs::canonical(emptyExe).u8string(),"local program launches via inert callback even before a cover is chosen");
    Check(card->HandleSetting("pickCover",Json::object(),win.hwnd),"choose manual cover for non-Steam program");waitArt(320,380,2,"custom");
    Check(card->HandleSetting("resetCover",Json::object(),win.hwnd),"restore automatic artwork with no matching cover");
    Render(*card,320,380);Check(!card->Settings().value("coverReady",true),"no fabricated cover after reset");
    Check(card->HandleSetting("selectGame",Json{{"id","4294967200"}},win.hwnd)&&card->Settings()["programPath"]==""&&card->Settings()["selectedId"]=="4294967200","switch from local program back to Steam");waitArt(320,380,0,"installed");
    Check(card->HandleSetting("clearGame",Json::object(),win.hwnd)&&card->Settings()["selectedId"]==""&&card->Settings()["programPath"]=="","clear current game selection");
    Check(fs::is_regular_file(exe)&&fs::is_regular_file(link)&&fs::is_regular_file(custom),"source program, shortcut and cover left intact");
    std::cout<<"PASS local program display, local/shortcut target artwork, alias and reload, custom fallback, inert launch and invalid targets\n";
}
void LocalFolderWallFixture(const fs::path& folder){
    const auto library=folder/L"FolderImportFixture",game=library/L"NestedGame",deploy=game/L"Win32"/L"deploy",other=library/L"OtherGame",ambiguous=library/L"Ambiguous",outside=folder/L"OtherOutside";
    fs::create_directories(deploy);fs::create_directories(game/L"artwork");fs::create_directories(other);fs::create_directories(ambiguous);fs::create_directories(outside);
    const auto nested=deploy/L"launcher.exe",second=other/L"OtherGame.exe";
    Text(nested,"inert nested launcher");Text(deploy/L"updater.exe","inert updater");Text(deploy/L"UniCrashReporter.exe","inert crash reporter");Text(game/L"uninstaller.exe","inert uninstaller");
    Text(second,"inert second game");Text(ambiguous/L"One.exe","inert");Text(ambiguous/L"Two.exe","inert");
    Text(outside/L"DoNotImport.exe","inert outside selection");
    const auto image=game/L"artwork"/L"poster.jpg";ColorJpeg(image,220,22,20,36,54);
    ColorJpeg(other/L"cover.png",20,220,30,36,54);
    const auto shortcut=game/L"launcher.exe.lnk";ComPtr<IShellLinkW> shell;ComPtr<IPersistFile> persist;
    Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell)))&&SUCCEEDED(shell->SetPath(nested.c_str()))&&SUCCEEDED(shell.As(&persist))&&SUCCEEDED(persist->Save(shortcut.c_str(),TRUE)),"create nested launcher shortcut");
    const auto config=folder/L"local-folder-wall.json";
    Text(fs::path(config.wstring()+L".games"),R"({"version":2,"automatic":false,"folders":[]})");
    std::wstring pickedFolder=library.wstring(),pickedProgram=second.wstring(),pickedCover=image.wstring();std::vector<std::string> launches;
    auto wall=MakeSteamCanvasFeatureForTest(config.u8string(),[&](HWND){return pickedCover;},[&](HWND){return pickedProgram;},[&](HWND){return pickedFolder;},[&](const std::string& value){launches.push_back(value);});
    HiddenWindow win(*wall);CanvasFeatureHost host;host.repaint=[]{};wall->SetHost(std::move(host));wall->Running(win.hwnd,true);
    struct End{CanvasFeature& feature;HWND hwnd;~End(){feature.Running(hwnd,false);}} end{*wall,win.hwnd};
    const auto pump=[&]{win.Pump();Sleep(10);};
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(wall->Settings().value("loading",true)&&std::chrono::steady_clock::now()<deadline)pump();
    Check(wall->HandleSetting("importFolder",Json::object(),win.hwnd),"library folder import accepted");
    auto state=wall->Settings();Check(state["importAdded"]==2&&state["importSkipped"]==1&&state["games"].size()==2,"folder import identifies two games, skips ambiguous game and ignores helper programs");
    std::string nestedId,otherId;
    for(const auto& row:state["games"]){
        Check(row.size()==9&&row.value("hasCover",false)&&row["customCover"]==""&&row.contains("programPath")&&row.contains("alias")&&row.dump().find(".jpg")==std::string::npos&&row.dump().find(".png")==std::string::npos,"local rows expose only selected launch reference and alias, not artwork paths");
        if(row["programPath"]==fs::canonical(shortcut).u8string())nestedId=row["id"].get<std::string>();
        if(row["programPath"]==fs::canonical(second).u8string())otherId=row["id"].get<std::string>();
    }
    Check(!nestedId.empty()&&!otherId.empty(),"import preserves shortcut arguments and exact executable selection");
    Check(wall->HandleSetting("setAlias",Json{{"id",nestedId},{"value","Nested title"}},win.hwnd),"local wall alias");
    Check(wall->HandleSetting("hide",Json{{"id",otherId}},win.hwnd),"local wall hide");
    Check(wall->HandleSetting("move",Json{{"from",nestedId},{"to",otherId}},win.hwnd),"local wall reorder");
    Check(wall->HandleSetting("pickCover",Json{{"id",nestedId}},win.hwnd),"local wall custom cover");
    Check(wall->HandleSetting("resetCover",Json{{"id",nestedId}},win.hwnd),"local wall reset cover");
    auto restored=MakeSteamCanvasFeature(config.u8string());
    HiddenWindow restoreWin(*restored);restored->Running(restoreWin.hwnd,true);const auto endWait=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(restored->Settings().value("loading",true)&&std::chrono::steady_clock::now()<endWait){restoreWin.Pump();Sleep(10);}
    const auto restoredState=restored->Settings();Check(restoredState["games"].size()==2&&restoredState["hiddenCount"]==1,"wall imported references and hide survive reload");
    const auto expectedOrder=wall->Settings()["games"];
    Check(restoredState["games"][0]["id"]==expectedOrder[0]["id"]&&restoredState["games"][1]["id"]==expectedOrder[1]["id"]&&
        std::any_of(restoredState["games"].begin(),restoredState["games"].end(),[&](const auto& g){return g["id"]==nestedId&&g["name"]=="Nested title";}),"wall alias and order survive reload");
    restored->Running(restoreWin.hwnd,false);
    Check(wall->HandleSetting("removeProgram",Json{{"id",otherId}},win.hwnd),"remove local game without deleting it");
    Check(wall->Settings()["games"].size()==1&&fs::is_regular_file(second),"remove only the local reference");
    Check(wall->HandleSetting("pickProgram",Json::object(),win.hwnd)&&wall->Settings()["games"].size()==2,"manual fallback adds selected local program");
    const auto cardConfig=folder/L"local-folder-card.json";
    Text(fs::path(cardConfig.wstring()+L".gamecover"),R"({"version":2,"automatic":false,"folders":[],"selectedId":"","customCover":""})");
    auto card=MakeGameCoverCanvasFeatureForTest(cardConfig.u8string(),[&](const std::string& value){launches.push_back(value);},{},{},[&](HWND){return pickedFolder;});
    HiddenWindow cardWin(*card);CanvasFeatureHost cardHost;cardHost.repaint=[]{};card->SetHost(std::move(cardHost));card->Running(cardWin.hwnd,true);
    End cardEnd{*card,cardWin.hwnd};
    pickedFolder=game.wstring();
    Check(card->HandleSetting("importFolder",Json::object(),cardWin.hwnd)&&card->Settings()["programPath"]==fs::canonical(shortcut).u8string(),"single card chooses game folder without browsing for executable");
    auto frame=Render(*card,320,380);const auto artDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
    while(!card->Settings().value("coverReady",false)&&std::chrono::steady_clock::now()<artDeadline){cardWin.Pump();Sleep(10);frame=Render(*card,320,380);}
    Check(card->Settings().value("coverReady",false)&&card->Settings()["coverSource"]=="installed","nested launcher reads actual root artwork");
    pickedFolder=library.wstring();
    Check(card->HandleSetting("importFolder",Json::object(),cardWin.hwnd)&&card->Settings()["folderCandidates"].size()==2,"single card exposes named game choices for library root");
    Check(card->HandleSetting("selectFolderGame",Json{{"index",0u}},cardWin.hwnd)&&card->Settings()["folderCandidates"].empty(),"select a discovered game by checked index");
    Check(!card->HandleSetting("selectFolderGame",Json{{"index",0u}},cardWin.hwnd),"stale selection rejected");
    Check(launches.empty()&&fs::is_regular_file(nested)&&fs::is_regular_file(shortcut)&&fs::is_regular_file(image),"import, hide, remove and inspect do not execute or modify game files");
    std::cout<<"PASS folder-first single poster and hybrid game wall imported local programs, skip ambiguous/updater, persisted order/alias/hide and actual artwork\\n";
}
void OnlineCoverFixture(const fs::path& folder){
    const auto root=folder/L"OnlineCoverFixture",game=root/L"FixtureGame",empty=root/L"MissingArt";
    fs::create_directories(game);fs::create_directories(empty);
    const auto exe=game/L"FixtureGame.exe",other=empty/L"OtherGame.exe";Text(exe,"inert");Text(other,"inert");
    const auto original=game/L"cover.jpg",existing=game/L"ayu-cover-620.jpg",jpeg=folder/L"online-fixture.jpg";
    ColorJpeg(original,20,220,20,600,900);Text(existing,"existing file must not be overwritten");ColorJpeg(jpeg,220,25,20,600,900);
    std::ifstream image(jpeg,std::ios::binary);const std::string bytes{std::istreambuf_iterator<char>(image),{}};
    const auto config=root/L"fixture.json";
    Text(fs::path(config.wstring()+L".games"),Json{{"version",2},{"automatic",false},{"folders",Json::array()},{"localPrograms",{{"local-1",exe.u8string()},{"local-2",other.u8string()}}}}.dump());
    using namespace lume::shell::online_game_cover;
    std::atomic<unsigned> requests{0};std::atomic_bool cancelledRequest{false},cancelRequestStarted{false};
    const Transport fixture=[&](Host host,std::wstring_view path,size_t limit,const CancelSignal& cancel)->Reply{
        ++requests;Check(limit<=4*1024*1024,"bounded online response");
        if(host==Host::GogCatalog){if(path.find(L"OfflineTest")!=std::wstring_view::npos)return {};return {200,"application/json",R"({"products":[]})"};}
        if(host==Host::Store){
            if(path.find(L"CancelTest")!=std::wstring_view::npos){cancelRequestStarted=true;WaitForSingleObject(cancel.Handle(),2000);cancelledRequest=cancel.Cancelled();return {};}
            if(path.find(L"OfflineTest")!=std::wstring_view::npos)return {};
            Check(path==SearchPath("Portal 2")||path==SearchPath("Portal 2",true),"only explicit encoded game name sent to fixed store");
            return {200,"application/json",R"({"items":[{"type":"app","id":620,"name":"Portal 2"},{"type":"bundle","id":1,"name":"Wrong type"},{"type":"app","id":620,"name":"Duplicate"},{"type":"app","id":6200,"name":"Portal 2 Complete Edition"},{"type":"app","id":999,"name":"Unrelated game"}]})"};
        }
        if(host==Host::AssetMetadata){Check(path==AssetMetadataPath("620")||path==AssetMetadataPath("620",true),"metadata request bound to app");return {503,"",{}};}
        if(host==Host::Images){Check(path==L"/store_item_assets/steam/apps/620/library_600x900.jpg","exact user-selected portrait only");return {404,"",{}};}
        Check(host==Host::ImagesLegacy&&path==L"/steam/apps/620/library_600x900.jpg","404 retries only same app's known portrait CDN");
        return {200,"image/jpeg",bytes};
    };
    auto wall=MakeSteamCanvasFeatureForTest(config.u8string(),{},{},{},{},fixture);
    HiddenWindow window(*wall);wall->SetHost({[]{},[]{},[]{},{}});wall->Running(window.hwnd,true);
    struct End{CanvasFeature& f;HWND h;~End(){f.Running(h,false);}} end{*wall,window.hwnd};
    const auto pump=[&]{window.Pump();Sleep(10);};
    auto wait=[&]{const auto deadline=GetTickCount64()+5000;while(GetTickCount64()<deadline){pump();const auto state=wall->Settings();if(state.contains("online")&&state["online"]["mode"]=="idle")return state;}throw std::runtime_error("online fixture completion timed out");};
    const auto start=GetTickCount64();while(wall->Settings().value("loading",true)&&GetTickCount64()-start<3500)pump();
    Check(wall->Settings()["games"].size()==2&&requests==0,"initial and idle game wall never contacts network");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","C:\\Private\\Game.exe"}},window.hwnd)&&requests==0,"file path is rejected without outbound request");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","Portal 2"}},window.hwnd),"existing cover may be replaced by explicit online search");
    auto state=wait();Check(state["online"]["candidates"].size()==2&&state["online"]["candidates"][0]["id"]=="620","exact game candidate offered and duplicate/non-app excluded");
    Check(!wall->HandleSetting("downloadOnlineCover",Json{{"id","local-1"},{"candidate","999"}},window.hwnd),"unoffered AppID rejected before network");
    Check(wall->HandleSetting("loadOnlineThumbs",Json{{"id","local-1"},{"orientation","portrait"},{"ids",Json::array({"620"})}},window.hwnd),"visible candidate thumb request");
    {const auto until=GetTickCount64()+5000;while(GetTickCount64()<until){pump();state=wall->Settings();if(state["online"]["candidates"][0].contains("thumb")&&state["online"]["candidates"][0]["thumb"]["state"]=="ready")break;}}
    const auto thumb=state["online"]["candidates"][0]["thumb"]["image"].get<std::string>();
    Check(thumb.rfind("data:image/jpeg;base64,",0)==0&&thumb.size()<=16400&&!fs::exists(game/L"ayu-cover-620-1.jpg"),"bounded visible-row thumbnail never written to disk");
    Check(wall->HandleSetting("previewOnlineCover",Json{{"id","local-1"},{"candidate","620"}},window.hwnd),"preview selected candidate");
    state=wait();Check(state["online"]["preview"]["id"]=="620"&&state["online"]["preview"]["image"].get<std::string>().rfind("data:image/jpeg;base64,",0)==0&&!fs::exists(game/L"ayu-cover-620-1.jpg"),"bounded preview not written");
    Check(wall->HandleSetting("setOnlineOrientation",Json{{"orientation","landscape"}},window.hwnd)&&!wall->Settings()["online"].contains("preview"),"direction change releases old preview");
    Check(!wall->HandleSetting("downloadOnlineCover",Json{{"id","local-1"},{"candidate","620"},{"orientation","portrait"}},window.hwnd),"stale portrait confirmation rejected after orientation change");
    Check(!wall->Settings()["online"]["candidates"][0].contains("thumb"),"orientation change clears candidate thumbnails");
    Check(wall->HandleSetting("closeOnlineCover",Json::object(),window.hwnd)&&!wall->Settings().contains("online"),"closing clears preview");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","Portal 2"}},window.hwnd),"reopen search");
    wait();Check(wall->HandleSetting("previewOnlineCover",Json{{"id","local-1"},{"candidate","620"}},window.hwnd),"preview again");wait();
    const auto beforeConfirm=requests.load();
    Check(wall->HandleSetting("downloadOnlineCover",Json{{"id","local-1"},{"candidate","620"}},window.hwnd),"explicit candidate confirmation starts download");
    state=wait();Check(requests.load()==beforeConfirm&&state["online"]["saved"]==true&&state["games"][0]["coverSource"]=="online","portrait replacement committed after validation");
    const auto replacement=game/L"ayu-cover-620-1.jpg";Check(fs::is_regular_file(replacement)&&fs::is_regular_file(original),"explicit download saved in actual game directory without touching original image");
    std::ifstream collision(existing,std::ios::binary);Check(std::string(std::istreambuf_iterator<char>(collision),{})=="existing file must not be overwritten","existing reserved filename collision preserved");
    Check(wall->HandleSetting("resetCover",Json{{"id","local-1"}},window.hwnd)&&fs::is_regular_file(replacement)&&wall->Settings()["games"][0]["coverSource"]=="installed","restore clears override but neither original nor cached image is deleted");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-2"},{"query","Portal 2"}},window.hwnd),"missing poster search");
    wait();Check(wall->HandleSetting("downloadOnlineCover",Json{{"id","local-2"},{"candidate","620"}},window.hwnd),"download missing poster");state=wait();
    Check(state["online"]["saved"]==true&&fs::is_regular_file(empty/L"ayu-cover-620.jpg"),"missing poster downloaded to its own game folder");
    auto resumed=MakeSteamCanvasFeature(config.u8string());
    HiddenWindow second(*resumed);resumed->Running(second.hwnd,true);const auto until=GetTickCount64()+3500;
    while(resumed->Settings().value("loading",true)&&GetTickCount64()<until){second.Pump();Sleep(10);}
    Check(resumed->Settings()["games"][1]["coverSource"]=="online","downloaded cover reference survives restart");
    Check(resumed->HandleSetting("resetCover",Json{{"id","local-2"}},second.hwnd)&&!resumed->Settings()["games"][1].value("hasCover",true),"restoring missing auto cover does not reuse the reserved online file");
    resumed->Running(second.hwnd,false);
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","OfflineTest"}},window.hwnd),"start failure fixture");
    state=wait();Check(state["online"]["error"]=="search-unavailable"&&state["games"][0]["coverSource"]=="installed","offline failure preserves existing cover");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","CancelTest"}},window.hwnd),"start cancel fixture");
    const auto cancelStart=GetTickCount64()+1000;while(!cancelRequestStarted&&GetTickCount64()<cancelStart)pump();
    Check(cancelRequestStarted&&wall->HandleSetting("cancelOnlineCover",Json::object(),window.hwnd),"cancel running request");
    state=wait();Check(state["online"]["error"]=="cancelled"&&state["games"][0]["coverSource"]=="installed"&&cancelledRequest,"cancellation reaches worker and preserves cover");
    const Transport hashed=[&](Host host,std::wstring_view path,size_t,const CancelSignal&)->Reply{
        if(host==Host::AssetMetadata)return {200,"application/json",R"({"response":{"store_items":[{"appid":4115450,"assets":{"asset_url_format":"steam/apps/4115450/${FILENAME}?t=1793261976","library_capsule":"b42db0199ac5f681ea604e8a2abd62253debae38/library_capsule_schinese.jpg","library_capsule_2x":"b42db0199ac5f681ea604e8a2abd62253debae38/library_capsule_schinese_2x.jpg"}}]}})"};
        Check(host==Host::Images&&path==L"/store_item_assets/steam/apps/4115450/b42db0199ac5f681ea604e8a2abd62253debae38/library_capsule_schinese_2x.jpg?t=1793261976","official metadata hash and high resolution exact path");
        return {200,"image/jpeg",bytes};
    };
    CancelSignal signal;Check(Download("4115450",signal,hashed).bytes==bytes,"new-format metadata resolves exact portrait");
    const auto wideImage=root/L"wide.jpg";ColorJpeg(wideImage,20,25,220,900,600);std::ifstream wideFile(wideImage,std::ios::binary);const std::string wideBytes{std::istreambuf_iterator<char>(wideFile),{}};
    const Transport seasonal=[&](Host host,std::wstring_view path,size_t,const CancelSignal&)->Reply{
        if(host==Host::AssetMetadata)return {200,"application/json",R"({"response":{"store_items":[{"appid":3564740,"assets":{"asset_url_format":"steam/apps/3564740/${FILENAME}?t=1798207842","header":"8c2b5357b196ca9ed9674cbbcaf8129a1e0bba74/header_alt_assets_11.jpg"}}]}})"};
        Check(host==Host::Images&&path==L"/store_item_assets/steam/apps/3564740/8c2b5357b196ca9ed9674cbbcaf8129a1e0bba74/header_alt_assets_11.jpg?t=1798207842","official seasonal Steam header exact path");
        return {200,"image/jpeg",wideBytes};
    };
    Check(Download("3564740",signal,seasonal,true).bytes==wideBytes,"numbered alternate official Steam artwork is supported");
    const Transport gog=[&](Host host,std::wstring_view path,size_t,const CancelSignal&)->Reply{
        if(host==Host::GogCatalog)return {200,"application/json",R"({"products":[{"id":"1640424747","title":"The Witcher 3: Wild Hunt","productType":"game","coverVertical":"https://images.gog-statics.com/79ac87014addb87a16fb636a404ff8b667865f7059b9bc0a8438b69d17ddd88b.jpg","coverHorizontal":"https://images.gog-statics.com/536b00d90b91d9248d08aff37920d9706995337cb708cb69fa45e7900edf80b7.jpg"},{"id":"1","title":"Witcher 3 Untrusted","productType":"game","coverVertical":"https://evil.invalid/a.jpg"}]})"};
        Check(host==Host::GogImages,"GOG uses fixed image host only");
        if(path==L"/536b00d90b91d9248d08aff37920d9706995337cb708cb69fa45e7900edf80b7.jpg")return {200,"image/jpeg",wideBytes};
        Check(path==L"/79ac87014addb87a16fb636a404ff8b667865f7059b9bc0a8438b69d17ddd88b.jpg","GOG trusted hash path");
        return {200,"image/jpeg",bytes};
    };
    const auto gogFound=Search("Witcher 3",signal,gog,"gog");
    Check(gogFound.candidates.size()==2&&gogFound.candidates.front().id=="gog-1640424747","GOG candidate has namespaced ID");
    Check(DownloadCandidate(gogFound.candidates.front(),signal,gog).bytes==bytes&&DownloadCandidate(gogFound.candidates.front(),signal,gog,true).bytes==wideBytes,"GOG exact portrait and landscape");
    Check(DownloadCandidate(gogFound.candidates.back(),signal,gog).bytes.empty(),"untrusted GOG URL is never requested");
    Check(PreviewData(bytes,true).empty()&&PreviewData(wideBytes).empty()&&!PreviewData(wideBytes,true).empty(),"directional image validation");
    const Transport related=[&](Host host,std::wstring_view,size_t,const CancelSignal&)->Reply{
        if(host==Host::Store)return {200,"application/json",u8R"({"items":[{"type":"app","id":3564740,"name":"\u71d5\u4e91\u5341\u516d\u58f0"},{"type":"app","id":292030,"name":"The Witcher 3: Wild Hunt"},{"type":"app","id":292031,"name":"Witcher 30"},{"type":"app","id":292032,"name":"Witcher 2"},{"type":"app","id":292033,"name":"\u5deb\u5e08 3\uff1a\u72c2\u730e"},{"type":"app","id":292034,"name":"\u5deb\u5e08 2"}]})"};
        return {200,"application/json",R"({"products":[]})"};
    };
    const auto chinese=Search(u8"\u71d5\u4e91\u5341\u516d\u58f0",signal,related,"steam");
    Check(chinese.candidates.size()==1&&chinese.candidates.front().id=="3564740","unrelated Chinese search results excluded");
    const auto witcher=Search("The Witcher 3: Wild Hunt Complete Edition",signal,related,"steam");
    Check(witcher.candidates.size()==1&&witcher.candidates.front().id=="292030","English core title keeps exact sequel and rejects 2/30");
    const auto zhWitcher=Search(u8"\u5deb\u5e083",signal,related,"steam");
    Check(zhWitcher.candidates.size()==1&&zhWitcher.candidates.front().id=="292033","Chinese punctuation and spacing normalize without including wrong sequel");
    const auto fallbackRoot=root/L"protected-fixture",desk=root/L"synthetic-downloads";
    fs::create_directories(fallbackRoot);fs::create_directories(desk);
    const auto blockedGame=fallbackRoot/L"Protected.exe";Text(blockedGame,"inert");
    const auto fallbackConfig=root/L"fallback.json";
    Text(fs::path(fallbackConfig.wstring()+L".games"),Json{{"version",2},{"automatic",false},{"folders",Json::array()},{"localPrograms",{{"local-1",blockedGame.u8string()}}}}.dump());
    auto fallback=MakeSteamCanvasFeatureForTest(fallbackConfig.u8string(),{},{},{},{},fixture,true,desk.wstring());
    HiddenWindow fallbackWindow(*fallback);
    std::vector<std::wstring> revealedDownloads;CanvasFeatureHost downloadsFixture;
    downloadsFixture.revealFolder=[&](const std::wstring& path){revealedDownloads.push_back(path);};
    fallback->SetHost(std::move(downloadsFixture));fallback->Running(fallbackWindow.hwnd,true);
    auto waitFallback=[&]{const auto stop=GetTickCount64()+5000;while(GetTickCount64()<stop){fallbackWindow.Pump();Sleep(10);const auto result=fallback->Settings();if(result.contains("online")&&result["online"]["mode"]=="idle")return result;}throw std::runtime_error("downloads fallback timeout");};
    const auto fallbackUntil=GetTickCount64()+3500;while(fallback->Settings().value("loading",true)&&GetTickCount64()<fallbackUntil){fallbackWindow.Pump();Sleep(10);}
    Check(fallback->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","Portal 2"}},fallbackWindow.hwnd),"protected game fixture search");waitFallback();
    Check(fallback->HandleSetting("downloadOnlineCover",Json{{"id","local-1"},{"candidate","620"}},fallbackWindow.hwnd),"direct explicit use tries protected game dir");
    auto fallbackState=waitFallback();Check(fallbackState["online"]["error"]=="save-image"&&fallbackState["online"]["fallback"]["candidate"]=="620"&&fs::is_empty(desk)&&revealedDownloads.empty(),"write failure offers downloads without touching/opening it");
    const Json fallbackFields={{"id","local-1"},{"candidate","620"},{"orientation","portrait"}};
    Check(fallback->HandleSetting("saveOnlineDownloads",fallbackFields,fallbackWindow.hwnd),"explicit downloads save");
    fallbackState=waitFallback();const auto downloadsName=fallbackState["online"]["fallback"]["name"].get<std::string>();
    Check(!downloadsName.empty()&&fs::is_regular_file(desk/fs::u8path(downloadsName))&&fallbackState["online"]["savedLocation"]=="downloads"&&!fallbackState["games"][0].value("hasCover",true)&&revealedDownloads==std::vector<std::wstring>{desk.wstring()},"downloads is temporary, selected file folder opens once and original cover unchanged");
    Check(fallback->HandleSetting("loadOnlineMoved",fallbackFields,fallbackWindow.hwnd),"request load before file moved");
    Check(waitFallback()["online"]["error"]=="moved-cover-missing","not moved file never binds");
    const auto movedPath=fallbackRoot/fs::u8path(downloadsName);Text(movedPath,"wrong content");
    Check(fallback->HandleSetting("loadOnlineMoved",fallbackFields,fallbackWindow.hwnd),"request load wrong same-named content");
    Check(waitFallback()["online"]["error"]=="moved-cover-missing","wrong bytes never bind");
    fs::remove(movedPath);fs::rename(desk/fs::u8path(downloadsName),movedPath);
    Check(fallback->HandleSetting("loadOnlineMoved",fallbackFields,fallbackWindow.hwnd),"load moved original bytes");
    fallbackState=waitFallback();Check(fallbackState["online"]["saved"]==true&&fallbackState["games"][0]["coverSource"]=="online","only actual moved valid poster persists");
    fallback->Running(fallbackWindow.hwnd,false);
    const auto cardConfig=root/L"card.json";
    Text(fs::path(cardConfig.wstring()+L".gamecover"),Json{{"version",2},{"automatic",false},{"folders",Json::array()},{"selectedId","local"},{"programPath",exe.u8string()}}.dump());
    auto card=MakeGameCoverCanvasFeatureForTest(cardConfig.u8string(),{}, {},[&](HWND){return exe.wstring();},{},fixture);
    HiddenWindow cardWindow(*card);card->Running(cardWindow.hwnd,true);
    Check(card->HandleSetting("pickProgram",Json::object(),cardWindow.hwnd),"single card selects local program");
    auto cardWait=[&]{const auto deadline=GetTickCount64()+5000;while(GetTickCount64()<deadline){cardWindow.Pump();Sleep(10);const auto v=card->Settings();if(v.contains("online")&&v["online"]["mode"]=="idle")return v;}throw std::runtime_error("single card online timeout");};
    Check(card->HandleSetting("searchOnlineCover",Json{{"id","local"},{"query","Portal 2"}},cardWindow.hwnd),"single card online search");cardWait();
    Check(card->HandleSetting("previewOnlineCover",Json{{"id","local"},{"candidate","620"}},cardWindow.hwnd),"single card preview");
    Check(cardWait()["online"]["preview"]["id"]=="620","single card scoped preview");
    Check(card->HandleSetting("downloadOnlineCover",Json{{"id","local"},{"candidate","620"}},cardWindow.hwnd),"single card confirms poster");
    Check(cardWait()["online"]["saved"]==true&&!card->Settings()["customCover"].get<std::string>().empty(),"single card persists selected poster");
    Check(card->HandleSetting("resetCover",Json::object(),cardWindow.hwnd)&&card->Settings()["customCover"]=="","single restores automatic cover");
    card->Running(cardWindow.hwnd,false);
    std::cout<<"PASS online poster explicit search/selection, fixed hosts, 404 fallback, cancellation, existing-cover replacement, no overwrite and restore\\n";
}
void OnlineCoverPublicSmoke(){
    // Explicit developer-only command. Only a fixed public title is sent;
    // games and cover are synthetic fixtures in the unique Temp directory.
    Temp temp;Com com;const auto game=temp.root/L"Portal2Fixture";fs::create_directory(game);const auto exe=game/L"Portal2.exe";Text(exe,"inert");
    const auto config=temp.root/L"public-smoke.json";
    Text(fs::path(config.wstring()+L".games"),Json{{"version",2},{"automatic",false},{"folders",Json::array()},{"localPrograms",{{"local-1",exe.u8string()}}}}.dump());
    auto wall=MakeSteamCanvasFeature(config.u8string());HiddenWindow window(*wall);wall->Running(window.hwnd,true);
    struct End{CanvasFeature& f;HWND h;~End(){f.Running(h,false);}} end{*wall,window.hwnd};
    const auto deadline=GetTickCount64()+3500;
    while(wall->Settings().value("loading",true)&&GetTickCount64()<deadline){window.Pump();Sleep(10);}
    const auto wait=[&]{const auto stop=GetTickCount64()+19000;while(GetTickCount64()<stop){window.Pump();Sleep(10);const auto state=wall->Settings();if(state.contains("online")&&state["online"]["mode"]=="idle")return state;}throw std::runtime_error("public online smoke timeout");};
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query","Portal 2"}},window.hwnd),"public Steam search start");
    auto state=wait();if(!state["online"]["error"].get<std::string>().empty())std::cerr<<"PUBLIC_SEARCH_ERROR "<<state["online"]["error"]<<"\\n";
    Check(std::any_of(state["online"]["candidates"].begin(),state["online"]["candidates"].end(),[](const auto& c){return c["id"]=="620";}),"public Steam storefront returns Portal 2 (620)");
    Check(wall->HandleSetting("previewOnlineCover",Json{{"id","local-1"},{"candidate","620"}},window.hwnd),"public poster preview");state=wait();Check(state["online"].contains("preview")&&!state["online"]["preview"]["image"].get<std::string>().empty(),"public preview is available");
    Check(wall->HandleSetting("downloadOnlineCover",Json{{"id","local-1"},{"candidate","620"}},window.hwnd),"explicit public poster choice");
    state=wait();if(!state["online"]["error"].get<std::string>().empty())std::cerr<<"PUBLIC_POSTER_ERROR "<<state["online"]["error"]<<"\\n";
    Check(state["online"]["saved"]==true&&fs::is_regular_file(game/L"ayu-cover-620.jpg"),"actual project WinHTTP and portrait decoder save official poster only into fixture");
    Check(wall->HandleSetting("searchOnlineCover",Json{{"id","local-1"},{"query",u8"\u4f20\u9001\u95e8 2"}},window.hwnd),"UTF-8 public Chinese game-title search");
    state=wait();Check(state["online"]["error"]=="","public Chinese title request returns supported response");
    using namespace lume::shell::online_game_cover;
    CancelSignal cancel;
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"Phantom Blade Zero","4115450"},{"The Witcher 3: Wild Hunt","292030"},{"Witcher 3","292030"},{u8"\u71d5\u4e91\u5341\u516d\u58f0","3564740"},{"Where Winds Meet","3564740"}}){
        const auto found=Search(item.first,cancel,{},"steam");
        if(!found.error.empty())std::cerr<<"PUBLIC_SEARCH "<<item.second<<" "<<item.first<<" "<<found.error<<"\\n";
        Check(std::any_of(found.candidates.begin(),found.candidates.end(),[&](const auto& c){return c.id==item.second;}),"public game-title search returns matching AppID");
        const auto poster=Download(item.second,cancel);const auto portraitPreview=PreviewData(poster.bytes);
        if(poster.bytes.empty()||portraitPreview.empty())std::cerr<<"PUBLIC_PORTRAIT "<<item.second<<" "<<item.first<<" "<<(poster.error.empty()?"preview-unavailable":poster.error)<<"\\n";
        Check(!poster.bytes.empty()&&portraitPreview.rfind("data:image/jpeg;base64,",0)==0,"public current official portrait and preview");
        const auto horizontal=Download(item.second,cancel,{},true);const auto landscapePreview=PreviewData(horizontal.bytes,true);
        if(horizontal.bytes.empty()||landscapePreview.empty())std::cerr<<"PUBLIC_LANDSCAPE "<<item.second<<" "<<item.first<<" "<<(horizontal.error.empty()?"preview-unavailable":horizontal.error)<<"\\n";
        Check(!horizontal.bytes.empty()&&!landscapePreview.empty(),"public Steam landscape artwork and preview");
        std::cout<<"PASS public Steam "<<item.first<<" "<<item.second<<" portrait and landscape\\n";
    }
    const auto catalog=Search("The Witcher 3",cancel,{},"gog");
    const auto gog=std::find_if(catalog.candidates.begin(),catalog.candidates.end(),[](const auto& c){return !c.posterPath.empty()&&!c.horizontalPath.empty();});
    Check(gog!=catalog.candidates.end(),"public GOG catalog returns both artwork orientations");
    Check(!PreviewData(DownloadCandidate(*gog,cancel).bytes).empty()&&!PreviewData(DownloadCandidate(*gog,cancel,{},true).bytes,true).empty(),"public GOG real JPEG and PNG artwork previews");
    std::cout<<"PASS public GOG "<<gog->id<<" portrait and landscape\\n";
    std::cout<<"PASS real public Steam WinHTTP Portal 2 search, official portrait download, Chinese query; fixture only\\n";
}



void Features(const fs::path& folder){
    const auto ringPath=folder/L"ring.json",containerPath=folder/L"container.json",systemPath=folder/L"system.json";
    const auto localApp=folder/L"FixtureApp.lnk";Text(localApp,"synthetic fixture only, not executable");
    auto slots=Json::array();slots.push_back(localApp.u8string());for(int i=1;i<8;++i)slots.push_back("");
    Text(fs::path(ringPath.wstring()+L".apps"),Json{{"version",1},{"selected",0},{"apps",slots}}.dump());
    auto ring=MakeRingCanvasFeature(ringPath.u8string());
    {
        HiddenWindow window(*ring);
        ring->SetHost({[]{},[]{},[]{},{}});
        ring->Running(window.hwnd,true);
        struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Running(h,false);}} stop{*ring,window.hwnd};
        const auto idle=Render(*ring,340,340);
        Check(ring->InteractiveAt(170,170)&&!ring->InteractiveAt(0,0),"ring center interactive and corner remains available");
        const auto alpha=[](const WidgetBitmap& bmp,unsigned x,unsigned y){return bmp.pixels[y*bmp.width+x]>>24;};
        const auto countCenter=[&](const WidgetBitmap& bmp){unsigned n=0;for(unsigned y=145;y<190;++y)for(unsigned x=130;x<210;++x)if(alpha(bmp,x,y)>40)++n;return n;};
        Check(countCenter(idle)>40,"idle ring always paints center number and suffix");
        const auto markersOpaque=[&](const WidgetBitmap& bmp){
            const std::array<std::pair<unsigned,unsigned>,8> centers{{{170,93},{225,115},{247,170},{225,225},{170,247},{115,225},{93,170},{115,115}}};
            for(const auto& center:centers){unsigned peak=0;for(unsigned y=center.second-1;y<=center.second+1;++y)for(unsigned x=center.first-1;x<=center.first+1;++x)peak=std::max(peak,alpha(bmp,x,y));if(peak<250)return false;}
            return true;
        };
        const auto topRed=[&](const WidgetBitmap& bmp){
            const auto pixel=bmp.pixels[93*bmp.width+170];
            const auto r=(pixel>>16)&255u,g=(pixel>>8)&255u,b=pixel&255u;
            return r>g+50u&&r>b+50u&&r<180u&&g>=45u;
        };
        const auto dotInk=[&](const WidgetBitmap& bmp,unsigned cx,unsigned cy){
            unsigned n=0;for(unsigned y=cy-4;y<=cy+4;++y)for(unsigned x=cx-4;x<=cx+4;++x)if(alpha(bmp,x,y)>200)++n;
            return n;
        };
        Check(markersOpaque(idle)&&topRed(idle),"all eight dots have opaque centers and top position is red");
        const auto dpi=std::max(96u,GetDpiForWindow(window.hwnd));
        const auto point=[&](int x,int y){return MAKELPARAM(MulDiv(x,static_cast<int>(dpi),96),MulDiv(y,static_cast<int>(dpi),96));};
        const auto settle=[&]{const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(360);while(std::chrono::steady_clock::now()<deadline){window.Pump();Sleep(10);}};
        // Private message-only fixture, no actual cursor movement or app launch.
        SendMessageW(window.hwnd,WM_MOUSEMOVE,0,point(170,60));settle();
        const auto hot=Render(*ring,340,340);unsigned gained=0;
        for(unsigned y=14;y<105;++y)for(unsigned x=125;x<216;++x)if(alpha(idle,x,y)<10&&alpha(hot,x,y)>60)++gained;
        Check(gained>450,"ring hover creates a substantial raised glass tile with expanded bounds");
        SendMessageW(window.hwnd,WM_MOUSEMOVE,0,point(280,170));settle();
        const auto side=Render(*ring,340,340);
        Check(countCenter(side)>40&&markersOpaque(side)&&topRed(side)&&dotInk(side,247,170)>dotInk(idle,247,170),"hover position grows without fading other dots or moving red top marker");
        SendMessageW(window.hwnd,WM_MOUSELEAVE,0,0);settle();
        const auto neutral=Render(*ring,340,340);
        Check(countCenter(neutral)>40&&markersOpaque(neutral)&&topRed(neutral)&&dotInk(neutral,247,170)==dotInk(idle,247,170),"leaving clears hover, all opaque dots and red top marker remain");
        const auto readoutPixels=[](const WidgetBitmap& bmp){
            std::vector<uint32_t> result;
            for(unsigned y=145;y<190;++y)for(unsigned x=127;x<213;++x)result.push_back(bmp.pixels[y*bmp.width+x]);
            return result;
        };
        const auto beforeSettings=ring->Settings();
        const auto wheel=[&](int steps){
            POINT center{MulDiv(170,static_cast<int>(dpi),96),MulDiv(170,static_cast<int>(dpi),96)};
            Check(ClientToScreen(window.hwnd,&center)!=FALSE,"ring wheel screen coordinates");
            SendMessageW(window.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(steps*WHEEL_DELTA)),MAKELPARAM(center.x,center.y));
            settle();settle();
        };
        // The same application (fixed slot 03) first sits at right, then is
        // rotated to top. Its actual rendered center digits must be identical.
        wheel(-2);
        const auto rotated=Render(*ring,340,340);
        Check(readoutPixels(rotated)==readoutPixels(side)&&readoutPixels(rotated)!=readoutPixels(idle),
              "rotating fixed slot 03 to top preserves its original ordinal");
        Check(markersOpaque(rotated)&&topRed(rotated),"rotation retains the dark red top dot and opaque markers");
        wheel(3);
        const auto wrapped=Render(*ring,340,340);
        Check(readoutPixels(wrapped)!=readoutPixels(idle)&&readoutPixels(wrapped)!=readoutPixels(rotated),"wraparound selection renders distinct fixed slot 08");
        wheel(-1);
        const auto restored=Render(*ring,340,340);
        Check(readoutPixels(restored)==readoutPixels(idle)&&ring->Settings()==beforeSettings,
              "rotating back displays fixed slot 01 without changing persisted application order");
        std::cout<<"PASS ring fixed settings ordinal, rendered 03 rotation, wraparound 08, return 01, opaque top marker\n";
    }
    Text(fs::path(systemPath.wstring()+L".system-slots"),R"(["recycle","bluetooth","wifi"])");
    auto status=MakeSystemCanvasFeature(systemPath.u8string());Render(*status,420,152);
    {
        // Synthetic native status: no real recycle query, shell launch,
        // confirmation dialog or destructive action may occur in this fixture.
        int confirmations=0,clears=0,opens=0;bool approve=false;
        auto system=MakeSystemCanvasFeatureForTest(systemPath.u8string(),
            {true,[&]{++confirmations;return approve;},[&]{++clears;},
                [&](const std::string& id){Check(id=="recycle","single open button dispatches recycle only");++opens;}});
        HiddenWindow window(*system);
        std::vector<std::pair<int,int>> sizes;
        system->SetHost({[]{},[]{},[]{},[&](int w,int h){sizes.emplace_back(w,h);return true;},{}});
        system->Running(window.hwnd,true);system->Visible(true);
        struct Stop{CanvasFeature& f;HWND h;~Stop(){f.Visible(false);f.Running(h,false);}} stop{*system,window.hwnd};
        const auto alpha=[](const WidgetBitmap& bitmap,unsigned x,unsigned y){return bitmap.pixels[y*bitmap.width+x]>>24;};
        const auto ink=[&](const WidgetBitmap& bitmap,unsigned l,unsigned t,unsigned r,unsigned b){
            unsigned n=0;for(unsigned y=t;y<b;++y)for(unsigned x=l;x<r;++x)if(alpha(bitmap,x,y)>12)++n;return n;
        };
        const auto dpi=GetDpiForWindow(window.hwnd)?GetDpiForWindow(window.hwnd):96u;
        const auto point=[&](int x,int y){return MAKELPARAM(MulDiv(x,static_cast<int>(dpi),96),MulDiv(y,static_cast<int>(dpi),96));};
        const auto settle=[&]{const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(360);while(std::chrono::steady_clock::now()<deadline){window.Pump();Sleep(10);}};
        const auto count=[&](int n){Check(system->HandleSetting("setCount",Json{{"count",n}},window.hwnd),"fixture sets system style count");};
        const auto select=[&](int slot,const char* id){Check(system->HandleSetting("select",Json{{"slot",slot},{"id",id}},window.hwnd),"fixture selects active system shortcut");};
        // Optional visual proof: explicit destination only, foreground canvas
        // composited over a neutral synthetic backdrop (not captured desktop).
        wchar_t previewPath[32768]{};
        const DWORD pathLength=GetEnvironmentVariableW(L"AYU_SYSTEM_PREVIEW_DIR",previewPath,static_cast<DWORD>(std::size(previewPath)));
        const auto preview=[&](const wchar_t* name,unsigned w,unsigned h,const WidgetBitmap& bitmap){
            if(!pathLength)return;
            const fs::path destination(previewPath);
            Check(pathLength<std::size(previewPath)&&destination.is_absolute()&&fs::is_directory(destination),"explicit existing native preview directory");
            const auto save=[&](const WidgetBitmap& image,unsigned resolution){
                const auto file=destination/(std::wstring(name)+L"-"+std::to_wstring(resolution)+L".png");
                const unsigned stride=image.width*3;
                std::vector<BYTE> data(static_cast<std::size_t>(stride)*image.height);
                // Native foreground is premultiplied BGRA. Use neutral
                // synthetic glass behind it, choosing contrast from the
                // fixture's actual painted foreground text luminance.
                unsigned long long sum=0,opaque=0;
                for(const auto p:image.pixels)if((p>>24)>235){sum+=((p>>16)&255)+((p>>8)&255)+(p&255);++opaque;}
                const bool dark=opaque&&sum/opaque>360;
                for(unsigned y=0;y<image.height;++y)for(unsigned x=0;x<image.width;++x){
                    const auto pixel=image.pixels[y*image.width+x];const unsigned a=pixel>>24;
                    const unsigned tone=static_cast<unsigned>(16.0*y/std::max(1u,image.height));
                    const std::array<unsigned,3> bg=dark?std::array<unsigned,3>{69+tone,49+tone,33+tone}:std::array<unsigned,3>{238-tone,230-tone,217-tone};
                    const std::size_t at=static_cast<std::size_t>(y)*stride+x*3;
                    for(unsigned c=0;c<3;++c)data[at+c]=static_cast<BYTE>(std::min(255u,((pixel>>(c*8))&255)+bg[c]*(255-a)/255));
                }
                ComPtr<IWICImagingFactory> factory;ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;ComPtr<IPropertyBag2> properties;WICPixelFormatGUID fmt=GUID_WICPixelFormat24bppBGR;
                Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->CreateStream(&stream))&&SUCCEEDED(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE))&&
                    SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder))&&SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))&&SUCCEEDED(encoder->CreateNewFrame(&frame,&properties))&&SUCCEEDED(frame->Initialize(properties.Get()))&&
                    SUCCEEDED(frame->SetSize(image.width,image.height))&&SUCCEEDED(frame->SetResolution(resolution,resolution))&&SUCCEEDED(frame->SetPixelFormat(&fmt))&&IsEqualGUID(fmt,GUID_WICPixelFormat24bppBGR)&&
                    SUCCEEDED(frame->WritePixels(image.height,stride,static_cast<UINT>(data.size()),data.data()))&&SUCCEEDED(frame->Commit())&&SUCCEEDED(encoder->Commit()),"write synthetic system layout PNG");
            };
            save(bitmap,96);
            WidgetCanvas high;WidgetBitmap highBitmap;
            Check(high.Begin(static_cast<float>(w),static_cast<float>(h),144),"native high DPI canvas begins");
            system->Draw(high,static_cast<float>(w),static_cast<float>(h));
            Check(high.Finish(highBitmap)&&highBitmap.width==w*3/2&&highBitmap.height==h*3/2,"144 DPI system layout has matching physical dimensions");
            save(highBitmap,144);
        };
        const auto triple=Render(*system,420,152);
        Check(ink(triple,30,20,125,135)>50&&ink(triple,165,20,255,135)>50&&ink(triple,295,20,390,135)>50,"triple renders all three centered icon and status columns");
        Check(ink(triple,30,119,125,139)>120&&ink(triple,165,119,255,139)>120&&ink(triple,295,119,390,139)>120,"triple displays three separate footer buttons");
        Check(system->InteractiveAt(70,76)&&system->InteractiveAt(210,76)&&system->InteractiveAt(350,76)&&!system->InteractiveAt(0,0),"triple column hit regions and resize margin");
        preview(L"system-triple",420,152,triple);
        SendMessageW(window.hwnd,WM_MOUSEMOVE,0,point(70,65));settle();
        const auto hot=Render(*system,420,152);
        unsigned increased=0;for(unsigned y=10;y<142;++y)for(unsigned x=12;x<135;++x)if(alpha(triple,x,y)<10&&alpha(hot,x,y)>40)++increased;
        Check(increased>100,"local hover lifts a visible system tile");
        preview(L"system-triple-hover",420,152,hot);
        SendMessageW(window.hwnd,WM_MOUSELEAVE,0,0);settle();
        const auto narrow=Render(*system,140,120);
        Check(system->InteractiveAt(70,24)&&system->InteractiveAt(70,60)&&system->InteractiveAt(70,96)&&ink(narrow,8,8,132,115)>100,"narrow triple adapts all three interactive rows");

        count(1);const auto single=Render(*system,180,180);
        Check(system->Settings().value("count",0)==1&&system->InteractiveAt(54,152)&&system->InteractiveAt(126,152),"single recycle has independent bottom button targets");
        Check(ink(single,45,12,135,134)>100&&ink(single,22,139,87,168)>100&&ink(single,94,139,159,168)>100,"single centered details and both action button pixels");
        preview(L"system-single",180,180,single);
        auto sendClick=[&](int x,int y){system->Event(window.hwnd,WM_LBUTTONDOWN,0,point(x,y));system->Event(window.hwnd,WM_LBUTTONUP,0,point(x,y));};
        sendClick(54,152);
        Check(opens==1&&confirmations==0&&clears==0,"open button dispatches only the fake shell action");
        system->Event(window.hwnd,WM_LBUTTONDOWN,0,point(126,152));
        Check(confirmations==0&&clears==0,"press alone never requests deletion");
        system->Event(window.hwnd,WM_LBUTTONUP,0,point(54,152));
        Check(confirmations==0&&clears==0&&opens==1,"release outside Clear cannot delete or open");
        sendClick(126,152);
        Check(confirmations==1&&clears==0,"explicit Clear requests fake confirmation; cancelling leaves recycle contents untouched");
        approve=true;sendClick(126,152);
        Check(confirmations==2&&clears==1,"affirmative confirmation reaches only injected clear callback, never SHEmptyRecycleBin");
        {
            int rejected=0;auto disabled=MakeSystemCanvasFeatureForTest({}, {false,[&]{++rejected;return true;},[&]{++rejected;},{}});
            Check(disabled->HandleSetting("setCount",Json{{"count",1}},window.hwnd),"single empty fixture");
            Render(*disabled,180,180);
            disabled->Event(window.hwnd,WM_LBUTTONDOWN,0,point(126,152));disabled->Event(window.hwnd,WM_LBUTTONUP,0,point(126,152));
            Check(rejected==0,"zero items keeps Clear disabled without a confirmation or delete");
        }

        count(2);select(0,"wifi");select(1,"bluetooth");
        const auto dual=Render(*system,300,220);
        Check(ink(dual,15,15,285,105)>100&&ink(dual,15,115,285,205)>100,"dual stacked detail rows include actual fixture text and glyphs");
        Check(ink(dual,225,40,278,72)>120&&ink(dual,225,148,278,180)>120,"dual displays two independent right-side action buttons");
        Check(system->InteractiveAt(150,56)&&system->InteractiveAt(150,164)&&!system->InteractiveAt(0,0),"dual distinct stacked row hit regions");
        preview(L"system-dual",300,220,dual);
        count(3);
        Check(sizes.size()==3&&sizes[0]==std::make_pair(180,180)&&sizes[1]==std::make_pair(300,220)&&sizes[2]==std::make_pair(140,120),"style switch sizes preserve earlier explicit visible dimensions");
        Check(system->Settings()["slots"]==Json::array({"wifi","bluetooth","wifi"}),"inactive third shortcut survives single and dual styles");
    }
    fs::create_directory(folder/L"mapped");Text(folder/L"mapped"/L"fixture.txt","fixture");
    Check(canvas_location::ItemFolder(folder/L"mapped"/L"fixture.txt")==fs::canonical(folder/L"mapped")&&canvas_location::ItemFolder(folder/L"mapped")==fs::canonical(folder),"local file and folder icon locations resolve to their actual containing directory");
    Text(fs::path(containerPath.wstring()+L".container"),Json{{"version",1},{"name","Fixture"},{"folder",(folder/L"mapped").u8string()},{"collapsed",true},{"list",true},{"width",400},{"height",280}}.dump());
    auto collapsed=MakeContainerCanvasFeature(containerPath.u8string());Render(*collapsed,142,144);
    Check(collapsed->InteractiveAt(71,34),"legacy collapsed profile renders a real mapped item, not a collapse control");
    Text(fs::path(containerPath.wstring()+L".container"),Json{{"version",1},{"name","Fixture"},{"folder",(folder/L"mapped").u8string()},{"collapsed",false},{"list",false},{"width",400},{"height",280}}.dump());
    auto expanded=MakeContainerCanvasFeature(containerPath.u8string());Render(*expanded,400,280);
    Check(expanded->InteractiveAt(40,40)&&!expanded->InteractiveAt(344,20),"desktop container has item targets only, no permanent settings control");
    auto empty=MakeSteamCanvasFeature({});Render(*empty,688,434);
    Steam(folder);SteamHorizontal(folder);SteamManualAndEdges(folder);GameCoverFixture(folder);LocalProgramCoverFixture(folder);LocalFolderWallFixture(folder);OnlineCoverFixture(folder);
}
void SettingsProtocol(const fs::path& folder){
    const auto profile=folder/L"settings-protocol";Check(fs::create_directory(profile),"create separate settings protocol profile");
    const auto a=profile/L"FixtureA.lnk",b=profile/L"FixtureB.lnk";
    Text(a,"fixture app A; not executable");Text(b,"fixture app B; not executable");
    auto slots=Json::array({a.u8string(),b.u8string()});while(slots.size()<8)slots.push_back("");
    Text(profile/L"canvasRing.json.apps",Json{{"version",1},{"selected",0},{"apps",slots}}.dump());
    Text(profile/L"canvasSystem.json.system-slots",R"(["recycle","bluetooth","wifi"])");
    Check(fs::copy_file(folder/L"steam.json.games",profile/L"canvasSteam.json.games",fs::copy_options::none),"seed explicit fixture Steam mapping");
    const auto mapped=profile/L"mapped",mappedFile=mapped/L"Mapped.txt",extraFile=profile/L"Extra.txt";
    Check(fs::create_directory(mapped),"seed local mapped container folder");
    Text(mappedFile,"mapped fixture data");Text(extraFile,"independent fixture data");
    Text(profile/L"canvasContainer.json.container",Json{{"version",1},{"name","Fixture box"},{"folder",mapped.u8string()},{"extra",Json::array({extraFile.u8string()})},{"list",false},{"collapsed",false},{"width",400},{"height",280}}.dump());
    SeedEmptyCover(profile);
    const auto path=(profile/L"isolated.json").u8string();
    struct Owner {
        HWND hwnd=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
        ~Owner(){if(hwnd)DestroyWindow(hwnd);}
    } owner;
    Check(owner.hwnd!=nullptr&&!IsWindowVisible(owner.hwnd),"test uses hidden settings owner only");
    const auto message=[](std::string id,std::string action,Json fields){
        const auto text=Json{{"version",1},{"scope","canvas-settings"},{"id",std::move(id)},{"action",std::move(action)},{"fields",std::move(fields)}}.dump(-1,' ',true);
        return std::wstring(text.begin(),text.end());
    };
    const auto parseState=[](const std::optional<std::wstring>& result,const std::string& id,bool ok){
        Check(result.has_value(),"settings response exists for known component");
        auto j=Json::parse(*result,nullptr,false);
        Check(j.is_object()&&j.value("version",0)==1&&j.value("type","")=="canvas-settings-state"&&j.value("id","")==id&&j.value("ok",!ok)==ok,"native settings response ID and success match");
        Check(j.contains("settings")&&j["settings"].is_object()&&j.contains("geometry")&&j["geometry"].is_object()&&j.contains("limits")&&j["limits"].is_object(),"settings response includes data, geometry and bounds");
        return j;
    };
    std::vector<std::string> opened;
    std::vector<Json> settingsNotifications;
    {
        CanvasWidgets widgets(GetModuleHandleW(nullptr),path,[&](const std::wstring& raw){
            auto j=Json::parse(raw,nullptr,false);
            if(j.is_object()&&j.value("type","")=="canvas-settings-state")settingsNotifications.push_back(std::move(j));
        },[&](std::string_view id){opened.emplace_back(id);});
        Check(!widgets.ActiveSettingsState().has_value(),"secondary page initially unselected");
        const auto send=[&](const std::string& id,const std::string& action,Json fields,bool ok=true){
            return parseState(widgets.HandleMessage(message(id,action,std::move(fields)),owner.hwnd),id,ok);
        };
        for(size_t i=0;i<ids.size();++i){
            Check(widgets.HandlePage(Command(i,2),owner.hwnd).has_value(),"native Configure page command handled");
            Check(opened.size()==i+1&&opened.back()==idsUtf8[i],"Configure routes exactly once to matching secondary settings");
            auto active=parseState(widgets.ActiveSettingsState(),idsUtf8[i],true);
            Check(!settingsNotifications.empty()&&settingsNotifications.back().value("id","")==idsUtf8[i],"matching settings state published to manager");
            if(i==2){
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(8);
                while(active["settings"].value("loading",false)&&std::chrono::steady_clock::now()<deadline){
                    MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){if(msg.message!=WM_QUIT)DispatchMessageW(&msg);}Sleep(10);
                    active=parseState(widgets.ActiveSettingsState(),idsUtf8[i],true);
                }
                Check(!active["settings"].value("loading",true)&&active["settings"]["folders"].size()==2&&active["settings"]["games"].size()==3,"Steam secondary page receives completed isolated multi-folder scan while disabled");
            }
        }
        Check(!widgets.HandleMessage(L"{",owner.hwnd).has_value(),"reject malformed settings JSON");
        Check(!widgets.HandleMessage(L"{\"version\":1,\"scope\":\"canvas-settings\",\"id\":\"canvasRing\",\"action\":\"snapshot\",\"fields\":[]}",owner.hwnd).has_value(),"reject settings fields array");
        Check(!widgets.HandleMessage(message("unknownCanvas","snapshot",Json::object()),owner.hwnd).has_value(),"reject unknown widget ID");
        Check(!widgets.HandleMessage(L"{\"version\":2,\"scope\":\"canvas-settings\",\"id\":\"canvasRing\",\"action\":\"snapshot\",\"fields\":{}}",owner.hwnd).has_value(),"reject unknown protocol version");
        Check(!widgets.HandleMessage(L"{\"version\":1,\"scope\":\"canvas-settings\",\"id\":\"canvasRing\",\"action\":\"snapshot\",\"fields\":{},\"extra\":1}",owner.hwnd).has_value(),"reject unexpected envelope field");
        send("canvasRing","invalidAction",Json::object(),false);
        send("canvasRing","snapshot",Json{{"extra",1}},false);
        auto ring=send("canvasRing","snapshot",Json::object())["settings"]["items"];
        Check(ring.size()==8&&ring[0]["path"]==a.u8string()&&ring[1]["path"]==b.u8string(),"seeded ring slots exposed by real manager protocol");
        ring=send("canvasRing","move",Json{{"from",0},{"to",1}})["settings"]["items"];
        Check(ring[0]["path"]==b.u8string()&&ring[1]["path"]==a.u8string(),"ring move reorders persisted references");
        ring=send("canvasRing","remove",Json{{"index",0}})["settings"]["items"];
        Check(ring[0].value("empty",false)&&ring[1]["path"]==a.u8string(),"ring removal clears one reference only");
        send("canvasRing","remove",Json{{"index",-1}},false);send("canvasRing","move",Json{{"from",8},{"to",1}},false);
        Check(fs::is_regular_file(a)&&fs::is_regular_file(b),"ring references never delete mock application files");
        auto system=send("canvasSystem","snapshot",Json::object())["settings"];
        Check(system["slots"]==Json::array({"recycle","bluetooth","wifi"})&&system["choices"].size()==24,"system settings offers all 24 choices");
        Check(system.value("count",0)==3,"old system slot preferences migrate to three visible slots");
        for(int count:{1,2,3}){
            system=send("canvasSystem","setCount",Json{{"count",count}})["settings"];
            Check(system.value("count",0)==count,"validated system style visible-count setting");
        }
        send("canvasSystem","setCount",Json{{"count",0}},false);
        send("canvasSystem","setCount",Json{{"count",4}},false);
        Check(send("canvasSystem","snapshot",Json::object())["settings"].value("count",0)==3,"invalid style count preserves previous setting");

        std::set<std::string> choiceIds;for(const auto& item:system["choices"])choiceIds.insert(item.at("id").get<std::string>());
        Check(choiceIds.size()==24&&choiceIds.count("clipboard")==1&&choiceIds.count("mute")==1,"system choices have distinct IDs");
        system=send("canvasSystem","select",Json{{"slot",0},{"id","clipboard"}})["settings"];
        Check(system["slots"][0]=="clipboard","system select changes appropriate slot");
        system=send("canvasSystem","swap",Json{{"from",0},{"to",2}})["settings"];
        Check(system["slots"]==Json::array({"wifi","bluetooth","clipboard"}),"system swap persists exact three entries");
        send("canvasSystem","select",Json{{"slot",3},{"id","wifi"}},false);
        send("canvasSystem","select",Json{{"slot",1},{"id","nonexistent"}},false);
        send("canvasSystem","swap",Json{{"from",-1},{"to",2}},false);
        send("canvasSystem","select",Json{{"slot",0},{"id","clipboard"},{"extra",true}},false);
        const auto geometry=Json{{"x",100},{"y",120},{"width",420},{"height",410}};
        auto ringGeometry=send("canvasRing","geometry",geometry)["geometry"];
        Check(ringGeometry==geometry,"independent geometry accepts bounded integers");
        auto invalid=geometry;invalid["width"]=10;
        Check(send("canvasRing","geometry",invalid,false)["geometry"]==geometry,"invalid width does not change geometry");
        invalid=geometry;invalid["x"]=32768;
        Check(send("canvasRing","geometry",invalid,false)["geometry"]==geometry,"invalid position does not change geometry");
        invalid=geometry;invalid["height"]=410.5;
        Check(send("canvasRing","geometry",invalid,false)["geometry"]==geometry,"noninteger geometry does not change settings");
        auto box=send("canvasContainer","snapshot",Json::object())["settings"];
        Check(box["folder"]==mapped.u8string()&&box["items"].size()==2,"mapped plus local container fixture references are listed");
        size_t mappedIndex=0;bool foundMapped=false,foundExtra=false;
        for(const auto& entry:box["items"]){
            if(entry["path"]==mappedFile.u8string()&&entry.value("mapped",false)){mappedIndex=entry["index"].get<size_t>();foundMapped=true;}
            if(entry["path"]==extraFile.u8string()&&!entry.value("mapped",true))foundExtra=true;
        }
        Check(foundMapped&&foundExtra,"manager distinguishes mapped versus independent local references");
        box=send("canvasContainer","rename",Json{{"value","Renamed fixture"}})["settings"];
        Check(box["name"]=="Renamed fixture","container rename through manager persists");
        box=send("canvasContainer","setLayout",Json{{"value","list"}})["settings"];
        Check(box["layout"]=="list","container list layout persists");
        box=send("canvasContainer","setLayout",Json{{"value","grid"}})["settings"];
        Check(box["layout"]=="grid","container existing grid mode still supported");
        const auto preview=send("canvasContainer","setLayout",Json{{"value","preview"}});
        Check(preview["settings"]["layout"]=="preview"&&preview["geometry"]["width"]==160&&preview["geometry"]["height"]==120,"real manager persists quick-preview compact layout");
        send("canvasContainer","setLayout",Json{{"value","bad"}},false);
        box=send("canvasContainer","remove",Json{{"index",mappedIndex}})["settings"];
        Check(box["items"].size()==1&&box["items"][0]["path"]==extraFile.u8string(),"mapped removal hides reference and keeps independent item");
        box=send("canvasContainer","unlink",Json::object())["settings"];
        Check(box["folder"]==""&&box["items"].size()==1&&box["items"][0]["path"]==extraFile.u8string(),"unlink does not remove independent local reference");
        Check(fs::is_regular_file(mappedFile)&&fs::is_regular_file(extraFile)&&fs::is_directory(mapped),"container remove and unlink leave real fixture files untouched");
        State(widgets);widgets.Shutdown();
    }
    {
        CanvasWidgets widgets(GetModuleHandleW(nullptr),path,{});widgets.Restore();
        const auto ring=parseState(widgets.HandleMessage(message("canvasRing","snapshot",Json::object()),owner.hwnd),"canvasRing",true);
        Check(ring["settings"]["items"][0].value("empty",false)&&ring["settings"]["items"][1]["path"]==a.u8string()&&ring["geometry"]["width"]==420,"ring reorder/removal/geometry survives restart");
        const auto system=parseState(widgets.HandleMessage(message("canvasSystem","snapshot",Json::object()),owner.hwnd),"canvasSystem",true);
        Check(system["settings"]["slots"]==Json::array({"wifi","bluetooth","clipboard"})&&system["settings"].value("count",0)==3,"system count, selection and swap survive restart");
        const auto box=parseState(widgets.HandleMessage(message("canvasContainer","snapshot",Json::object()),owner.hwnd),"canvasContainer",true);
        Check(box["settings"]["name"]=="Renamed fixture"&&box["settings"]["layout"]=="preview"&&box["settings"]["folder"]==""&&box["settings"]["items"].size()==1,"container rename/layout/unlink survive restart");
        State(widgets);
    }
    Check(fs::is_regular_file(a)&&fs::is_regular_file(b)&&fs::is_regular_file(mappedFile)&&fs::is_regular_file(extraFile),"isolated settings protocol never launches or deletes fixture content");
}

void PrivateSystemActions(){
    // Run on the same non-switched private desktop and verified fixture host.
    // Explicitly synthetic ports: no real system settings, device writes or recycle deletion.
    std::vector<std::string> opens;
    std::vector<std::pair<std::string,int>> controls;
    int confirmations=0,deletions=0;
    auto feature=MakeSystemCanvasFeatureForTest({}, {true,[&]{++confirmations;return false;},
        [&]{++deletions;},[&](const std::string& id){opens.push_back(id);},
        [&](const std::string& id,int step){controls.emplace_back(id,step);},
        [&](UINT message,float x,float y,int cell,int button,int pressed,int action){
            std::cerr<<"system private event "<<message<<" DIP=("<<x<<","<<y<<") cell="<<cell<<" button="<<button
                <<" previousPressed="<<pressed<<" previousAction="<<action<<" opens="<<opens.size()<<" controls="<<controls.size()<<"\n";
        }});
    WidgetWindowPorts ports;
    ports.draw=[&](WidgetCanvas& c,float w,float h){feature->Draw(c,w,h);};
    ports.event=[&](HWND hwnd,UINT message,WPARAM wp,LPARAM lp){return feature->Event(hwnd,message,wp,lp);};
    ports.interactiveAt=[&](float x,float y){return x>=8&&y>=8&&feature->InteractiveAt(x,y);};
    ports.dragBodyAt=[&](float x,float y){return x>=8&&y>=8&&feature->DragBodyAt(x,y);};
    ports.passiveMouse=true;ports.wholeCardHover=false;ports.keepShowDesktopIntent=true;
    ports.contentVisibilityChanged=[&](bool visible){feature->Visible(visible);};
    ports.glassScope=18;
    const widget::Limits limits{420,152,140,120,1400,700};
    NativeWidgetWindow native(GetModuleHandleW(nullptr),L"Private system fixture",limits,ports);
    feature->SetHost({[&]{native.Paint();},[]{},[]{},{},{}});
    auto prefs=widget::Defaults(limits);prefs.enabled=true;prefs.placed=true;prefs.locked=true;prefs.transparent=true;prefs.x=90;prefs.y=100;
    Check(native.Configure(prefs)&&native.Start(),"synthetic system starts on private desktop");
    const auto hwnd=native.Handle();
    Check((GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0,"real production passive system HWND");
    feature->Running(hwnd,true);feature->Visible(true);
    struct StopSystem{CanvasFeature& f;NativeWidgetWindow& n;~StopSystem(){f.Visible(false);f.Running(n.Handle(),false);n.Stop();}} stop{*feature,native};
    const auto shape=[&](int count,int w,int h){
        Check(feature->HandleSetting("setCount",Json{{"count",count}},hwnd),"system fixture shape");
        prefs.width=w;prefs.height=h;Check(native.Configure(prefs)&&native.Paint(),"system fixture resize");
    };
    const auto select=[&](int slot,const char* id){
        Check(feature->HandleSetting("select",Json{{"slot",slot},{"id",id}},hwnd)&&native.Paint(),"system fixture select");
    };
    const auto point=[&](int x,int y){
        const auto dpi=static_cast<int>(GetDpiForWindow(hwnd));
        return POINT{MulDiv(x,dpi?dpi:96,96),MulDiv(y,dpi?dpi:96,96)};
    };
    const auto click=[&](int x,int y){
        auto pt=point(x,y),screen=pt;Check(ClientToScreen(hwnd,&screen)!=FALSE,"fixture screen point");
        const auto hitResult=SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y));
        std::cerr<<"system native click ("<<x<<","<<y<<") pixels=("<<pt.x<<","<<pt.y<<") HT="<<hitResult;
        Check(hitResult==HTCLIENT,"system click reaches real native client");
        const auto lp=MAKELPARAM(pt.x,pt.y);
        const auto activated=SendMessageW(hwnd,WM_MOUSEACTIVATE,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN));
        std::cerr<<" MA="<<activated<<"\n";
        Check(activated==MA_NOACTIVATE,"system does not steal desktop focus");
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,lp);
        Check(GetCapture()!=hwnd,"passive system independent action does not require foreground capture");
        SendMessageW(hwnd,WM_LBUTTONUP,0,lp);
        std::cerr<<"system result opens="<<opens.size();for(const auto& id:opens)std::cerr<<" "<<id;
        std::cerr<<" controls="<<controls.size();for(const auto& value:controls)std::cerr<<" "<<value.first<<":"<<value.second;
        std::cerr<<" confirmations="<<confirmations<<" deletions="<<deletions<<"\n";
    };
    const auto dblclick=[&](int x,int y){
        const auto before=opens.size();click(x,y);Check(opens.size()==before,"ordinary system settings single click stays closed");
        const auto pt=point(x,y);const auto lp=MAKELPARAM(pt.x,pt.y);
        SendMessageW(hwnd,WM_LBUTTONDBLCLK,MK_LBUTTON,lp);SendMessageW(hwnd,WM_LBUTTONUP,0,lp);
        Check(opens.size()==before+1,"system settings double-click opens exactly once");
    };
    const auto wheel=[&](int x,int y,int delta){
        auto pt=point(x,y);ClientToScreen(hwnd,&pt);
        SendMessageW(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<SHORT>(delta)),MAKELPARAM(pt.x,pt.y));
    };
    click(75,128);dblclick(210,128);dblclick(345,128);
    Check(opens==std::vector<std::string>{"recycle","bluetooth","wifi"},"real HWND triple dispatches all three safe actions");
    shape(2,300,220);select(0,"wifi");select(1,"bluetooth");
    dblclick(250,56);dblclick(250,164);
    Check(opens.size()==5&&opens[3]=="wifi"&&opens[4]=="bluetooth","real HWND dual dispatches each row");
    shape(1,140,120);select(0,"recycle");
    click(42,96);click(98,96);
    Check(opens.size()==6&&opens.back()=="recycle"&&confirmations==1&&deletions==0,"compact single open/clear are distinct; fake cancellation never deletes");
    select(0,"mute");click(70,96);
    Check(controls.size()==1&&controls.back()==std::pair<std::string,int>{"mute",0},"real HWND single mute dispatches fake toggle");
    // Single/dual/triple volume use one independent absolute slider,
    // not +/- buttons. Extreme clicks and a held drag must dispatch real
    // value changes only to injected test callbacks.
    select(0,"volume");click(18,96);click(122,96);
    Check(controls.size()==3&&controls[1]==std::pair<std::string,int>{"volume-absolute",0}&&controls[2]==std::pair<std::string,int>{"volume-absolute",100},"single compact volume absolute slider endpoints");
    shape(2,300,220);select(0,"volume");select(1,"brightness");
    click(180,56);click(280,56);
    Check(controls.size()==5&&controls[3]==std::pair<std::string,int>{"volume-absolute",0}&&controls[4]==std::pair<std::string,int>{"volume-absolute",100},"dual volume side slider endpoints");
    shape(3,420,152);select(0,"volume");select(1,"brightness");select(2,"mute");
    const auto dragPoint=[&](UINT message,int x,int y,WPARAM keys){
        const auto pt=point(x,y);SendMessageW(hwnd,message,keys,MAKELPARAM(pt.x,pt.y));
    };
    dragPoint(WM_LBUTTONDOWN,19,128,MK_LBUTTON);
    dragPoint(WM_MOUSEMOVE,75,128,MK_LBUTTON);
    dragPoint(WM_MOUSEMOVE,130,128,MK_LBUTTON);
    dragPoint(WM_LBUTTONUP,130,128,0);
    Check(controls.size()==8&&controls[5]==std::pair<std::string,int>{"volume-absolute",0}&&controls[6].first=="volume-absolute"&&controls[6].second>30&&controls[6].second<70&&controls[7]==std::pair<std::string,int>{"volume-absolute",100},"triple click-drag continuously dispatches clamped absolute values, no foreground capture");
    click(180,128);click(240,128);click(345,128);
    wheel(70,76,WHEEL_DELTA);wheel(210,76,-WHEEL_DELTA);
    Check(controls.size()==13&&controls[8]==std::pair<std::string,int>{"brightness",-1}&&controls[9]==std::pair<std::string,int>{"brightness",1}&&controls[10]==std::pair<std::string,int>{"mute",0}&&controls[11]==std::pair<std::string,int>{"volume",1}&&controls[12]==std::pair<std::string,int>{"brightness",-1},"brightness plus/minus, separate mute and wheel remain unchanged");
    shape(3,140,120);select(0,"wifi");select(1,"bluetooth");select(2,"recycle");
    dblclick(109,24);dblclick(109,60);click(109,96);
    Check(opens.size()==9&&opens[6]=="wifi"&&opens[7]=="bluetooth"&&opens[8]=="recycle","minimum triple retains three independent side action targets");
    const auto lp=point(109,24);
    SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(lp.x,lp.y));
    SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
    SendMessageW(hwnd,WM_LBUTTONUP,0,MAKELPARAM(lp.x,lp.y));
    Check(opens.size()==9,"leaving a passive action cancels it without capture");
    // Real window-level press/move/release tests. Each drag starts on the
    // actual control hit band rather than the blank window margin.
    const auto gesture=[&](int x,int y,int dx,int dy){
        RECT before{};GetWindowRect(hwnd,&before);auto start=point(x,y),physical=start;
        Check(ClientToScreen(hwnd,&physical)!=FALSE&&WindowFromPoint(physical)==hwnd,"drag begins on actual visible HWND");
        Check(SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(physical.x,physical.y))==HTCLIENT,"drag begins inside client control");
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(start.x,start.y));
        auto end=point(x+dx,y+dy);POINT screen=end;ClientToScreen(hwnd,&screen);
        SendMessageW(hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(end.x,end.y));
        ScreenToClient(hwnd,&screen);SendMessageW(hwnd,WM_LBUTTONUP,0,MAKELPARAM(screen.x,screen.y));
        RECT after{};GetWindowRect(hwnd,&after);return std::pair<RECT,RECT>{before,after};
    };
    const auto unchanged=[](const std::pair<RECT,RECT>& move){return EqualRect(&move.first,&move.second)!=FALSE;};
    const auto beforeLocked=opens.size();const auto confirmationsLocked=confirmations;
    Check(unchanged(gesture(109,96,18,-12))&&opens.size()==beforeLocked&&confirmations==confirmationsLocked,"locked regular-control drag neither moves nor activates");
    prefs.locked=false;shape(1,140,120);select(0,"recycle");
    const auto beforeClear=confirmations;const auto beforeOpen=opens.size();
    Check(!unchanged(gesture(98,96,64,32))&&confirmations==beforeClear&&opens.size()==beforeOpen,"unlocked single Clear button drags card without confirmation");
    Check(unchanged(gesture(42,96,0,0))&&opens.size()==beforeOpen+1,"short quick-action click still opens recycle");
    Check(unchanged(gesture(98,96,0,0))&&confirmations==beforeClear+1&&deletions==0,"short Clear click still asks before deletion");
    shape(2,300,220);select(0,"wifi");select(1,"bluetooth");
    const auto dualBefore=opens.size();Check(!unchanged(gesture(250,56,59,36))&&opens.size()==dualBefore,"dual arrow drags entire card rather than opening settings");
    dblclick(250,56);
    shape(3,420,152);select(0,"volume");select(1,"brightness");select(2,"mute");
    const auto beforeControls=controls.size();
    Check(!unchanged(gesture(240,128,47,35))&&controls.size()==beforeControls,"triple brightness plus button drags component without changing brightness");
    Check(unchanged(gesture(19,128,76,0))&&controls.size()>beforeControls,"unlocked slider drag stays in volume control rather than moving component");
    const auto bodyBefore=opens.size();
    Check(!unchanged(gesture(210,70,48,35))&&opens.size()==bodyBefore,"triple card body drags entire component");
    Check((GetClassLongPtrW(hwnd,GCL_STYLE)&CS_DBLCLKS)!=0,"native window registers double-clicks");
    std::cout<<"PASS system real HWND click, doubleclick, drag single/dual/triple, locked controls and slider separation\\n";


}

void PrivateActualPreview(const fs::path& base,const fs::path& mapped){
    // This function is called on the existing non-switched test desktop.
    // A private shell icon-host and transparent widget avoid the real
    // Explorer, capture permission, live user HWNDs and physical input.
    using namespace window_layer;
    WNDCLASSEXW c{};c.cbSize=sizeof(c);c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=DefWindowProcW;
    c.lpszClassName=L"AyuPreviewPrivateHost";Check(RegisterClassExW(&c)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"register private preview desktop host");
    c.lpszClassName=L"SHELLDLL_DefView";Check(RegisterClassExW(&c)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"register private shell icon view");
    const HWND desktopHost=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"AyuPreviewPrivateHost",L"",WS_POPUP|WS_VISIBLE,
        0,0,800,600,nullptr,nullptr,c.hInstance,nullptr);
    Check(desktopHost&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD|WS_VISIBLE,0,0,1,1,desktopHost,nullptr,c.hInstance,nullptr),"create private desktop icon host");
    struct DesktopHost{HWND hwnd;~DesktopHost(){if(hwnd)DestroyWindow(hwnd);}} shell{desktopHost};
    desktop_level::MarkFixtureDesktopHost(desktopHost);
    Check(desktop_level::Host()==desktopHost,"verify only private desktop icon host before starting native preview");
    contextReader=[] {return Context{};};Start();
    struct LayerStop{~LayerStop(){window_layer::Stop();window_layer::contextReader={};desktop_level::verifiedInteractionDesktop=nullptr;
        desktop_level::desktopPlacementAnchor.Reset();}} layerStop;
    PrivateSystemActions();
    const auto profile=base/L"native-preview-profile";Check(fs::create_directory(profile),"isolate real preview settings profile");
    Text(profile/L"canvasContainer.json.container",Json{{"version",1},{"name","Native preview fixture"},{"folder",mapped.u8string()},
        {"layout","grid"},{"list",false},{"width",400},{"height",280}}.dump());
    SeedEmptyCover(profile);
    auto path=(profile/L"isolated.json").u8string();
    const auto settingsMessage=[](const std::string& action,Json fields){
        auto message=Json{{"version",1},{"scope","canvas-settings"},{"id","canvasContainer"},{"action",action},{"fields",std::move(fields)}}.dump(-1,' ',true);
        return std::wstring(message.begin(),message.end());
    };
    const auto read=[&]{
        std::ifstream f(profile/L"canvasContainer.json",std::ios::binary);Check(static_cast<bool>(f),"read exact private compact geometry file");
        return std::string(std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>());
    };
    auto pump=[](int milliseconds){
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(milliseconds);
        do{MSG msg{};while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){if(msg.message!=WM_QUIT)DispatchMessageW(&msg);}Sleep(5);}
        while(std::chrono::steady_clock::now()<deadline);
    };
    CanvasWidgets widgets(c.hInstance,path,{});widgets.Restore();
    struct StopWidgets{CanvasWidgets& value;~StopWidgets(){value.Shutdown();}} stop{widgets};
    Check(widgets.SetAllMaterial(false,false,true),"private real HWND uses no capture material");
    const auto layout=widgets.HandleMessage(settingsMessage("setLayout",Json{{"value","preview"}}),nullptr);
    Check(layout&&Json::parse(*layout).value("ok",false),"select real native compact preview while disabled");
    Check(widgets.HandlePage(Command(3,0),nullptr).has_value(),"enable only private preview widget");
    pump(280);
    struct Find{
        HWND hwnd=nullptr;unsigned matches=0;
        static BOOL CALLBACK Visit(HWND hwnd,LPARAM ptr){
            auto& self=*reinterpret_cast<Find*>(ptr);
            DWORD pid=0;if(GetWindowThreadProcessId(hwnd,&pid)!=GetCurrentThreadId()||pid!=GetCurrentProcessId())return TRUE;
            wchar_t klass[96]{},title[96]{};GetClassNameW(hwnd,klass,96);GetWindowTextW(hwnd,title,96);
            if(std::wstring_view(klass)==L"LumeNativeDesktopWidget"&&std::wstring_view(title)==L"\u7075\u52a8\u6536\u7eb3\u76d2"){self.hwnd=hwnd;++self.matches;}
            return TRUE;
        }
    } find;
    EnumThreadWindows(GetCurrentThreadId(),Find::Visit,reinterpret_cast<LPARAM>(&find));
    Check(find.matches==1&&find.hwnd&&IsWindowVisible(find.hwnd),"exactly one privately owned visible preview native HWND");
    const HWND hwnd=find.hwnd;
    const auto dpi=GetDpiForWindow(hwnd);const int scale=static_cast<int>(dpi?dpi:96);
    const auto bounds=[&]{RECT r{};Check(GetWindowRect(hwnd,&r)!=FALSE,"read private preview HWND rectangle");
        return std::pair<int,int>{MulDiv(r.right-r.left,96,scale),MulDiv(r.bottom-r.top,96,scale)};};
    const auto compact=bounds();const auto bytes=read();
    Check(compact==std::pair<int,int>{160,120},"actual private HWND starts at saved compact 160 x 120");
    const auto snapshot=[&]{
        const auto value=widgets.HandleMessage(settingsMessage("snapshot",Json::object()),nullptr);
        Check(value.has_value(),"native snapshot available");return Json::parse(*value);
    };
    const auto click=[&]{
        RECT client{};Check(GetClientRect(hwnd,&client)!=FALSE,"private actual HWND client geometry");
        const auto center=MAKELPARAM(client.right/2,client.bottom/2);
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,center);SendMessageW(hwnd,WM_LBUTTONUP,0,center);
    };
    const auto open=[&](std::pair<int,int> expected){
        click();std::set<std::pair<int,int>> sizes;const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(900);
        do{sizes.insert(bounds());if(bounds()==expected)break;pump(7);}while(std::chrono::steady_clock::now()<deadline);
        Check(bounds()==expected,"native animation settles at snug size for actual item count");
        BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
        if(animations&&expected!=compact)Check(sizes.size()>1,"actual native window has intermediate geometry, not an instant jump");
        Check(read()==bytes&&snapshot()["geometry"]["width"]==160&&snapshot()["geometry"]["height"]==120,"all animation frames leave persisted compact geometry byte-identical");
        Check(IsWindow(hwnd)&&!(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST),"same native window remains normal desktop band/no topmost");
        Find again;EnumThreadWindows(GetCurrentThreadId(),Find::Visit,reinterpret_cast<LPARAM>(&again));
        Check(again.matches==1&&again.hwnd==hwnd,"animated popup does not create a second native widget");
    };
    const auto close=[&]{
        const auto opened=bounds();
        SendMessageW(hwnd,WM_MOUSELEAVE,0,0);pump(260);
        Check(bounds()==opened&&read()==bytes,"pointer leaving private preview never dismisses expanded layout");
        const auto inside=MAKELPARAM(MulDiv(42,scale,96),MulDiv(60,scale,96));
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,inside);SendMessageW(hwnd,WM_LBUTTONUP,0,inside);pump(100);
        Check(bounds()==opened,"single click on an actual content tile only selects; it never dismisses");
        const UINT dismiss=RegisterWindowMessageW(L"Lume.CanvasPreviewDismiss.v1");
        Check(dismiss!=0,"verified desktop-dismiss notification registered");
        SendMessageW(hwnd,dismiss,0,0);
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(1000);
        while(bounds()!=compact&&std::chrono::steady_clock::now()<deadline)pump(9);
        Check(bounds()==compact&&read()==bytes,"explicit desktop-dismiss event restores exact compact size with no saved geometry mutation");
    };
    MONITORINFO mi{sizeof(mi)};Check(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi),"native popup work area");
    const int availW=MulDiv(mi.rcWork.right-mi.rcWork.left,96,scale),availH=MulDiv(mi.rcWork.bottom-mi.rcWork.top,96,scale);
    // Mixed contents with local image thumbnails use 120x82-DIP
    // landscape cells. Four references make a tight 264x206 2x2
    // grid under the small mapped-folder header; large lists scroll.
    const auto expected=[&](int count){
        const int capW=std::clamp(availW,120,1200),capH=std::clamp(availH,112,1000);
        const int maxCols=std::clamp((capW-24)/120,1,5),maxRows=std::clamp((capH-42)/82,1,4);
        int cols=std::min(count<=3?count:count==4?2:5,maxCols);
        if(count>cols*maxRows)cols=std::clamp((count+maxRows-1)/maxRows,cols,maxCols);
        const int rows=std::clamp((count+cols-1)/cols,1,maxRows);
        return std::pair<int,int>{std::clamp(cols*120+24,std::min(160,capW),capW),
            std::clamp(42+rows*82,std::min(120,capH),capH)};
    };
    Check(snapshot()["settings"]["items"].size()==2,"two real local fixture entries before expansion");
    const auto smallSize=expected(2);open(smallSize);close();
    const auto greenCover=mapped/L"green-landscape.jpg",blueCover=mapped/L"blue-landscape.jpg";
    ColorJpeg(greenCover,20,225,20,48,30);ColorJpeg(blueCover,25,30,225,48,30);
    const auto fourRefresh=widgets.HandleMessage(settingsMessage("refresh",Json::object()),nullptr);
    Check(fourRefresh&&Json::parse(*fourRefresh)["settings"]["items"].size()==4,"actual four-item landscape/mixed fixture mapped");
    const auto fourSize=expected(4);Check(fourSize.first<=264&&fourSize.second<=206,"four-item popup tightly fits reference-like landscape 2x2 layout");
    open(fourSize);close();
    for(int i=0;i<23;++i)Text(mapped/(L"many-"+std::to_wstring(i)+L".txt"),"isolated local fixture");
    const auto refreshed=widgets.HandleMessage(settingsMessage("refresh",Json::object()),nullptr);
    Check(refreshed&&Json::parse(*refreshed)["settings"]["items"].size()==27,"expanded fixture refresh includes all 27 local references");
    const auto large=expected(27);Check(large.first>=fourSize.first&&large.second>=fourSize.second&&large.first<=624&&large.second<=370,"large result remains bounded by content and work area");
    open(large);close();
    Check(widgets.HandlePage(Command(3,1),nullptr).has_value(),"disable private actual preview");pump(120);
    const auto coverMessage=[](const char* action,Json fields){
        const auto text=Json{{"version",1},{"scope","canvas-settings"},{"id","canvasGameCover"},{"action",action},{"fields",std::move(fields)}}.dump(-1,' ',true);
        return std::wstring(text.begin(),text.end());
    };
    const auto coverAction=[&](const char* action,Json fields,bool expected=true){
        const auto reply=widgets.HandleMessage(coverMessage(action,std::move(fields)),nullptr);
        Check(reply.has_value(),"game cover instance action returns state");
        auto data=Json::parse(*reply);
        Check(data["id"]=="canvasGameCover"&&data.value("ok",!expected)==expected,"game cover instance action result");
        return data;
    };
    const auto countGameWindows=[]{
        unsigned count=0;EnumThreadWindows(GetCurrentThreadId(),[](HWND hwnd,LPARAM p)->BOOL{
            wchar_t name[96]{},title[96]{};GetClassNameW(hwnd,name,96);GetWindowTextW(hwnd,title,96);
            if(std::wstring_view(name)==L"LumeNativeDesktopWidget"&&std::wstring_view(title)==L"\u6e38\u620f\u5c55\u793a\u5361"&&IsWindowVisible(hwnd)){
                ++*reinterpret_cast<unsigned*>(p);
                Check(!(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOPMOST),"game cover is not topmost");
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&count));return count;
    };
    auto cover=coverAction("createInstance",Json::object());pump(160);
    Check(cover["instance"]==0&&cover["instances"].size()==1&&countGameWindows()==1,"first independent game cover is visible");
    Check(widgets.SelectedGameCoverGlassScope()==glass_scope::CanvasGameCover,"first independent selection scope");
    cover=coverAction("setCoverSize",Json{{"orientation","landscape"}});
    Check(cover["geometry"]["width"]==520&&cover["geometry"]["height"]==300,"first game card horizontal preset");
    cover=coverAction("createInstance",Json::object());pump(200);
    Check(cover["instance"]==1&&cover["instances"].size()==2&&countGameWindows()==2,"two independent game cover HWNDs coexist");
    Check(widgets.SelectedGameCoverGlassScope()==glass_scope::ForInstance(glass_scope::CanvasGameCover,1),"second cover owns distinct material scope");
    cover=coverAction("setCoverSize",Json{{"orientation","portrait"}});
    Check(cover["geometry"]["width"]==320&&cover["geometry"]["height"]==380&&cover["instances"][0]["width"]==520,"second orientation leaves first intact");
    coverAction("setCoverSize",Json{{"orientation","invalid"}},false);
    cover=coverAction("setInstanceEnabled",Json{{"enabled",false}});pump(160);
    Check(cover["instances"][0]["enabled"]==true&&cover["instances"][1]["enabled"]==false&&countGameWindows()==1,"closing second keeps first visible");
    Check(widgets.HandlePage(Command(4,5),nullptr).has_value(),"change only disabled second cover material");
    cover=coverAction("selectInstance",Json{{"slot",0}});
    Check(cover["instance"]==0&&cover["geometry"]["width"]==520&&cover["instances"][0]["material"]=="none"&&cover["instances"][1]["material"]=="acrylic","separate material and geometry");
    coverAction("selectInstance",Json{{"slot",16}},false);
    cover=coverAction("setInstanceEnabled",Json{{"enabled",false}});pump(120);Check(countGameWindows()==0,"close first card, no remaining game HWNDs");
    widgets.Shutdown();
    {CanvasWidgets restored(c.hInstance,path,{});restored.Restore();
        auto state=Json::parse(restored.State())["items"][4];
        Check(state["instances"].size()==2&&!restored.Running()&&state["instances"][0]["width"]==520&&state["instances"][1]["height"]==380&&state["instances"][1]["material"]=="acrylic","both independent cards persist on restart");
        const auto action=[&](const char* command,Json fields,bool expected=true){
            const auto reply=restored.HandleMessage(coverMessage(command,std::move(fields)),nullptr);
            Check(reply.has_value(),"many cover cards return status");
            auto value=Json::parse(*reply);Check(value.value("ok",!expected)==expected,"many cover action outcome");return value;
        };
        Check(restored.SetAllMaterial(false,false,true),"capacity fixture uses transparent material");
        for(unsigned i=0;i<2;++i){action("selectInstance",Json{{"slot",i}});action("setInstanceEnabled",Json{{"enabled",true}});}
        for(unsigned i=2;i<16;++i){
            const auto added=action("createInstance",Json::object());
            Check(added["instance"]==i&&added["instances"].size()==i+1,"each additional cover gets a separate slot");
        }
        pump(220);Check(countGameWindows()==16,"all sixteen cover cards coexist in normal desktop band");
        action("createInstance",Json::object(),false);
        for(unsigned i=0;i<16;++i){action("selectInstance",Json{{"slot",i}});action("setInstanceEnabled",Json{{"enabled",false}});}
        pump(150);Check(countGameWindows()==0&&!restored.Running(),"all sixteen cards disable without stray windows");
        restored.Shutdown();}
    {
        const auto deleteProfile=base/L"delete-card-profile";Check(fs::create_directory(deleteProfile),"isolate deletion fixture profile");
        const auto deletePath=(deleteProfile/L"fixture.json").u8string();
        const auto game=deleteProfile/L"shared-fixture.exe",poster=deleteProfile/L"shared-cover.jpg";
        Text(game,"inert game fixture");ColorJpeg(poster,80,120,160);
        const auto metadata=Json{{"version",2},{"automatic",false},{"folders",Json::array()},{"selectedId","local"},{"programPath",game.u8string()},{"customCover",poster.u8string()}}.dump();
        const auto empty=Json{{"version",2},{"automatic",false},{"folders",Json::array()}}.dump();
        Text(deleteProfile/L"canvasGameCover.json.gamecover",metadata);
        using namespace online_game_cover;
        std::atomic_bool entered{false},cancelled{false};
        const Transport transport=[&](Host,std::wstring_view,size_t,const CancelSignal& signal)->Reply{
            entered=true;const auto limit=GetTickCount64()+3000;
            while(!signal.Cancelled()&&GetTickCount64()<limit)Sleep(5);
            cancelled=signal.Cancelled();return {};
        };
        const auto factory=[&](const std::string& file){
            if(!file.empty()&&!fs::exists(fs::u8path(file+".gamecover")))Text(fs::u8path(file+".gamecover"),empty);
            return MakeGameCoverCanvasFeatureForTest(file,{},{},{},{},transport);
        };
        const auto call=[&](CanvasWidgets& target,const char* action,Json fields,bool ok=true){
            const auto reply=target.HandleMessage(coverMessage(action,std::move(fields)),nullptr);
            Check(reply.has_value(),"delete fixture returns card state");
            const auto value=Json::parse(*reply);Check(value.value("ok",!ok)==ok,"delete fixture action outcome");return value;
        };
        {
            CanvasWidgets first(c.hInstance,deletePath,{},{},{},factory);first.Restore();
            call(first,"createInstance",Json::object());
            call(first,"createInstance",Json::object());
            call(first,"setInstanceEnabled",Json{{"enabled",false}});
            call(first,"selectInstance",Json{{"slot",0}});
            call(first,"setInstanceEnabled",Json{{"enabled",false}});
            first.Shutdown();
        }
        Text(deleteProfile/L"canvasGameCover.instance-1.json.gamecover",metadata);
        {
            CanvasWidgets first(c.hInstance,deletePath,{},{},{},factory);first.Restore();
            std::vector<std::pair<uint32_t,uint32_t>> resets;
            first.SetGameCoverScopeHandler([&](uint32_t from,uint32_t to){resets.emplace_back(from,to);});
            const auto selected=call(first,"selectInstance",Json{{"slot",0}});
            Check(selected["settings"]["customCover"]==poster.u8string(),"first card holds shared art reference");
            call(first,"deleteInstance",Json{{"slot",16}},false);
            call(first,"deleteInstance",Json{{"slot",1},{"path",game.u8string()}},false);
            auto state=call(first,"deleteInstance",Json{{"slot",1}});
            Check(state["instance"]==0&&state["instances"].size()==1&&state["settings"]["customCover"]==poster.u8string()&&fs::is_regular_file(game)&&fs::is_regular_file(poster),"delete noncurrent card retains current shared game and art");
            Check(resets.size()==1&&resets.back()==std::pair<uint32_t,uint32_t>{0,glass_scope::ForInstance(glass_scope::CanvasGameCover,1)},"deleted slot emits appearance reset");
            // First card is closed; enabling and adding another card produces a
            // newly blank reused slot, never its previous reference.
            call(first,"setInstanceEnabled",Json{{"enabled",true}});
            state=call(first,"createInstance",Json::object());
            Check(state["instance"]==1&&state["settings"]["selectedId"]==""&&state["settings"]["customCover"]=="","recreated slot has no deleted game or cover");
            state=call(first,"deleteInstance",Json{{"slot",1}});
            Check(state["instance"]==0&&state["instances"].size()==1,"deleting current card selects remaining card");
            // Start a real asynchronous search with a synthetic transport, then
            // delete that card before the transport completes.
            Check(call(first,"searchOnlineCover",Json{{"id","local"},{"query","Fixture"},{"source","steam"}})["settings"].contains("online"),"start async game card search");
            const auto waiting=GetTickCount64()+1500;while(!entered&&GetTickCount64()<waiting)pump(10);
            Check(entered,"fixture transport actually entered");
            state=call(first,"deleteInstance",Json{{"slot",0}});
            Check(cancelled&&state["instances"].empty()&&state["settings"]["selectedId"]==""&&!state["settings"].contains("online")&&first.SelectedGameCoverGlassScope()==glass_scope::None,"last card deletion cancels in-flight search and leaves no material scope");
            Check(fs::is_regular_file(game)&&fs::is_regular_file(poster),"shared original files remain intact");
            Check(!fs::exists(deleteProfile/L"canvasGameCover.json.gamecover")&&!fs::exists(deleteProfile/L"canvasGameCover.instance-1.json.gamecover"),"only card metadata removed");
            first.Shutdown();
        }
        {
            CanvasWidgets restored(c.hInstance,deletePath,{},{},{},factory);restored.Restore();
            auto state=call(restored,"snapshot",Json::object());
            Check(state["instances"].empty()&&restored.SelectedGameCoverGlassScope()==glass_scope::None,"last card deletion persists after restart");
            // A blocked stale metadata path must not remove the tombstone or
            // revive the removed card when creation fails.
            const auto blocked=deleteProfile/L"canvasGameCover.json.gamecover";
            fs::create_directory(blocked);Text(blocked/L"fixture","blocked");
            state=call(restored,"createInstance",Json::object(),false);
            Check(state["instances"].empty()&&fs::is_regular_file(deleteProfile/L"canvasGameCover.json.deleted"),"failed recreation preserves tombstone and zero cards");
            fs::remove(blocked/L"fixture");fs::remove(blocked);
            std::vector<std::pair<uint32_t,uint32_t>> resets;
            restored.SetGameCoverScopeHandler([&](uint32_t from,uint32_t to){resets.emplace_back(from,to);});
            state=call(restored,"createInstance",Json::object());
            Check(state["instances"].size()==1&&state["instance"]==0&&state["settings"]["selectedId"]==""&&state["settings"]["customCover"]==""&&!state["settings"].contains("online")&&resets==std::vector<std::pair<uint32_t,uint32_t>>{{0,glass_scope::CanvasGameCover}},"fresh last slot has blank settings, no late async result, resets old appearance");
            Check(!fs::exists(deleteProfile/L"canvasGameCover.json.deleted")&&fs::is_regular_file(game)&&fs::is_regular_file(poster),"successful recreation clears tombstone only");
            restored.Shutdown();
        }
    }
    std::cout<<"PASS game-cover capacity 16 actual native HWNDs, separate size/material/scope, close/reload/cap\n";
    std::cout<<"PASS private actual HWND snug preview: two "<<smallSize.first<<"x"<<smallSize.second<<", four "<<fourSize.first<<"x"<<fourSize.second<<", twenty-seven "<<large.first<<"x"<<large.second<<", animation/compact persistence/reopen\n";
}

void ContainerPreview(const fs::path& folder){
    const auto fixture=folder/L"preview-fixture",mapped=fixture/L"mapped";
    fs::create_directories(mapped);
    const auto photo=mapped/L"red-fixture.jpg",document=mapped/L"fixture.txt";
    ColorJpeg(photo,225,18,22);Text(document,"reference only");
    const auto path=fixture/L"container.json",prefs=fs::path(path.wstring()+L".container");
    Text(prefs,Json{{"version",1},{"name","Preview fixture"},{"folder",mapped.u8string()},{"layout","grid"},{"list",false},{"width",400},{"height",280}}.dump());
    const auto readPrefs=[&]{
        std::ifstream stream(prefs,std::ios::binary);Check(static_cast<bool>(stream),"open temporary preview preferences");
        return std::string(std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>());
    };
    // The feature's real click handler uses SetCapture. Test it on an
    // isolated, non-switched desktop thread, never on the user's input
    // desktop. No cursor movement/injected input or actual item activation.
    const auto deskName=L"AyuPreviewFixture-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HDESK desktop=CreateDesktopW(deskName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    Check(desktop!=nullptr,"create isolated private desktop for preview click");
    struct CloseDesk{HDESK h;~CloseDesk(){if(h)CloseDesktop(h);}} guard{desktop};
    std::exception_ptr failure;
    std::thread worker([&]{
        const HDESK original=GetThreadDesktop(GetCurrentThreadId());
        if(!SetThreadDesktop(desktop)){failure=std::make_exception_ptr(std::runtime_error("attach preview test private desktop"));return;}
        try{
            {
                Com com;
                auto feature=MakeContainerCanvasFeature(path.u8string());
                HiddenWindow window(*feature);
                std::vector<std::pair<int,int>> savedSizes;
                std::vector<std::tuple<int,int,bool>> temporarySizes;
                bool mockRenderFailed=false;
                feature->SetHost({[]{},[]{},[]{},[&](int w,int h){savedSizes.emplace_back(w,h);return true;},[]{return false;},
                    [&](int w,int h,bool expanded){
                        temporarySizes.emplace_back(w,h,expanded);
                        try{Render(*feature,expanded?static_cast<unsigned>(w):160u,expanded?static_cast<unsigned>(h):120u);}
                        catch(...){mockRenderFailed=true;return false;}
                        return true;
                    }});
                Render(*feature,400,280);
                Check(feature->HandleSetting("setLayout",Json{{"value","preview"}},window.hwnd)&&feature->Settings()["layout"]=="preview","select preview through native feature");
                Check(savedSizes.size()==1&&savedSizes[0]==std::pair<int,int>{160,120},"preview saves compact geometry once");
                const auto compactProfile=readPrefs();
                feature->Running(window.hwnd,true);feature->Visible(true);
                struct Stop{CanvasFeature& f;HWND hwnd;~Stop(){f.Running(hwnd,false);}} stop{*feature,window.hwnd};
                const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(6);
                bool thumbnail=false;
                do{
                    window.Pump();const auto bitmap=Render(*feature,160,120);
                    const auto red=std::count_if(bitmap.pixels.begin(),bitmap.pixels.end(),[](uint32_t pixel){return (pixel>>24)>200&&((pixel>>16)&255)>170&&((pixel>>8)&255)<60&&(pixel&255)<70;});
                    thumbnail=red>70;if(!thumbnail)Sleep(30);
                }while(!thumbnail&&std::chrono::steady_clock::now()<end);
                Check(thumbnail,"compact preview draws real WIC thumbnail of local synthetic JPEG");
                Check(feature->InteractiveAt(80,60),"compact tile has an interactive interior");
                const UINT dpi=GetDpiForWindow(window.hwnd);const auto effective=dpi?dpi:96u;
                const auto center=MAKELPARAM(MulDiv(80,static_cast<int>(effective),96),MulDiv(60,static_cast<int>(effective),96));
                Check(feature->Event(window.hwnd,WM_LBUTTONDOWN,0,center).has_value(),"compact preview accepts private click down");
                Check(feature->Event(window.hwnd,WM_LBUTTONUP,0,center).has_value(),"compact preview accepts private click up");
                const auto openEnd=std::chrono::steady_clock::now()+std::chrono::milliseconds(700);
                while((temporarySizes.empty()||std::get<0>(temporarySizes.back())!=264||std::get<1>(temporarySizes.back())!=124)&&std::chrono::steady_clock::now()<openEnd){window.Pump();Sleep(8);}
                Check(!mockRenderFailed&&!temporarySizes.empty()&&std::get<2>(temporarySizes.back())&&std::get<0>(temporarySizes.back())==264&&std::get<1>(temporarySizes.back())==124,"two entries expand to exact snug tile layout");
                BOOL animations=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
                if(animations)Check(temporarySizes.size()>1&&std::get<0>(temporarySizes.front())<264,"preview animation submits intermediate transient geometry");
                const auto popupW=static_cast<unsigned>(std::get<0>(temporarySizes.back())),popupH=static_cast<unsigned>(std::get<1>(temporarySizes.back()));
                Render(*feature,popupW,popupH);
                Check(feature->InteractiveAt(40,65),"expanded full grid exposes actual item targets");
                Check(savedSizes.size()==1&&readPrefs()==compactProfile,"expanded geometry is never persisted");
                const auto openFrames=temporarySizes.size();
                feature->Event(window.hwnd,WM_MOUSELEAVE,0,0);
                const auto leaveEnd=std::chrono::steady_clock::now()+std::chrono::milliseconds(260);
                while(std::chrono::steady_clock::now()<leaveEnd){window.Pump();Sleep(10);}
                Check(temporarySizes.size()==openFrames&&std::get<2>(temporarySizes.back()),"mere preview pointer leave never enqueues retraction");
                const UINT dismiss=RegisterWindowMessageW(L"Lume.CanvasPreviewDismiss.v1");
                Check(dismiss!=0&&feature->Event(window.hwnd,dismiss,0,0).has_value(),"host desktop-dismiss notification reaches native feature");
                const auto closeEnd=std::chrono::steady_clock::now()+std::chrono::seconds(3);
                while((temporarySizes.empty()||std::get<2>(temporarySizes.back()))&&std::chrono::steady_clock::now()<closeEnd){window.Pump();Sleep(10);}
                Check(!mockRenderFailed&&!temporarySizes.empty()&&!std::get<2>(temporarySizes.back()),"explicit desktop dismiss animates private preview back to compact");
                Render(*feature,160,120);
                Check(feature->Settings()["layout"]=="preview"&&savedSizes.size()==1&&readPrefs()==compactProfile,"explicit dismiss retains persisted compact preview configuration");
                Check(feature->HandleSetting("setLayout",Json{{"value","list"}},window.hwnd)&&feature->Settings()["layout"]=="list","old list mode still available after quick preview");
                Check(savedSizes.back()==std::pair<int,int>{400,280},"switching away restores normal saved size");
                Render(*feature,400,280);
                Check(feature->HandleSetting("setLayout",Json{{"value","preview"}},window.hwnd),"can switch back to quick preview");
            }
            PrivateActualPreview(fixture,mapped);
        }catch(...){failure=std::current_exception();}
        if(!SetThreadDesktop(original)&&!failure)failure=std::make_exception_ptr(std::runtime_error("restore preview test thread desktop"));
    });
    worker.join();
    if(failure)std::rethrow_exception(failure);
    Check(CloseDesktop(desktop)!=FALSE,"release isolated test desktop");guard.h=nullptr;
    auto restored=MakeContainerCanvasFeature(path.u8string());
    Check(restored->Settings()["layout"]=="preview"&&restored->Settings()["items"].size()==27,"quick-preview layout and existing/new fixture references persisted on restart");
    Check(fs::is_regular_file(photo)&&fs::is_regular_file(document)&&fs::is_directory(mapped),"preview never deletes or launches mapped fixture files");
}

HWND mountedMenuTarget=nullptr;
bool mountedMenuFound=false;
unsigned mountedMenuDownSteps=1;
void CALLBACK SelectMountedSettings(HWND,UINT,UINT_PTR,DWORD){
    if(mountedMenuFound||!mountedMenuTarget)return;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND w,LPARAM)->BOOL{
        if(GetPropW(w,L"AyuDesktopMountedMenuOwner")!=mountedMenuTarget)return TRUE;
        mountedMenuFound=true;
        PostMessageW(w,WM_KEYDOWN,VK_HOME,1);
        for(unsigned step=0;step<mountedMenuDownSteps;++step)PostMessageW(w,WM_KEYDOWN,VK_DOWN,1);
        PostMessageW(w,WM_KEYDOWN,VK_RETURN,1);
        return FALSE;
    },0);
}
void MountedManagerChild(const fs::path& profile,const std::wstring& deskName){
    Check(profile.filename()==L"mounted-manager"&&fs::is_regular_file(profile/L"mounted-manager.fixture"),"isolated test profile marker");
    wchar_t actual[128]{},inputName[128]{};DWORD bytes=0;
    Check(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,actual,sizeof actual,&bytes)&&deskName==actual,"child launched on expected private desktop");
    HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if(input){GetUserObjectInformationW(input,UOI_NAME,inputName,sizeof inputName,&bytes);CloseDesktop(input);}
    Check(deskName!=inputName,"test must never run on interactive desktop");
    const auto path=(profile/L"application-settings.json").u8string();
            Com com;
            auto hinst=GetModuleHandleW(nullptr);
            const wchar_t klass[]=L"AyuMountedManagerMockHost";
            WNDCLASSW wc{};wc.hInstance=hinst;wc.lpszClassName=klass;wc.lpfnWndProc=DefWindowProcW;
            Check(RegisterClassW(&wc)!=0,"register isolated manager host");
            HWND host=nullptr,icon=nullptr;
            auto createHost=[&]{
                host=CreateWindowExW(WS_EX_NOACTIVATE,klass,L"",WS_POPUP|WS_VISIBLE|WS_CLIPCHILDREN,40,40,1700,940,nullptr,nullptr,hinst,nullptr);
                icon=CreateWindowExW(0,klass,L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,0,0,1700,940,host,nullptr,hinst,nullptr);
                Check(host&&icon,"create new private desktop host");
            };
            createHost();
            const HWND ceiling=CreateWindowExW(WS_EX_NOACTIVATE,klass,L"",WS_POPUP|WS_VISIBLE,40,40,80,60,nullptr,nullptr,hinst,nullptr);
            const HWND anchor=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,klass,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,hinst,nullptr);
            Check(ceiling&&anchor,"normal ceiling and independent popup anchor");
            auto above=[](HWND a,HWND b){for(HWND w=GetWindow(a,GW_HWNDNEXT);w;w=GetWindow(w,GW_HWNDNEXT))if(w==b)return true;return false;};
            auto mount=std::make_shared<CanvasMountPorts>();
            mount->host=[&]{DWORD pid=0;GetWindowThreadProcessId(host,&pid);return host&&IsWindow(host)&&pid==GetCurrentProcessId()&&GetParent(icon)==host?host:nullptr;};
            // Emulate a compact CI desktop without changing the user's display mode.
            mount->monitorInfoForTest=[](HMONITOR,MONITORINFO& info){info.rcMonitor={0,0,1024,768};info.rcWork={0,0,1024,720};info.dwFlags=MONITORINFOF_PRIMARY;return true;};
            mount->systemFixtureForTest=[](const std::string& path){return MakeSystemCanvasFeatureForTest(path,{true,[]{return false;},[]{},[](const std::string&) {}});};
            std::vector<fs::path> openedFolders;mount->revealFolderForTest=[&](const std::wstring& value){openedFolders.emplace_back(value);};
            mount->menuAnchor=[&]{return anchor;};
            mount->menuAllowed=[&]{return mount->host()&&above(ceiling,host);};
            mount->placeMenu=[&](HWND menu){return SetWindowPos(menu,ceiling,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW)&&above(ceiling,menu)&&above(menu,host);};
            auto children=[&]{
                std::vector<HWND> result;
                for(HWND w=GetWindow(host,GW_CHILD);w;w=GetWindow(w,GW_HWNDNEXT)){
                    DWORD pid=0;GetWindowThreadProcessId(w,&pid);wchar_t cls[64]{};GetClassNameW(w,cls,64);
                    if(pid==GetCurrentProcessId()&&wcscmp(cls,L"LumeNativeDesktopWidget")==0)result.push_back(w);
                }
                return result;
            };
            auto pump=[](int ms){const auto end=GetTickCount64()+static_cast<ULONGLONG>(ms);do{MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}Sleep(5);}while(GetTickCount64()<end);};
            auto read=[&](const wchar_t* name){std::ifstream s(profile/name,std::ios::binary);Check(static_cast<bool>(s),"read isolated mounted preferences");return std::string(std::istreambuf_iterator<char>(s),{});};
            const auto resizeEdge=[&](HWND target,int x,int y,int dy,bool top,const auto& snapshot){
                RECT before{};GetWindowRect(target,&before);
                SendMessageW(target,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                SendMessageW(target,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y+dy));
                SendMessageW(target,WM_LBUTTONUP,0,MAKELPARAM(x,y));
                pump(100);RECT after{};GetWindowRect(target,&after);
                if(!(after.left==before.left&&after.right==before.right&&
                    (top?(after.top<before.top&&after.bottom==before.bottom):(after.top==before.top&&after.bottom>before.bottom)))){
                    std::ostringstream detail;detail<<"actual mounted poster edge resize top="<<top<<" point="<<x<<","<<y<<" delta="<<dy
                        <<" before="<<before.left<<","<<before.top<<","<<before.right<<","<<before.bottom
                        <<" after="<<after.left<<","<<after.top<<","<<after.right<<","<<after.bottom;
                    throw std::runtime_error(detail.str());
                }
                const auto geometry=snapshot()["geometry"];
                Check(geometry["x"]==after.left&&geometry["y"]==after.top&&geometry["height"]==after.bottom-after.top,
                    "visual-edge resize commits exact native saved geometry");
            };
            {
                unsigned opens=0,changes=0,copies=0;CanvasWidgets widgets(hinst,path,[&](const std::wstring&){++changes;},[&](std::string_view){++opens;},mount);
                widgets.SetGameCoverScopeHandler([&](uint32_t,uint32_t){++copies;});
                SetWindowPos(host,ceiling,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                Check(widgets.SetAllMaterial(false,false,true),"mounted manager preserves existing settings entry point");
                for(size_t i=0;i<5;++i)Check(widgets.HandlePage(Command(i,0),nullptr).has_value(),"enable through real manager");
                pump(200);
                if(children().size()!=5||!widgets.Running())std::wcerr<<L"MOUNT_MANAGER count="<<children().size()<<L" "<<widgets.State()<<L"\\n";Check(children().size()==5&&widgets.Running(),"all five actual manager windows mounted as children");
                const auto newCover=widgets.HandleMessage(LR"({"version":1,"scope":"canvas-settings","id":"canvasGameCover","action":"createInstance","fields":{}})",nullptr);
                Check(newCover&&Json::parse(*newCover).value("ok",false)&&copies==1&&children().size()==6,"second game cover independent through existing protocol");
                const auto geo=widgets.HandleMessage(LR"({"version":1,"scope":"canvas-settings","id":"canvasRing","action":"geometry","fields":{"x":140,"y":150,"width":340,"height":340}})",nullptr);
                Check(geo&&Json::parse(*geo).value("ok",false),"geometry through actual mounted settings protocol");
                Check(widgets.HandlePage(Command(0,2),nullptr).has_value()&&opens==1,"original settings callback routed");
                auto setting=[&](const char* id,const char* action,Json fields){
                    const auto msg=Json{{"version",1},{"scope","canvas-settings"},{"id",id},{"action",action},{"fields",std::move(fields)}}.dump(-1,' ',true);
                    const auto reply=widgets.HandleMessage(std::wstring(msg.begin(),msg.end()),nullptr);
                    Check(reply.has_value(),"mounted component settings reply");
                    auto value=Json::parse(*reply);Check(value.value("ok",false),"mounted component settings succeeded");return value;
                };
                setting("canvasGameCover","selectInstance",{{"slot",0}});
                setting("canvasGameCover","geometry",{{"x",540},{"y",110},{"width",320},{"height",380}});
                setting("canvasGameCover","selectGame",{{"id","4294967200"}});
                const auto deadline=GetTickCount64()+3500;
                while(!setting("canvasGameCover","snapshot",Json::object())["settings"].value("coverReady",false)&&GetTickCount64()<deadline)pump(25);
                Check(setting("canvasGameCover","snapshot",Json::object())["settings"].value("coverReady",false),"actual mounted selected poster decoded");
                setting("canvasContainer","geometry",{{"x",100},{"y",440},{"width",160},{"height",120}});
                setting("canvasContainer","setLayout",{{"value","preview"}});
                pump(250);
                auto findTitle=[&](const wchar_t* title,int x){
                    for(auto h:children()){wchar_t n[96]{};GetWindowTextW(h,n,96);RECT rect{};GetWindowRect(h,&rect);
                        if(!wcscmp(n,title)&&std::abs(rect.left-x)<3)return h;}
                    return static_cast<HWND>(nullptr);
                };
                const auto game=findTitle(L"\u6e38\u620f\u5c55\u793a\u5361",540);
                const auto box=findTitle(L"\u7075\u52a8\u6536\u7eb3\u76d2",100);
                // Regression: a preferred x=1100 is legitimately fitted on a small monitor.
                // The actual HWND must exist at the fitted screen coordinate, not the preferred x.
                setting("canvasSteam","geometry",{{"x",1100},{"y",80},{"width",420},{"height",240}});
                Check(findTitle(L"\u6e38\u620f\u5899",604)!=nullptr,"small monitor fits real game wall inside its work area");
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",420},{"height",240}});
                auto wallState=setting("canvasSteam","snapshot",Json::object())["settings"];
                const auto wallDeadline=GetTickCount64()+3500;
                while((wallState.value("loading",false)||wallState.value("visibleCount",0)==0)&&GetTickCount64()<wallDeadline){
                    pump(25);wallState=setting("canvasSteam","snapshot",Json::object())["settings"];
                }
                const auto wall=findTitle(L"\u6e38\u620f\u5899",520);
                if(!game||!box||!wall||!wallState.value("visibleCount",0)){
                    std::ostringstream diagnostic;diagnostic<<"mounted discovery game="<<bool(game)<<" container="<<bool(box)<<" wall="<<bool(wall)<<" visible="<<wallState.value("visibleCount",0);
                    for(auto h:children()){RECT rect{};GetWindowRect(h,&rect);diagnostic<<" HWND("<<rect.left<<","<<rect.top<<","<<rect.right<<","<<rect.bottom<<")";}
                    throw std::runtime_error(diagnostic.str());
                }
                auto dragBody=[&](HWND h,const char* id,int hitX=-1,int hitY=-1){
                    RECT before{},client{};GetWindowRect(h,&before);GetClientRect(h,&client);
                    const int x=hitX>=0?hitX:client.right/2,y=hitY>=0?hitY:client.bottom/2;
                    SendMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                    SendMessageW(h,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x+45,y+33));
                    SendMessageW(h,WM_LBUTTONUP,0,MAKELPARAM(x,y));
                    pump(100);
                    RECT after{};GetWindowRect(h,&after);
                    auto state=setting(id,"snapshot",Json::object());
                    Check(after.left!=before.left&&after.top!=before.top&&after.right-after.left==before.right-before.left&&after.bottom-after.top==before.bottom-before.top,
                        "whole body drag moves native HWND without resizing");
                    if(state["geometry"]["x"]!=after.left||state["geometry"]["y"]!=after.top){
                        std::ostringstream detail;detail<<"body drag saves placement "<<id<<" before="<<before.left<<","<<before.top
                            <<" after="<<after.left<<","<<after.top<<","<<after.right<<","<<after.bottom<<" saved="<<state["geometry"].dump();
                        throw std::runtime_error(detail.str());
                    }
                };
                // The single card uses its visible poster body (height minus
                // 28 DIP title gutter), not the full transparent HWND edge.
                // Exercise the real layered hit target before delivering client
                // mouse messages to this isolated mounted native window.
                const auto gameGeometry=[&]{return setting("canvasGameCover","snapshot",Json::object())["geometry"];};
                const auto resetGame=[&](bool restore=false){
                    // The ceiling stays above the mounted host at its upper-left
                    // corner. The card edge test remains inside the compact test
                    // work area and unobstructed by that ceiling.
                    setting("canvasGameCover","geometry",{{"x",restore?540:560},{"y",restore?110:190},{"width",320},{"height",380}});
                    SetWindowPos(game,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                    pump(40);
                };
                const auto resizeGame=[&](int x,int y,int dx,int dy,unsigned sides){
                    RECT before{};GetWindowRect(game,&before);
                    POINT screen{x,y};ClientToScreen(game,&screen);
                    const HWND hit=WindowFromPoint(screen);
                    const auto hitCode=SendMessageW(game,WM_NCHITTEST,0,MAKELPARAM(screen.x,screen.y));
                    if(hit!=game||hitCode!=HTCLIENT){
                        wchar_t cls[96]{};if(hit)GetClassNameW(hit,cls,96);
                        RECT ceilingRect{};GetWindowRect(ceiling,&ceilingRect);
                        std::wcerr<<L"SINGLE_COVER_EDGE sides="<<sides<<L" local=("<<x<<L","<<y<<L") screen=("<<screen.x<<L","<<screen.y
                            <<L") card="<<game<<L" hit="<<hit<<L" hitClass="<<cls<<L" targetHT="<<hitCode
                            <<L" rect=("<<before.left<<L","<<before.top<<L","<<before.right<<L","<<before.bottom
                            <<L") dpi="<<GetDpiForWindow(game)<<L" ceiling="<<ceiling<<L" overlaps="<<PtInRect(&ceilingRect,screen)<<L"\n";
                    }
                    Check(hit==game,"visible game-card edge pixels receive actual desktop input");
                    Check(hitCode==HTCLIENT,"mounted game edge uses client hit path rather than top-level sizing loop");
                    SendMessageW(game,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
                    Check(GetCapture()==game,"visible poster resizing takes native mouse capture");
                    SendMessageW(game,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x+dx,y+dy));
                    SendMessageW(game,WM_LBUTTONUP,0,MAKELPARAM(x,y));pump(45);
                    RECT after{};GetWindowRect(game,&after);
                    Check((sides&1u?(dx<0?after.left<before.left:after.left>before.left):after.left==before.left)&&
                          (sides&2u?(dx>0?after.right>before.right:after.right<before.right):after.right==before.right)&&
                          (sides&4u?(dy<0?after.top<before.top:after.top>before.top):after.top==before.top)&&
                          (sides&8u?(dy>0?after.bottom>before.bottom:after.bottom<before.bottom):after.bottom==before.bottom),
                        "single-card visible edge/corner resizes precisely the grabbed edges; opposites are fixed");
                    const auto state=gameGeometry();
                    Check(state["x"]==after.left&&state["y"]==after.top&&state["width"]==after.right-after.left&&state["height"]==after.bottom-after.top,
                        "single-card native resize saves exact geometry");
                };
                widget_hover::Settings noZoom{0,0,144};
                widget_hover::Set(glass_scope::CanvasGameCover,&noZoom);
                float round=28.f;widget_corner::Set(glass_scope::CanvasGameCover,&round);
                SendMessageW(game,WM_SETTINGCHANGE,0,0);pump(40);
                resetGame();resizeGame(3,176,-24,0,1);
                resetGame();resizeGame(316,176,24,0,2);
                resetGame();resizeGame(160,3,0,-24,4);
                resetGame();resizeGame(160,348,0,24,8);
                resetGame();resizeGame(10,10,-24,-24,5);
                resetGame();resizeGame(310,10,24,-24,6);
                resetGame();resizeGame(10,342,-24,24,9);
                resetGame();resizeGame(310,342,24,24,10);
                resetGame();resizeGame(316,176,-24,0,2);
                resetGame();resizeGame(160,348,0,-24,8);
                // Whole-card animation maps the visible inner poster edges
                // to the same native resize guide without moving the item crop.
                const widget_hover::Settings wholeZoom{100,100,144};
                widget_hover::Set(glass_scope::CanvasGameCover,&wholeZoom);
                SendMessageW(game,WM_SETTINGCHANGE,0,0);resetGame();
                SendMessageW(game,WM_MOUSELEAVE,0,0);pump(220);
                BOOL cardAnimate=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&cardAnimate,0);
                const float cardScale=cardAnimate?.94f:1.f;
                const int visualTop=static_cast<int>(std::lround(190.f+(3.f-190.f)*cardScale));
                SendMessageW(game,WM_MOUSEMOVE,0,MAKELPARAM(160,visualTop));pump(45);
                resizeGame(160,visualTop,0,-24,4);
                widget_hover::Set(glass_scope::CanvasGameCover,nullptr);widget_corner::Set(glass_scope::CanvasGameCover,nullptr);
                SendMessageW(game,WM_SETTINGCHANGE,0,0);resetGame(true);
                std::cout<<"PASS single game-cover visible four edges/corners, true hit, fixed opposite edges and hover transform\n";
                dragBody(game,"canvasGameCover");
                dragBody(box,"canvasContainer");
                // Choose first displayed poster's center in the known one-row
                // layout, not a blank gap or resize edge. Drag must move the
                // entire widget without reordering the games or launching one.
                const auto idsOf=[](const Json& state){Json orderedIds=Json::array();for(const auto& item:state["games"])orderedIds.push_back(item["id"]);return orderedIds;};
                const auto priorIds=idsOf(wallState);const int n=wallState.value("visibleCount",0);
                const float cw=202.f/1.32f/1.5f,ch=cw*1.5f,content=n*(cw+7.f)-7.f;
                const int x=static_cast<int>(8.f+std::max(0.f,(404.f-content)*.5f)+cw*.5f);
                const int y=static_cast<int>(8.f+202.f-ch*.5f);
                const auto wallSnapshot=[&]{return setting("canvasSteam","snapshot",Json::object());};
                resizeEdge(wall,x,static_cast<int>(std::lround(8.f+202.f-ch)),-32,true,wallSnapshot);
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",420},{"height",240}});
                resizeEdge(wall,x,210,32,false,wallSnapshot);
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",420},{"height",240}});
                // Opt-in whole-wall magnification must use the presented,
                // smaller visual poster edge, then retain native resize.
                widget_hover::Settings whole{100,100,144};widget_hover::Set(glass_scope::CanvasSteam,&whole);
                SendMessageW(wall,WM_SETTINGCHANGE,0,0);SendMessageW(wall,WM_MOUSELEAVE,0,0);
                pump(190);
                BOOL wholeEnabled=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&wholeEnabled,0);const float visualScale=wholeEnabled?.94f:1.f;
                const int visualX=static_cast<int>(std::lround(210.f+(x-210.f)*visualScale));
                const int visualY=static_cast<int>(std::lround(120.f+(8.f+202.f-ch-120.f)*visualScale));
                SendMessageW(wall,WM_MOUSEMOVE,0,MAKELPARAM(visualX,visualY));pump(70);
                resizeEdge(wall,visualX,visualY,-32,true,wallSnapshot);
                widget_hover::Set(glass_scope::CanvasSteam,nullptr);SendMessageW(wall,WM_SETTINGCHANGE,0,0);
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",420},{"height",240}});
                dragBody(wall,"canvasSteam",x,y);
                Check(idsOf(setting("canvasSteam","snapshot",Json::object())["settings"])==priorIds,"dragging a poster moves whole game wall, preserves game order");
                // A wall with only one visible card/one column must use the
                // same whole-component drag path, not treat its poster as a
                // special sorting target or launch the game.
                std::vector<std::string> hiddenForNarrow;std::string keptGame;
                for(const auto& row:wallState["games"])if(!row.value("hidden",false)){
                    const auto gameId=row["id"].get<std::string>();
                    if(keptGame.empty())keptGame=gameId;else hiddenForNarrow.push_back(gameId);
                }
                for(const auto& gameId:hiddenForNarrow)setting("canvasSteam","hide",{{"id",gameId}});
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",300},{"height",600}});
                Check(setting("canvasSteam","snapshot",Json::object())["settings"].value("visibleCount",0)==1,"single-column wall has exactly one visible poster");
                resizeEdge(wall,150,144,-32,true,wallSnapshot);
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",300},{"height",600}});
                resizeEdge(wall,150,570,32,false,wallSnapshot);
                setting("canvasSteam","geometry",{{"x",520},{"y",80},{"width",300},{"height",600}});
                dragBody(wall,"canvasSteam",150,357);
                Check(idsOf(setting("canvasSteam","snapshot",Json::object())["settings"])==priorIds,"single-column whole-wall drag preserves ordering");
                std::cout<<"PASS single-column and multi-poster wall body drag and saved geometry\n";

                auto chooseMenu=[&](HWND item,unsigned steps,int hitX,int hitY){
                    mountedMenuTarget=item;mountedMenuFound=false;mountedMenuDownSteps=steps;
                    const auto timer=SetTimer(nullptr,0,15,SelectMountedSettings);
                    Check(timer!=0,"isolated context menu command driver");
                    SendMessageW(item,WM_RBUTTONUP,0,MAKELPARAM(hitX,hitY));
                    KillTimer(nullptr,timer);mountedMenuTarget=nullptr;mountedMenuDownSteps=1;
                    Check(mountedMenuFound,"actual mounted context menu opened");
                    pump(30);
                };
                chooseMenu(wall,0,150,357);
                fs::path expectedGameRoot;
                if(keptGame=="4294967000")expectedGameRoot=profile.parent_path()/L"SteamFixture"/L"steamapps"/L"common"/L"FixtureGame";
                else if(keptGame=="4294967001")expectedGameRoot=profile.parent_path()/L"SteamFixture"/L"steamapps"/L"common"/L"HiddenGame";
                else if(keptGame=="4294967003")expectedGameRoot=profile.parent_path()/L"SteamSecondFixture"/L"steamapps"/L"common"/L"SecondGame";
                Check(!expectedGameRoot.empty()&&openedFolders.size()==1&&openedFolders.back()==fs::canonical(expectedGameRoot),"wall menu opens selected game's real installation folder, not cover cache");
                for(const auto& gameId:hiddenForNarrow)setting("canvasSteam","restore",{{"id",gameId}});
                const auto ringWidget=findTitle(L"\u73af\u5f62\u5e94\u7528\u9009\u62e9\u5668",140);
                Check(ringWidget!=nullptr,"find ring component for folder command");
                chooseMenu(ringWidget,0,170,60);
                Check(openedFolders.size()==2&&openedFolders.back()==fs::canonical(profile.parent_path()),"ring icon menu opens local shortcut folder without launching the icon");
                RECT gameBounds{};GetClientRect(game,&gameBounds);
                chooseMenu(game,2,gameBounds.right/2,gameBounds.bottom/2);
                Check(openedFolders.size()==3&&openedFolders.back()==fs::canonical(profile.parent_path()/L"GameCoverFixture"/L"steamapps"/L"common"/L"LocalPosterGame"),"single poster context menu opens game's installation folder");
                setting("canvasContainer","setLayout",{{"value","grid"}});
                setting("canvasContainer","geometry",{{"x",100},{"y",440},{"width",300},{"height",220}});
                pump(100);
                Check(!setting("canvasContainer","snapshot",Json::object())["settings"]["items"].empty(),"container has actual mapped local icon");
                chooseMenu(box,0,50,50);
                Check(openedFolders.size()==4&&openedFolders.back()==fs::canonical(profile.parent_path()/L"mapped"),"container file menu opens mapped item's folder");
                setting("canvasContainer","geometry",{{"x",100},{"y",440},{"width",160},{"height",120}});
                setting("canvasContainer","setLayout",{{"value","preview"}});
                std::cout<<"PASS actual native right-click folder commands for game wall, ring icon, single poster and container; no Explorer launch in fixture\n";
                mountedMenuTarget=game;mountedMenuFound=false;
                const auto menuTimer=SetTimer(nullptr,0,15,SelectMountedSettings);
                Check(menuTimer!=0,"mounted menu automated driver");
                RECT gc{};GetClientRect(game,&gc);
                SendMessageW(game,WM_RBUTTONUP,0,MAKELPARAM(gc.right/2,gc.bottom/2));
                KillTimer(nullptr,menuTimer);mountedMenuTarget=nullptr;
                Check(mountedMenuFound&&opens==2,"loaded-game actual right-click popup can open settings");
                SendMessageW(game,WM_MOUSELEAVE,0,0);pump(450);
                auto printFrame=[&](HWND hwnd){
                    RECT rect{};GetClientRect(hwnd,&rect);
                    const unsigned w=rect.right,h=rect.bottom;
                    HDC dc=CreateCompatibleDC(nullptr);BITMAPINFO info{};
                    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-static_cast<LONG>(h);
                    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
                    void* bytes=nullptr;HBITMAP dib=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bytes,nullptr,0);
                    Check(dc&&dib&&bytes,"idle trim fixture print surface");
                    auto before=SelectObject(dc,dib);
                    SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
                    const auto* pixels=static_cast<const uint32_t*>(bytes);
                    std::vector<uint32_t> result(pixels,pixels+static_cast<size_t>(w)*h);
                    SelectObject(dc,before);DeleteObject(dib);DeleteDC(dc);return result;
                };
                const auto priorPixels=printFrame(game);RECT beforeTrim{};GetWindowRect(game,&beforeTrim);
                POINT center{(beforeTrim.left+beforeTrim.right)/2,(beforeTrim.top+beforeTrim.bottom)/2};
                const auto hitBefore=WindowFromPoint(center);
                const auto trimDeadline=GetTickCount64()+8500;
                while(!GetPropW(game,L"AyuIdleRasterTrimmed")&&GetTickCount64()<trimDeadline)pump(30);
                Check(GetPropW(game,L"AyuIdleRasterTrimmed")!=nullptr,"idle game card releases all scratch WIC/readback/DIB surfaces after six seconds");
                RECT still{};GetWindowRect(game,&still);
                Check(IsWindowVisible(game)&&EqualRect(&beforeTrim,&still)&&WindowFromPoint(center)==hitBefore,"idle trim leaves displayed HWND and mouse hit geometry unchanged");
                const auto rehydrated=printFrame(game);
                Check(!GetPropW(game,L"AyuIdleRasterTrimmed")&&priorPixels==rehydrated,"next paint recreates the exact same game poster after idle trim");
                dragBody(game,"canvasGameCover");
                std::cout<<"PASS loaded game card move/settings and compact container center-drag save\n";
                for(auto child:children())Check(GetParent(child)==host&&above(child,icon)&&IsWindowVisible(child)&&!(GetWindowLongPtrW(child,GWL_EXSTYLE)&WS_EX_TOPMOST),"all actual manager children normal band");
                const auto originalPrefs=read(L"canvasRing.json");const auto prior=children();
                for(int i=0;i<20;++i){
                    SetWindowPos(host,HWND_TOP,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
                    for(auto child:children())Check(above(child,icon),"host raise retains all component order");
                    SetWindowPos(host,ceiling,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
                }
                // Destroy only our private host to emulate Explorer replacement.
                DestroyWindow(host);host=icon=nullptr;pump(50);
                for(auto child:prior)Check(!IsWindow(child),"destroyed private host removed each child");
                widgets.SuspendMountedWindows();
                Check(!widgets.Running()&&read(L"canvasRing.json")==originalPrefs,"host loss does not rewrite saved enabled placement");
                createHost();SetWindowPos(host,ceiling,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
                widgets.Restore();pump(220);
                Check(children().size()==6&&widgets.Running()&&read(L"canvasRing.json")==originalPrefs,"real manager remounts all enabled widgets after new host");
                widgets.RefreshMountedWindows();
                Check(widgets.SetAllMaterial(true,false,false),"real manager applies glass to mounted group");
                Check(widgets.HandlePage(Command(0,1),nullptr).has_value()&&children().size()==5,"disable one mounted widget only");
                Check(widgets.HandlePage(Command(0,0),nullptr).has_value()&&children().size()==6,"reenable mounted widget");
                Check(changes>0,"original settings notifications retained");
                const auto final=children();widgets.Shutdown();
                for(auto child:final)Check(!IsWindow(child),"mounted manager shutdown removes every child");
            }
            {
                const auto multiProfile=profile/L"multirow";Check(fs::create_directory(multiProfile),"create isolated multi-row settings");
                Check(fs::copy_file(profile.parent_path()/L"steam-scroll.json.games",multiProfile/L"canvasSteam.json.games"),"seed many actual game posters");
                CanvasWidgets many(hinst,(multiProfile/L"application-settings.json").u8string(),[](const std::wstring&){},[](std::string_view){},mount);
                Check(many.SetAllMaterial(false,false,true)&&many.HandlePage(Command(2,0),nullptr).has_value(),"enable actual independently mounted multi-row game wall");
                auto multiSetting=[&](const char* action,Json fields){
                    const auto msg=Json{{"version",1},{"scope","canvas-settings"},{"id","canvasSteam"},{"action",action},{"fields",std::move(fields)}}.dump(-1,' ',true);
                    const auto reply=many.HandleMessage(std::wstring(msg.begin(),msg.end()),nullptr);
                    Check(reply.has_value(),"multi-row settings reply");auto value=Json::parse(*reply);Check(value.value("ok",false),"multi-row settings action");return value;
                };
                const auto geometry=Json{{"x",480},{"y",80},{"width",480},{"height",434}};
                multiSetting("geometry",geometry);
                const auto multiSnap=[&]{return multiSetting("snapshot",Json::object());};
                const auto until=GetTickCount64()+3500;
                while(multiSnap()["settings"].value("loading",true)&&GetTickCount64()<until)pump(25);
                Check(multiSnap()["settings"].value("visibleCount",0)==14&&children().size()==1,"actual mounted multi-row wall populated");
                const auto target=children().front();
                // 480×434 with 14 posters produces two rows. The first
                // poster starts at 60.7 DIP; the last row ends at 404.
                resizeEdge(target,52,61,-32,true,multiSnap);
                multiSetting("geometry",geometry);
                resizeEdge(target,52,404,32,false,multiSnap);
                many.Shutdown();
            }
            std::cout<<"PASS mounted single-row, single-column and multi-row visual top/bottom edge resize; body movement remains distinct\\n";
            DestroyWindow(anchor);DestroyWindow(ceiling);DestroyWindow(host);UnregisterClassW(klass,hinst);

}
void MountedManager(const fs::path& folder){
    const auto profile=folder/L"mounted-manager";Check(fs::create_directory(profile),"create separate mounted profile");
    Text(profile/L"mounted-manager.fixture","owned test fixture");
    for(const auto& pair:std::array<std::pair<const wchar_t*,const wchar_t*>,4>{{{L"ring.json.apps",L"canvasRing.json.apps"},{L"system.json.system-slots",L"canvasSystem.json.system-slots"},{L"steam.json.games",L"canvasSteam.json.games"},{L"container.json.container",L"canvasContainer.json.container"}}})
        Check(fs::copy_file(folder/pair.first,profile/pair.second),"copy only isolated feature fixture");
    SeedEmptyCover(profile);
    Check(fs::copy_file(folder/L"cover-instance-a.json.gamecover",profile/L"canvasGameCover.json.gamecover",fs::copy_options::overwrite_existing),"use loaded local game poster fixture");
    const auto deskName=L"AyuMountedManager-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HDESK desktop=CreateDesktopW(deskName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    Check(desktop!=nullptr,"private non-input desktop for mounted manager");
    struct CloseDesk{HDESK h;~CloseDesk(){if(h)CloseDesktop(h);}} closeDesk{desktop};
    // WIC/COM or a finishing local driver query may retain a desktop reference
    // in a worker. The actual renderer is process-isolated, so the test also
    // owns a bounded child process and verifies that process and desktop exit.
    wchar_t exe[32768]{},station[128]{};DWORD count=0;
    Check(GetModuleFileNameW(nullptr,exe,32768)>0&&GetUserObjectInformationW(GetProcessWindowStation(),UOI_NAME,station,sizeof station,&count),"fixture executable and private station");
    std::wstring target=std::wstring(station)+L"\\"+deskName;
    std::wstring command=L"\""+std::wstring(exe)+L"\" --mounted-manager-child \""+profile.wstring()+L"\" \""+deskName+L"\"";
    HANDLE job=CreateJobObjectW(nullptr,nullptr);
    Check(job!=nullptr,"private child job");struct Job{HANDLE h;~Job(){if(h)CloseHandle(h);}} ownedJob{job};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    Check(SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof limits)!=FALSE,"private child cleanup limit");
    STARTUPINFOW si{};si.cb=sizeof si;si.lpDesktop=target.data();PROCESS_INFORMATION pi{};
    Check(CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&si,&pi)!=FALSE,"launch isolated mounted manager process");
    struct Process{HANDLE h,t;~Process(){if(t)CloseHandle(t);if(h)CloseHandle(h);}} process{pi.hProcess,pi.hThread};
    if(!AssignProcessToJobObject(job,pi.hProcess)){TerminateProcess(pi.hProcess,99);throw std::runtime_error("assign own test process job");}
    ResumeThread(pi.hThread);
    if(WaitForSingleObject(pi.hProcess,25000)!=WAIT_OBJECT_0){TerminateJobObject(job,98);throw std::runtime_error("mounted manager child timed out");}
    DWORD result=1;GetExitCodeProcess(pi.hProcess,&result);
    std::ifstream log(profile/L"mounted-manager.result");const std::string info{std::istreambuf_iterator<char>(log),{}};
    if(result!=0)std::cerr<<"MOUNT_MANAGER_CHILD "<<result<<" "<<info<<"\n";
    Check(result==0&&info=="PASS","mounted actual CanvasWidgets process returned pass");
    CloseHandle(job);ownedJob.h=nullptr;
    bool closed=CloseDesktop(desktop)!=FALSE;for(int i=0;i<20&&!closed;++i){Sleep(50);closed=CloseDesktop(desktop)!=FALSE;}
    Check(closed,"private mounted manager process and desktop released");closeDesk.h=nullptr;
    std::cout<<"PASS mounted actual CanvasWidgets settings, geometry, enable/disable, 2 game cards, 20 raises, host replacement and shutdown\n";
}
void WindowSmoke(const fs::path& folder){
    // This mode is explicitly opt-in. Reuse only the fixture data written in
    // Temp by Features; no desktop shortcuts or installed user settings.
    const auto copyFixture=[&](const wchar_t* from,const wchar_t* to){Check(fs::copy_file(folder/from,folder/to,fs::copy_options::none),"copy isolated fixture settings");};
    copyFixture(L"ring.json.apps",L"canvasRing.json.apps");
    copyFixture(L"system.json.system-slots",L"canvasSystem.json.system-slots");
    copyFixture(L"steam.json.games",L"canvasSteam.json.games");
    copyFixture(L"container.json.container",L"canvasContainer.json.container");
    SeedEmptyCover(folder);
    ColorJpeg(folder/L"mapped"/L"smoke-landscape.jpg",32,40,210,48,30);
    const auto path=(folder/L"isolated.json").u8string();
    auto pump=[](std::chrono::milliseconds duration){
        const auto deadline=std::chrono::steady_clock::now()+duration;
        do{MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message==WM_QUIT)continue;TranslateMessage(&message);DispatchMessageW(&message);}Sleep(10);}while(std::chrono::steady_clock::now()<deadline);
    };
    {
        CanvasWidgets widgets(GetModuleHandleW(nullptr),path,{});widgets.Restore();State(widgets);
        Check(widgets.SetAllMaterial(false,false,true),"prepare isolated no-material windows");
        struct Stop{CanvasWidgets& value;~Stop(){value.Shutdown();}} stop{widgets};
        const auto verifyPreviewLifecycle=[&]{
            struct Search{
                HWND found=nullptr;unsigned matches=0;
                static BOOL CALLBACK Visit(HWND hwnd,LPARAM value){
                    auto& self=*reinterpret_cast<Search*>(value);
                    DWORD pid=0;const DWORD tid=GetWindowThreadProcessId(hwnd,&pid);
                    if(pid!=GetCurrentProcessId()||tid!=GetCurrentThreadId())return TRUE;
                    wchar_t klass[96]{},title[96]{};
                    GetClassNameW(hwnd,klass,96);GetWindowTextW(hwnd,title,96);
                    if(std::wstring_view(klass)==L"LumeNativeDesktopWidget"&&std::wstring_view(title)==L"\u7075\u52a8\u6536\u7eb3\u76d2"){
                        self.found=hwnd;++self.matches;
                    }
                    return TRUE;
                }
            } search;
            EnumThreadWindows(GetCurrentThreadId(),Search::Visit,reinterpret_cast<LPARAM>(&search));
            Check(search.matches==1&&search.found&&IsWindowVisible(search.found),"locate only this test thread's own native container window");
            const HWND hwnd=search.found;
            const auto read=[&]{std::ifstream stream(folder/L"canvasContainer.json",std::ios::binary);
                Check(static_cast<bool>(stream),"read isolated compact window preferences");
                return std::string(std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>());};
            const auto compactBytes=read();
            auto state=Json::parse(widgets.State(),nullptr,false);
            Check(state["items"][3]["width"]==160&&state["items"][3]["height"]==120,"actual enabled widget persistent bounds compact");
            RECT compact{},client{};
            Check(GetWindowRect(hwnd,&compact)&&GetClientRect(hwnd,&client)&&client.right>0&&client.bottom>0,"read own actual compact HWND bounds");
            const auto leftUpDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
            while((GetAsyncKeyState(VK_LBUTTON)&0x8000)&&std::chrono::steady_clock::now()<leftUpDeadline)pump(std::chrono::milliseconds(30));
            Check(!(GetAsyncKeyState(VK_LBUTTON)&0x8000),"test avoids interfering with an active physical mouse press");
            // Direct synchronous messages to the already-verified test HWND,
            // no physical input injection, cursor movement or item double-click.
            const auto center=MAKELPARAM(client.right/2,client.bottom/2);
            SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,center);
            SendMessageW(hwnd,WM_LBUTTONUP,0,center);
            RECT expanded{};const auto animationEnd=std::chrono::steady_clock::now()+std::chrono::milliseconds(800);
            do{GetWindowRect(hwnd,&expanded);if(expanded.right-expanded.left>=compact.right-compact.left+18||expanded.bottom-expanded.top>=compact.bottom-compact.top+18)break;pump(std::chrono::milliseconds(8));}
            while(std::chrono::steady_clock::now()<animationEnd);
            Check(IsWindow(hwnd)&&GetWindowRect(hwnd,&expanded)&&(expanded.right-expanded.left>=compact.right-compact.left+18||expanded.bottom-expanded.top>=compact.bottom-compact.top+18),"same real HWND expands toward snug content size");
            Search again;EnumThreadWindows(GetCurrentThreadId(),Search::Visit,reinterpret_cast<LPARAM>(&again));
            Check(again.matches==1&&again.found==hwnd,"preview did not create separate desktop widget HWND");
            state=Json::parse(widgets.State(),nullptr,false);
            Check(state["items"][3]["width"]==160&&state["items"][3]["height"]==120&&read()==compactBytes,"actual expanded HWND bounds not persisted");
            SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
            pump(std::chrono::milliseconds(300));
            const UINT dismiss=RegisterWindowMessageW(L"Lume.CanvasPreviewDismiss.v1");
            Check(dismiss!=0,"private preview dismiss message registered");SendMessageW(hwnd,dismiss,0,0);
            pump(std::chrono::milliseconds(400));
            const auto restored=[&]{
                RECT r{};return GetWindowRect(hwnd,&r)&&EqualRect(&r,&compact);
            };
            if(!restored()){
                // Explicit configuration also closes the temporary preview.
                // Use a same-value material action to exercise the host's deterministic
                // close-before-settings path without changing preferences.
                Check(widgets.HandlePage(Command(3,6),nullptr).has_value(),"close preview via unchanged material command");
                pump(std::chrono::milliseconds(150));
            }
            Check(restored()&&read()==compactBytes,"actual popup retract restores exact compact HWND bounds and preferences");
            std::cout<<"PASS real native container same-HWND preview expansion and retraction\n";
        };

        for(size_t i=0;i<ids.size();++i){
            if(i==3){
                const auto response=widgets.HandleMessage(LR"({"version":1,"scope":"canvas-settings","id":"canvasContainer","action":"setLayout","fields":{"value":"preview"}})",nullptr);
                Check(response.has_value(),"native preview layout request handled");
                auto j=Json::parse(*response,nullptr,false);
                Check(j.is_object()&&j.value("ok",false)&&j["settings"]["layout"]=="preview","native preview compact configuration accepted");
            }
            Check(widgets.HandlePage(Command(i,0),nullptr).has_value(),"enable command handled");
            pump(std::chrono::milliseconds(500));
            auto json=Json::parse(widgets.State(),nullptr,false);
            Check(json.is_object()&&json.contains("items")&&json["items"].size()==5,"native session returns widget state");
            for(size_t j=0;j<ids.size();++j){
                const auto& item=json["items"][j];
                if(j==i&&(!item.value("enabled",false)||!item.value("running",false))){
                    std::cerr<<"Could not enable "<<idsUtf8[j]<<"; native state: "<<item.dump()<<'\n';
                    throw std::runtime_error("desktop widget window failed to start");
                }
                Check(item.value("enabled",false)==(j==i)&&item.value("running",false)==(j==i),"only the explicitly enabled widget runs");
            }
            Check(widgets.Running(),"native window session reports running");
            if(i==3)verifyPreviewLifecycle();
            Check(widgets.HandlePage(Command(i,1),nullptr).has_value(),"disable command handled");
            pump(std::chrono::milliseconds(150));State(widgets);
            std::cout<<"PASS visible native lifecycle: "<<idsUtf8[i]<<'\n';
        }
    }
    {CanvasWidgets widgets(GetModuleHandleW(nullptr),path,{});widgets.Restore();State(widgets);}
}

}
int main(int argc,char** argv){
    if(argc==2&&std::string(argv[1])=="--online-cover-public-smoke"){
        try{OnlineCoverPublicSmoke();return 0;}catch(const std::exception& e){std::cerr<<"FAIL public online smoke: "<<e.what()<<"\\n";return 1;}
    }
    if(argc==4&&std::string(argv[1])=="--mounted-manager-child"){
        int nargs=0;auto args=CommandLineToArgvW(GetCommandLineW(),&nargs);if(!args||nargs!=4){if(args)LocalFree(args);return 31;}
        const fs::path profile(args[2]);const std::wstring name(args[3]);LocalFree(args);
        try{MountedManagerChild(profile,name);Text(profile/L"mounted-manager.result","PASS");return 0;}
        catch(const std::exception& e){if(fs::is_regular_file(profile/L"mounted-manager.fixture"))Text(profile/L"mounted-manager.result",e.what());return 32;}
    }
    try{
        Com com;Temp temp;
        Protocol();std::cout<<"PASS all 35 widget page commands and rejection cases\n";
        Materials(temp.root);std::cout<<"PASS independent disabled defaults, persisted per-widget/global materials\n";
        Features(temp.root); SettingsProtocol(temp.root);ContainerPreview(temp.root);MountedManager(temp.root);std::cout<<"PASS compact folder preview thumbnail, private click expansion, hover retraction and persistence\n";std::cout<<"PASS secondary native settings message protocol, routing and persisted actions\n";std::cout<<"PASS all four native canvases, local Steam fixture artwork, hidden/noninstalled filtering, hover title animation\n";
        if(argc==2&&std::string(argv[1])=="--window-smoke"){WindowSmoke(temp.root);std::cout<<"PASS all five native window lifecycles and persisted disabled state\n";} else std::cout<<"No desktop window, global input, Steam game launch, or installed profile modification.\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
