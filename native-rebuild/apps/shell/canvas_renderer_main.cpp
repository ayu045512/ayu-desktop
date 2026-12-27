#include "apps/shell/canvas_renderer_channel.h"
#include "apps/shell/canvas_mounted_menu_policy.h"
#include "apps/shell/legacy_visual_renderer.h"
#include "platform/windows/widget_ui/widget_layer_order.h"
#include "apps/shell/canvas_widgets.h"
#include "apps/shell/canvas_feature.h"
#include "apps/shell/canvas_system.h"
#include "apps/shell/glass_settings_session.h"
#include "platform/windows/widget_ui/widget_snap_protocol.h"
#include "platform/windows/edition.h"
#include "vendor/nlohmann/json.hpp"
#include <shellapi.h>
#include <shellscalingapi.h>
#include <filesystem>
#include <deque>
#include <memory>
#include <algorithm>
#include <vector>
#include <limits>
namespace lume::shell::canvas_renderer {
namespace {
using Json=nlohmann::json;
DWORD Pid(HWND w){DWORD value=0;GetWindowThreadProcessId(w,&value);return value;}
bool Class(HWND w,const wchar_t* name){wchar_t c[80]{};return w&&GetClassNameW(w,c,80)&&wcscmp(c,name)==0;}
bool Above(HWND a,HWND b){if(!a||!b)return false;for(HWND w=GetWindow(a,GW_HWNDNEXT);w;w=GetWindow(w,GW_HWNDNEXT))if(w==b)return true;return false;}
std::wstring DeskName(HDESK d){wchar_t n[256]{};DWORD bytes=0;if(d)GetUserObjectInformationW(d,UOI_NAME,n,sizeof n,&bytes);return n;}
bool IsInputDesktop(){
    HDESK input=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    const auto in=DeskName(input);if(input)CloseDesktop(input);
    const auto local=DeskName(GetThreadDesktop(GetCurrentThreadId()));
    return !local.empty()&&local==in;
}
struct Host {
    HWND shell=nullptr,root=nullptr,view=nullptr;DWORD pid=0;Handle process;
    FILETIME created{};RECT bounds{};DPI_AWARENESS_CONTEXT awareness=nullptr;UINT dpi=0;bool test=false;
    void Reset(){process.Reset();shell=root=view=nullptr;pid=0;awareness=nullptr;dpi=0;bounds={};created={};}
    bool Alive()const{
        if(!root||!view||!pid||!process||WaitForSingleObject(process.h,0)!=WAIT_TIMEOUT||
           Pid(root)!=pid||Pid(view)!=pid||GetParent(view)!=root||GetAncestor(root,GA_ROOT)!=root)return false;
        if(test){if(!Class(root,L"AyuCanvasTransportFixtureHost"))return false;}
        else if(!shell||GetShellWindow()!=shell||Pid(shell)!=pid||
            !(Class(root,L"Progman")||Class(root,L"WorkerW"))||
            FindWindowExW(root,nullptr,L"SHELLDLL_DefView",nullptr)!=view)return false;
        RECT r{};FILETIME c{},e{},k{},u{};
        return GetProcessTimes(process.h,&c,&e,&k,&u)&&CompareFileTime(&c,&created)==0&&
            GetWindowRect(root,&r)&&EqualRect(&r,&bounds)&&
            AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(root),awareness)&&GetDpiForWindow(root)==dpi;
    }
    bool Finish(HWND rootWindow,HWND icon,DWORD owner,bool fixture){
        root=rootWindow;view=icon;pid=owner;test=fixture;
        process.Reset(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid));
        FILETIME e{},k{},u{};
        if(!process||!GetProcessTimes(process.h,&created,&e,&k,&u)||!GetWindowRect(root,&bounds)||IsRectEmpty(&bounds)||!IsWindowVisible(root))return false;
        awareness=GetWindowDpiAwarenessContext(root);dpi=GetDpiForWindow(root);
        if(!awareness||dpi==0)return false;
        if(!test){
            RECT virtualDesktop{GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),
                GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN),
                GetSystemMetrics(SM_YVIRTUALSCREEN)+GetSystemMetrics(SM_CYVIRTUALSCREEN)};
            if(!EqualRect(&virtualDesktop,&bounds))return false; // do not move widgets off secondary monitors
            struct Check{UINT dpi;bool same=true;};Check check{dpi};
            EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM arg)->BOOL{
                auto& s=*reinterpret_cast<Check*>(arg);UINT x=0,y=0;
                if(FAILED(GetDpiForMonitor(m,MDT_EFFECTIVE_DPI,&x,&y))||x!=s.dpi||y!=s.dpi)s.same=false;
                return TRUE;
            },reinterpret_cast<LPARAM>(&check));
            if(!check.same)return false;
        }
        if(!SetThreadDpiAwarenessContext(awareness)||!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),awareness))return false;
        return Alive();
    }
    bool Discover(){
        Reset();test=false;if(!IsInputDesktop())return false;
        shell=GetShellWindow();const auto owner=Pid(shell);if(!owner)return false;
        struct Match{DWORD pid;HWND root=nullptr,view=nullptr;unsigned n=0;};Match match{owner};
        EnumWindows([](HWND w,LPARAM arg)->BOOL{
            auto& s=*reinterpret_cast<Match*>(arg);
            if(Pid(w)==s.pid&&IsWindowVisible(w)&&(Class(w,L"Progman")||Class(w,L"WorkerW"))){
                const auto icon=FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr);
                if(icon&&Pid(icon)==s.pid&&GetParent(icon)==w){s.root=w;s.view=icon;++s.n;}
            }return TRUE;
        },reinterpret_cast<LPARAM>(&match));
        return match.n==1&&Finish(match.root,match.view,owner,false);
    }
    bool TestRoot(HWND h,DWORD parent){
        Reset();
        const auto desktop=DeskName(GetThreadDesktop(GetCurrentThreadId()));
        if(IsInputDesktop()||desktop.rfind(L"AyuCanvasTransportFixture-",0)!=0||Pid(h)!=parent||!Class(h,L"AyuCanvasTransportFixtureHost"))return false;
        const auto icon=FindWindowExW(h,nullptr,L"AyuCanvasTransportFixtureIcon",nullptr);
        return icon&&Pid(icon)==parent&&Finish(h,icon,parent,true);
    }
};
bool LocalProfile(const std::string& value){
    if(value.empty()||value.size()>32768)return false;
    const auto p=std::filesystem::u8path(value);const auto w=p.wstring();
    return p.is_absolute()&&w.size()>3&&w[1]==L':'&&w[2]==L'\\'&&
        GetFileAttributesW(p.parent_path().c_str())!=INVALID_FILE_ATTRIBUTES;
}
std::optional<unsigned> Uint(const Json& j,const char* key,unsigned max){
    const auto it=j.find(key);if(it==j.end()||!it->is_number_unsigned())return {};
    const auto n=it->get<unsigned long long>();if(n>max)return {};return static_cast<unsigned>(n);
}
std::string Text(const Json& j,const char* key){const auto it=j.find(key);return it!=j.end()&&it->is_string()?it->get<std::string>():std::string{};}

