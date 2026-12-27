#include "apps/shell/canvas_widgets_controller.h"
#include "platform/windows/material/glass_scope.h"
#include "platform/windows/edition.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <map>
#include <filesystem>
#include <algorithm>
namespace lume::shell {
using canvas_renderer::Json;using canvas_renderer::Utf8;using canvas_renderer::Wide;
namespace {
thread_local std::map<UINT_PTR,CanvasWidgetsController*> timers;
constexpr unsigned First=static_cast<unsigned>(ui::PageCommand::CanvasRingEnable);
bool CanvasCommand(ui::PageCommand command){const auto code=static_cast<unsigned>(command);return code>=First&&code<First+35;}
bool AnyRunning(const Json& state){
    if(!state.is_object()||!state.contains("items")||!state["items"].is_array())return false;
    for(const auto& item:state["items"]){
        if(!item.is_object())continue;
        if(item.value("running",false))return true;
        if(auto found=item.find("instances");found!=item.end()&&found->is_array())
            for(const auto& card:*found)if(card.is_object()&&card.value("running",false))return true;
    }return false;
}
}
CanvasWidgetsController::CanvasWidgetsController(HINSTANCE instance,const std::string& path,CanvasWidgets::Notify notify,
 CanvasWidgets::OpenSettings open,bool allowRenderer,std::function<std::string()> appearance,bool allowLegacyVisuals):
 instance_(instance),path_(path),notify_(std::move(notify)),open_(std::move(open)),appearance_(std::move(appearance)),allow_(allowRenderer),allowLegacyVisuals_(allowLegacyVisuals){CreateLocal();}
CanvasWidgetsController::~CanvasWidgetsController(){Shutdown();}
void CanvasWidgetsController::CreateLocal(){
    if(!local_){local_=std::make_unique<CanvasWidgets>(instance_,path_,notify_,open_);local_->SetGameCoverScopeHandler(copyScope_);}
}
bool CanvasWidgetsController::AnyEnabled()const{
    const auto state=Json::parse(State(),nullptr,false);
    if(!state.is_object()||!state.contains("items")||!state["items"].is_array())return false;
    for(const auto& item:state["items"]){
        if(!item.is_object())continue;
        if(item.value("enabled",false))return true;
        if(auto instances=item.find("instances");instances!=item.end()&&instances->is_array())
            for(const auto& entry:*instances)if(entry.is_object()&&entry.value("enabled",false))return true;
    }return false;
}
bool CanvasWidgetsController::TryRenderer(){
    if(remote_)return client_.Alive();
    if(!allow_||denied_||path_.empty()||stopping_||(local_&&local_->Running()))return false;
    wchar_t path[32768]{};const DWORD length=GetModuleFileNameW(nullptr,path,32768);
    if(!length||length>=32768){denied_=true;return false;}
    const auto exe=std::filesystem::path(path).parent_path()/L"AyuCanvasRenderer.exe";
    if(!std::filesystem::is_regular_file(exe)){denied_=true;return false;}
    cachedState_=State();cachedActive_=ActiveSettingsState();scope_=SelectedGameCoverGlassScope();coverActive_=GameCoverSettingsActive();
    if(local_){local_->Shutdown();local_.reset();}
    if(!client_.Start(exe)){client_.Stop();denied_=true;CreateLocal();return false;}
    remote_=true;lastAppearance_=appearance_?appearance_():std::string{};
    const auto reply=client_.Call(Json{{"kind","init"},{"profile",path_},{"appearance",lastAppearance_}},7000,[this](Json value){HandleEvent(std::move(value));});
    if(!reply||!reply->value("ok",false)||!client_.Alive()){
        client_.Stop();remote_=false;denied_=true;CreateLocal();return false;
    }
    StartTimer();if(!timer_){client_.Stop();remote_=false;denied_=true;CreateLocal();return false;}
    if(allowLegacyVisuals_){
        legacyVisuals_=std::make_unique<canvas_renderer::LegacyVisualClient>(client_);
        platform::windows::legacyVisualSink=legacyVisuals_.get();edition::RefreshWindows();
    }
    return true;
}
void CanvasWidgetsController::Restore(){
    if(stopping_)return;
    if(AnyEnabled()&&TryRenderer())return;
    CreateLocal();local_->Restore();
}
void CanvasWidgetsController::EnsureLegacyVisuals(){
    if(!allowLegacyVisuals_||!allow_||remote_||denied_||stopping_)return;
    bool found=false;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND h,LPARAM context)->BOOL{
        if(IsWindowVisible(h)&&canvas_renderer::Role(h)){
            *reinterpret_cast<bool*>(context)=true;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&found));
    if(found)TryRenderer();
}
void CanvasWidgetsController::Shutdown(){
    if(stopping_)return;
    stopping_=true;StopTimer();if(legacyVisuals_){legacyVisuals_->Stop();legacyVisuals_.reset();}
    if(remote_){client_.Stop();remote_=false;}
    if(local_)local_->Shutdown();
}
bool CanvasWidgetsController::Running()const{return remote_?client_.Alive()&&(running_||legacyVisuals_!=nullptr):local_&&local_->Running();}
std::wstring CanvasWidgetsController::State()const{return remote_?cachedState_:local_?local_->State():cachedState_;}
uint32_t CanvasWidgetsController::SelectedGameCoverGlassScope()const{return remote_?scope_:local_?local_->SelectedGameCoverGlassScope():scope_;}
bool CanvasWidgetsController::GameCoverSettingsActive()const{return remote_?coverActive_:local_&&local_->GameCoverSettingsActive();}
std::optional<std::wstring> CanvasWidgetsController::ActiveSettingsState()const{return remote_?cachedActive_:local_?local_->ActiveSettingsState():cachedActive_;}
void CanvasWidgetsController::SetGameCoverScopeHandler(std::function<void(uint32_t,uint32_t)> value){copyScope_=std::move(value);if(local_)local_->SetGameCoverScopeHandler(copyScope_);}
void CanvasWidgetsController::TimerProc(HWND,UINT,UINT_PTR timer,DWORD){const auto at=timers.find(timer);if(at!=timers.end())at->second->Poll();}
void CanvasWidgetsController::StartTimer(){if(!timer_){timer_=SetTimer(nullptr,0,33,TimerProc);if(timer_)timers[timer_]=this;}}
void CanvasWidgetsController::StopTimer(){if(timer_){timers.erase(timer_);KillTimer(nullptr,timer_);timer_=0;}}
void CanvasWidgetsController::Fallback(){
    StopTimer();if(legacyVisuals_){legacyVisuals_->Stop();legacyVisuals_.reset();}client_.Stop();remote_=false;denied_=true;running_=false;pendingAppearance_.clear();
    if(!stopping_){CreateLocal();local_->Restore();if(notify_)notify_(local_->State());}
}
void CanvasWidgetsController::HandleEvent(Json packet){
    try{
        const auto type=packet.value("type",std::string{});
        if(type=="runtime"){
            cachedState_=Wide(packet.value("state",std::string{}));
            const auto active=packet.find("active");
            cachedActive_=active!=packet.end()&&active->is_string()?std::optional<std::wstring>{Wide(active->get<std::string>())}:std::nullopt;
            scope_=packet.value("scope",21u);coverActive_=packet.value("coverActive",false);running_=packet.value("running",false);
        }else if(type=="notify"){
            auto value=Wide(packet.value("message",std::string{}));
            const auto state=Json::parse(value,nullptr,false);
            if(state.is_object()&&state.value("type",std::string{})=="canvas-state"){cachedState_=value;running_=AnyRunning(state);}
            if(!value.empty()&&notify_)notify_(value);
        }else if(type=="open"){
            const auto key=packet.value("key",std::string{});if(key=="canvasGameCover"){coverActive_=true;scope_=packet.value("scope",scope_);}
            if((key=="canvasRing"||key=="canvasSystem"||key=="canvasSteam"||key=="canvasContainer"||key=="canvasGameCover")&&open_)open_(key);
        }else if(type=="copy"){
            const auto from=packet.value("from",0u),to=packet.value("to",0u);
            using namespace platform::windows::glass_scope;
            if((from==0||(KindOf(from)==CanvasGameCover&&SlotOf(from)<InstancesPerKind))&&KindOf(to)==CanvasGameCover&&SlotOf(to)<InstancesPerKind&&copyScope_){
                copyScope_(from,to);SyncAppearance();
            }
        }else if(type=="gameWallLock"){
            // Accept only this bounded, typed event from the private renderer
            // channel; nothing supplied by a game, website or settings page
            // can become a diagnostic message.
            using namespace platform::windows;
            if(remote_&&packet.size()==5&&packet.contains("scope")&&packet["scope"].is_number_unsigned()&&
                packet["scope"]==glass_scope::CanvasSteam&&packet.contains("command")&&packet["command"].is_number_unsigned()&&
                packet["command"]==12u&&packet.contains("before")&&packet["before"].is_boolean()&&
                packet.contains("after")&&packet["after"].is_boolean()&&packet["before"]!=packet["after"]){
                diag::Log("canvasSteam",packet["after"].get<bool>()?"position lock menu command=12 locked=false -> true":
                    "position lock menu command=12 locked=true -> false");
            }
        }else if(type=="reply"){
            const auto value=packet.find("value");if(value!=packet.end()&&value->is_string()&&notify_){auto wide=Wide(value->get<std::string>());if(!wide.empty())notify_(wide);}
        }
    }catch(const std::exception&){}
}
void CanvasWidgetsController::Poll(){
    if(!remote_||stopping_||polling_)return;
    polling_=true;struct Clear{bool& flag;~Clear(){flag=false;}} clear{polling_};
    for(auto& event:client_.Poll())HandleEvent(std::move(event));
    if(!client_.Alive()){Fallback();return;}
    FlushAppearance();if(legacyVisuals_)legacyVisuals_->Poll();
}
void CanvasWidgetsController::SyncAppearance(){
    if(!remote_||!appearance_)return;
    const auto snapshot=appearance_();
    if(snapshot==lastAppearance_){pendingAppearance_.clear();return;}
    pendingAppearance_=snapshot;FlushAppearance();
}
void CanvasWidgetsController::FlushAppearance(){
    if(!remote_||pendingAppearance_.empty()||!client_.Alive())return;
    if(client_.Send(Json{{"kind","appearance"},{"snapshot",pendingAppearance_}})){lastAppearance_=std::move(pendingAppearance_);pendingAppearance_.clear();}
}
std::wstring CanvasWidgetsController::TimeoutState(ui::PageCommand command)const{
    const auto code=static_cast<unsigned>(command);auto state=Json::parse(State(),nullptr,false);
    if(CanvasCommand(command)&&state.is_object()&&state.contains("items")&&state["items"].is_array()){
        const auto index=(code-First)/7;if(index<state["items"].size())state["items"][index]["error"]="renderer-busy";
        return Wide(state.dump());
    }return State();
}
std::optional<std::wstring> CanvasWidgetsController::HandlePage(ui::PageCommand command,HWND owner){
    if(!CanvasCommand(command))return {};
    const auto code=static_cast<unsigned>(command);
    if(!remote_&&(code-First)%7==0)TryRenderer();
    if(!remote_){CreateLocal();return local_->HandlePage(command,owner);}
    if(!client_.Alive()){Fallback();return local_->HandlePage(command,owner);}
    const auto reply=client_.Call(Json{{"kind","page"},{"command",code}},2500,[this](Json packet){HandleEvent(std::move(packet));});
    if(reply&&reply->value("ok",false)&&(*reply)["value"].is_string()){
        cachedState_=Wide((*reply)["value"].get<std::string>());return cachedState_;
    }
    return TimeoutState(command);
}
std::optional<std::wstring> CanvasWidgetsController::HandleMessage(std::wstring_view raw,HWND owner){
    if(raw.empty()||raw.size()>16384)return {};
    const auto parsed=Json::parse(raw.begin(),raw.end(),nullptr,false);
    if(!parsed.is_object()||parsed.size()!=5||!parsed.contains("scope")||!parsed["scope"].is_string()||parsed["scope"]!="canvas-settings"||
       !parsed.contains("version")||!parsed["version"].is_number_integer()||parsed["version"]!=1||
       !parsed.contains("id")||!parsed["id"].is_string()||!parsed.contains("action")||!parsed["action"].is_string()||
       !parsed.contains("fields")||!parsed["fields"].is_object())return {};
    const auto action=parsed["action"].get<std::string>(),id=parsed["id"].get<std::string>();
    if(id!="canvasRing"&&id!="canvasSystem"&&id!="canvasSteam"&&id!="canvasContainer"&&id!="canvasGameCover")return {};
    if(!remote_&&id=="canvasGameCover"&&(action=="createInstance"||(action=="setInstanceEnabled"&&parsed["fields"].contains("enabled")&&parsed["fields"]["enabled"].is_boolean()&&parsed["fields"]["enabled"].get<bool>())))TryRenderer();
    if(!remote_){CreateLocal();return local_->HandleMessage(raw,owner);}
    if(!client_.Alive()){Fallback();return local_->HandleMessage(raw,owner);}
    // User-driven file dialogs may live much longer than a command timeout.
    // Return a handled sentinel while the real picker result arrives via Poll.
    const bool picker=action=="pick"||action=="chooseFolder"||action=="addItem"||action=="addFile"||action=="addFolder"||action=="pickCover"||action=="pickProgram";
    if(picker){
        AllowSetForegroundWindow(client_.Pid());
        if(client_.Send(Json{{"kind","settings"},{"message",Utf8(raw)}}))return std::wstring{};
        return cachedActive_.value_or(std::wstring{});
    }
    const auto reply=client_.Call(Json{{"kind","settings"},{"message",Utf8(raw)}},2500,[this](Json packet){HandleEvent(std::move(packet));});
    if(reply&&reply->value("ok",false)&&(*reply)["value"].is_string()){
        auto result=Wide((*reply)["value"].get<std::string>());cachedActive_=result;return result;
    }
    return std::wstring{};
}
bool CanvasWidgetsController::SetAllMaterial(bool frosted,bool acrylic,bool transparent){
    if(!remote_){CreateLocal();return local_->SetAllMaterial(frosted,acrylic,transparent);}
    if(!client_.Alive()){Fallback();return local_->SetAllMaterial(frosted,acrylic,transparent);}
    const auto reply=client_.Call(Json{{"kind","material"},{"frosted",frosted},{"acrylic",acrylic},{"transparent",transparent}},3500,[this](Json packet){HandleEvent(std::move(packet));});
    return reply&&reply->value("ok",false);
}
}