class Runtime {
public:
    Runtime(Channel& channel,HANDLE command,HANDLE stop,HANDLE parent):channel_(channel),command_(command),stop_(stop),parent_(parent),mirrors_(channel.ownerPid){}
    ~Runtime(){if(widgets_)widgets_->Shutdown();widgets_.reset();if(anchor_)DestroyWindow(anchor_);}
    int Run(){
        const auto initDeadline=GetTickCount64()+8000;ULONGLONG nextHost=0;
        HANDLE handles[]{stop_,parent_,command_};
        while(!fatal_){
            const DWORD wait=MsgWaitForMultipleObjects(3,handles,FALSE,80,QS_ALLINPUT);
            if(wait==WAIT_OBJECT_0||wait==WAIT_OBJECT_0+1)break;
            if(wait==WAIT_FAILED){fatal_=true;break;}
            std::string raw;
            for(int i=0;i<16;++i){
                const auto pop=channel_.commands.Pop(raw);
                if(pop==CommandQueue::PopResult::Empty)break;
                if(pop==CommandQueue::PopResult::Invalid){fatal_=true;break;}
                Dispatch(raw);
                if(fatal_||shutdown_)break;
            }
            if(shutdown_||fatal_)break;
            MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT){shutdown_=true;break;}TranslateMessage(&m);DispatchMessageW(&m);}
            if(!widgets_&&GetTickCount64()>=initDeadline){fatal_=true;break;}
            if(widgets_&&GetTickCount64()>=nextHost){
                nextHost=GetTickCount64()+200;
                if(!host_.Alive()&&!suspended_){
                    widgets_->SuspendMountedWindows();mirrors_.Suspend();suspended_=true;Publish();
                }
                if(suspended_&&!privateFixture_&&host_.Discover()){
                    widgets_->Restore();suspended_=false;Publish();
                }
            }
            // Only the already-authenticated private non-input fixture may
            // defer a mirror turn to exercise a delayed acknowledgement.
            if(!privateFixture_||GetTickCount64()>=mirrorFixturePauseUntil_)
                mirrors_.Tick(host_.Alive()?host_.root:nullptr);
            Flush();
        }
        mirrors_.Stop();if(widgets_){widgets_->Shutdown();widgets_.reset();}
        InterlockedExchange(&channel_.closed,1);return fatal_?5:0;
    }
private:
    void Emit(Json packet){
        if(fatal_)return;
        auto data=packet.dump(-1,' ',false,Json::error_handler_t::replace);
        if(data.size()>1024*1024||pending_.size()>=64){fatal_=true;return;}
        if(pending_.empty()&&channel_.events.Push(data))return;
        pending_.push_back(std::move(data));
    }
    void Flush(){
        while(!pending_.empty()&&channel_.events.Push(pending_.front()))pending_.pop_front();
    }
    void Publish(){
        if(!widgets_)return;
        Json active=nullptr;if(const auto value=widgets_->ActiveSettingsState())active=Utf8(*value);
        Emit(Json{{"type","runtime"},{"state",Utf8(widgets_->State())},{"active",std::move(active)},
            {"scope",widgets_->SelectedGameCoverGlassScope()},{"coverActive",widgets_->GameCoverSettingsActive()},{"running",widgets_->Running()}});
    }
    bool MenuAllowed()const{
        if(!host_.Alive())return false;
        // The private fixture has no input desktop foreground. Exercise the
        // same no-foreground policy without querying the user's real desktop.
        return MountedMenuForegroundAllowed(host_.root,host_.shell,host_.pid,
            privateFixture_?nullptr:GetForegroundWindow());
    }
    bool PlaceMenu(HWND popup){
        if(Pid(popup)!=GetCurrentProcessId()||!MenuAllowed())return false;
        HWND ceiling=nullptr;
        // Only insert directly above the verified desktop host, beneath any
        // ordinary visible application already above it. Never mutate others.
        for(HWND w=GetWindow(host_.root,GW_HWNDPREV);w;w=GetWindow(w,GW_HWNDPREV)){
            if(w==popup||w==anchor_||!IsWindowVisible(w)||IsIconic(w)||MenuCloaked(w)||(GetWindowLongPtrW(w,GWL_EXSTYLE)&WS_EX_TOPMOST))continue;
            ceiling=w;break;
        }
        if(!SetWindowPos(popup,ceiling?ceiling:HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW))return false;
        return Above(popup,host_.root)&&(!ceiling||Above(ceiling,popup))&&!(GetWindowLongPtrW(popup,GWL_EXSTYLE)&WS_EX_TOPMOST);
    }
    bool Init(const Json& message){
        if(widgets_||!LocalProfile(Text(message,"profile")))return false;
        const auto test=message.find("testHost");
        if(test!=message.end()){
            if(!test->is_number_unsigned())return false;
            const auto id=test->get<unsigned long long>();
            if(id>static_cast<unsigned long long>(UINT_PTR(-1)))return false;
            privateFixture_=true;
            if(!host_.TestRoot(reinterpret_cast<HWND>(static_cast<UINT_PTR>(id)),channel_.ownerPid))return false;
        }else if(!host_.Discover())return false;
        const auto appearance=Text(message,"appearance");
        if(!appearance.empty()&&!GlassSettingsSession::ApplyCanvasRendererSnapshot(appearance))return false;
        WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=DefWindowProcW;c.lpszClassName=L"AyuCanvasRendererAnchor";
        if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        anchor_=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,c.lpszClassName,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,c.hInstance,nullptr);
        if(!anchor_)return false;
        auto mount=std::make_shared<CanvasMountPorts>();
        mount->host=[this]{return host_.Alive()?host_.root:nullptr;};
        mount->menuAnchor=[this]{return anchor_;};mount->menuAllowed=[this]{return MenuAllowed();};
        mount->placeMenu=[this](HWND popup){return PlaceMenu(popup);};
        mount->gameWallLockAudit=[this](bool before,bool after){Emit(Json{{"type","gameWallLock"},
            {"scope",platform::windows::glass_scope::CanvasSteam},{"command",12u},{"before",before},{"after",after}});};
        if(privateFixture_)mount->systemFixtureForTest=[](const std::string& path){return MakeSystemCanvasFeatureForTest(path,{true,[]{return false;},[]{},[](const std::string&) {}});};
        platform::windows::widget_layers::trackMounted=true;
        mirrors_.SetOrderProfile(Text(message,"profile"));
        platform::windows::widget_layers::menuAllowed=[this](HWND owner){return host_.Alive()&&mirrors_.CanAdjust(owner);};
        platform::windows::widget_layers::menuApply=[this](HWND owner,UINT command){return host_.Alive()&&mirrors_.Reorder(owner,command);};
        widgets_=std::make_unique<CanvasWidgets>(c.hInstance,Text(message,"profile"),
            [this](const std::wstring& state){Emit(Json{{"type","notify"},{"message",Utf8(state)}});},
            [this](std::string_view key){Emit(Json{{"type","open"},{"key",key},{"scope",widgets_?widgets_->SelectedGameCoverGlassScope():21u}});},mount);
        widgets_->SetGameCoverScopeHandler([this](uint32_t from,uint32_t to){Emit(Json{{"type","copy"},{"from",from},{"to",to}});});
        widgets_->Restore();Publish();
        return true;
    }
    void Dispatch(const std::string& raw){
        try{
            const auto j=Json::parse(raw,nullptr,false);if(!j.is_object()){fatal_=true;return;}
            const auto id=Uint(j,"id",(std::numeric_limits<unsigned>::max)());
            const auto kind=Text(j,"kind");if(!id){fatal_=true;return;}
            Json value=nullptr;bool ok=false;
            if(kind=="init"){
                ok=Init(j);
                if(!ok){Emit(Json{{"type","reply"},{"id",*id},{"ok",false},{"value",nullptr}});Flush();shutdown_=true;return;}
            }else if(!widgets_){fatal_=true;return;}
            else if(kind=="state"){Publish();ok=true;}
            else if(kind=="page"){
                const auto first=static_cast<unsigned>(ui::PageCommand::CanvasRingEnable);const auto code=Uint(j,"command",first+34u);
                if(code&&*code>=first)if(auto reply=widgets_->HandlePage(static_cast<ui::PageCommand>(*code),anchor_)){ok=true;value=Utf8(*reply);}
            }else if(kind=="settings"){
                if(auto reply=widgets_->HandleMessage(Wide(Text(j,"message")),anchor_)){ok=true;value=Utf8(*reply);}
            }else if(kind=="material"){
                if(j.contains("frosted")&&j["frosted"].is_boolean()&&j.contains("acrylic")&&j["acrylic"].is_boolean()&&j.contains("transparent")&&j["transparent"].is_boolean())
                    ok=widgets_->SetAllMaterial(j["frosted"].get<bool>(),j["acrylic"].get<bool>(),j["transparent"].get<bool>());
            }else if(kind=="appearance"){
                ok=GlassSettingsSession::ApplyCanvasRendererSnapshot(Text(j,"snapshot"));
                if(ok)widgets_->RefreshMountedWindows();
            }else if(kind=="mirrorAdd"){
                const auto exact=[&](const char* key)->std::optional<UINT_PTR>{const auto it=j.find(key);if(it==j.end()||!it->is_number_unsigned())return {};
                    const auto n=it->get<unsigned long long>();if(!n||n>static_cast<unsigned long long>(UINT_PTR(-1)))return {};return static_cast<UINT_PTR>(n);};
                const auto owner=exact("owner"),token=exact("token"),mapping=exact("mapping");
                const auto capacity=Uint(j,"capacity",static_cast<unsigned>(MirrorMaxPixels));
                if(owner&&token&&mapping&&capacity)ok=mirrors_.Add(reinterpret_cast<HWND>(*owner),*token,reinterpret_cast<HANDLE>(*mapping),*capacity);
                else if(mapping)CloseHandle(reinterpret_cast<HANDLE>(*mapping));
            }else if(kind=="mirrorPauseFixture"&&privateFixture_){
                const auto ms=Uint(j,"durationMs",5000);
                if(ms){mirrorFixturePauseUntil_=GetTickCount64()+*ms;ok=true;}
            }else if(kind=="layerReorder"){
                const bool hostAlive=host_.Alive();
                if(hostAlive)mirrors_.Tick(host_.root);
                const auto owner=j.find("owner"),token=j.find("token");
                const auto command=Uint(j,"command",UINT_MAX);
                if(hostAlive&&owner!=j.end()&&token!=j.end()&&owner->is_number_unsigned()&&token->is_number_unsigned()&&command&&
                    owner->get<uint64_t>()<=UINT_PTR(-1)&&token->get<uint64_t>()<=UINT_PTR(-1))
                    ok=mirrors_.ReorderLegacy(reinterpret_cast<HWND>(static_cast<UINT_PTR>(owner->get<uint64_t>())),
                        static_cast<UINT_PTR>(token->get<uint64_t>()),*command);
            }else if(kind=="testRebind"&&privateFixture_){
                const auto next=j.find("testHost");
                if(next!=j.end()&&next->is_number_unsigned()&&next->get<unsigned long long>()<=static_cast<unsigned long long>(UINT_PTR(-1))){
                    widgets_->SuspendMountedWindows();mirrors_.Suspend();suspended_=true;
                    if(host_.TestRoot(reinterpret_cast<HWND>(static_cast<UINT_PTR>(next->get<unsigned long long>())),channel_.ownerPid)){
                        widgets_->Restore();suspended_=false;ok=true;
                    }
                }
            }else if(kind=="shutdown"){ok=true;shutdown_=true;}
            Emit(Json{{"type","reply"},{"id",*id},{"ok",ok},{"value",std::move(value)}});
            if(!shutdown_&&kind!="appearance"&&kind!="mirrorAdd")Publish();
            Flush();
        }catch(...){fatal_=true;}
    }
    Channel& channel_;HANDLE command_,stop_,parent_;HWND anchor_=nullptr;Host host_;
    std::unique_ptr<CanvasWidgets> widgets_;std::deque<std::string> pending_;LegacyVisualRenderer mirrors_;
    bool shutdown_=false,fatal_=false,suspended_=false,privateFixture_=false;
    ULONGLONG mirrorFixturePauseUntil_=0;
};
}
int Run(int argc,wchar_t** argv){
    if(argc!=5)return 2;
    Handle mapping(ParseHandle(argv[1])),command(ParseHandle(argv[2])),stop(ParseHandle(argv[3])),parent(ParseHandle(argv[4]));
    if(!mapping||!command||!stop||!parent||GetProcessId(parent.h)==GetCurrentProcessId()||WaitForSingleObject(parent.h,0)!=WAIT_TIMEOUT)return 3;
    for(HANDLE h:{mapping.h,command.h,stop.h,parent.h})SetHandleInformation(h,HANDLE_FLAG_INHERIT,0);
    auto* channel=static_cast<Channel*>(MapViewOfFile(mapping.h,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel)));
    if(!channel)return 3;struct Unmap{Channel* p;~Unmap(){UnmapViewOfFile(p);}} unmap{channel};
    if(channel->magic!=Magic||channel->version!=Version||channel->ownerPid!=GetProcessId(parent.h)||channel->rendererPid!=GetCurrentProcessId())return 4;
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 4;struct Com{~Com(){CoUninitialize();}} com;
    platform::windows::widget_snap::SetPeerProcess(channel->ownerPid);
    edition::Load();Runtime runtime(*channel,command.h,stop.h,parent.h);return runtime.Run();
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    int argc=0;auto* argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 2;
    auto result=lume::shell::canvas_renderer::Run(argc,argv);LocalFree(argv);return result;
}