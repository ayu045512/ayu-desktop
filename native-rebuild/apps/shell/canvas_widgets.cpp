#include "apps/shell/canvas_widgets.h"
#include "apps/shell/canvas_feature.h"
#include "apps/shell/canvas_ring.h"
#include "apps/shell/canvas_system.h"
#include "apps/shell/canvas_steam.h"
#include "apps/shell/canvas_container.h"
#include "core/widget/widget_preferences_store.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "platform/windows/widget_ui/native_widget_window.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/material/glass_scope.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "platform/windows/widget_ui/preview_dismiss_watch.h"
#include "vendor/nlohmann/json.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <utility>
#include <vector>

namespace lume::shell {
namespace {
using namespace platform::windows;
using ui::PageCommand;
struct Spec {
    const char* id; const wchar_t* title; uint32_t scope; widget::Limits limits;
    std::unique_ptr<CanvasFeature>(*make)(const std::string&);
};
const std::array<Spec,4> specs{{
    {"canvasRing",L"\u73af\u5f62\u5e94\u7528\u9009\u62e9\u5668",17,{340,340,240,240,1000,1000},MakeRingCanvasFeature},
    {"canvasSystem",L"\u7cfb\u7edf\u5feb\u6377\u7ec4\u4ef6",18,{420,152,140,120,1400,700},MakeSystemCanvasFeature},
    {"canvasSteam",L"\u6e38\u620f\u5899",19,{688,434,300,220,1600,1100},MakeSteamCanvasFeature},
    {"canvasContainer",L"\u7075\u52a8\u6536\u7eb3\u76d2",20,{400,280,120,112,1200,1000},MakeContainerCanvasFeature}
}};
const Spec coverSpec{"canvasGameCover",L"\u6e38\u620f\u5c55\u793a\u5361",glass_scope::CanvasGameCover,{320,380,140,160,1600,1100},MakeGameCoverCanvasFeature};
constexpr size_t CoverSlots=glass_scope::InstancesPerKind;
std::string CoverPath(const std::string& path,size_t slot){
    if(path.empty())return {};
    const auto name=slot?"canvasGameCover.instance-"+std::to_string(slot)+".json":"canvasGameCover.json";
    return (std::filesystem::u8path(path).parent_path()/std::filesystem::u8path(name)).u8string();
}
std::string PathFor(const std::string& path,const Spec& spec){
    if(path.empty())return {};
    return (std::filesystem::u8path(path).parent_path()/std::filesystem::u8path(std::string(spec.id)+".json")).u8string();
}
std::wstring Wide(const std::string& str){
    const int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,str.data(),static_cast<int>(str.size()),nullptr,0);
    if(count<=0)return {};
    std::wstring result(static_cast<size_t>(count),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,str.data(),static_cast<int>(str.size()),result.data(),count);
    return result;
}
class Item {
public:
    Item(HINSTANCE instance,const Spec& spec,std::string path,std::function<void()> changed,std::function<void()> open,std::function<void()> create={},std::shared_ptr<const CanvasMountPorts> mount={},CanvasWidgets::CoverFixture coverFixture={}):
      spec_(spec),path_(std::move(path)),store_(files_,spec_.limits),prefs_(store_.Load(path_).value),
      feature_(coverFixture?coverFixture(path_):mount&&spec_.scope==glass_scope::CanvasSystem&&mount->systemFixtureForTest?mount->systemFixtureForTest(path_):spec_.make(path_)),changed_(std::move(changed)),open_(std::move(open)),create_(std::move(create)),
      mount_(std::move(mount)),window_(instance,spec_.title,spec_.limits,Ports()){
        feature_->SetHost({[this]{if(window_.Handle())window_.Paint();},
            [this]{if(open_)open_();},
            [this]{Changed();},
            [this](int w,int h){auto next=prefs_;next.width=w;next.height=h;return Apply(widget::Clamped(next,spec_.limits));},
            [this]{return prefs_.locked;},
            [this](int w,int h,bool expanded){return PreviewResize(w,h,expanded);},
            [this](float w,float h){return widget_corner::PanelRadius(spec_.scope,w,h);},
            mount_?mount_->revealFolderForTest:std::function<void(const std::wstring&)>{},spec_.scope});
    }
    ~Item(){Shutdown();}
    Item(const Item&)=delete;
    void Restore(){if(!path_.empty()&&prefs_.enabled&&!Runtime(prefs_)){error_="runtime";Stop();}}
    void Shutdown(){if(stopped_)return;stopped_=true;Stop();}
    bool Running()const{return window_.Handle()!=nullptr;}
    void SuspendMounted(){if(mount_&&!stopped_){previewWatch_.Stop();previewOpen_=false;feature_->SuspendHost(window_.Handle());window_.Stop();}}
    void RefreshMounted(){if(mount_&&!stopped_&&Running()){SendMessageW(window_.Handle(),WM_SETTINGCHANGE,0,0);window_.Paint();}}
    bool Enabled()const{return prefs_.enabled;}
    const widget::Preferences& Prefs()const{return prefs_;}
    bool SetMaterial(bool frosted,bool acrylic,bool transparent){
        auto next=prefs_;next.frosted=frosted;next.acrylic=acrylic;next.transparent=transparent;next.solid=false;
        return Apply(next);
    }
    bool SetEnabled(bool enabled){auto next=prefs_;next.enabled=enabled;return Apply(next);}
    bool NewCover(const widget::Preferences& prior){
        auto next=prefs_;
        next.frosted=prior.frosted;next.acrylic=prior.acrylic;next.transparent=prior.transparent;next.solid=false;
        if(prior.placed){next.x=std::clamp(prior.x+32,-32768,32767);next.y=std::clamp(prior.y+32,-32768,32767);next.placed=true;}
        next.enabled=true;return Apply(next);
    }
    bool CoverSize(bool landscape){
        auto next=prefs_;next.width=landscape?520:320;next.height=landscape?300:380;
        return Apply(widget::Clamped(next,spec_.limits));
    }
    void Configure(HWND owner){if(!stopped_&&!path_.empty())feature_->Configure(owner?owner:window_.Handle());}
    const char* Id()const{return spec_.id;}
    nlohmann::json SettingsState(bool ok=true)const{
        return {{"version",1},{"type","canvas-settings-state"},{"id",spec_.id},{"ok",ok},
            {"settings",feature_->Settings()},{"geometry",{{"x",prefs_.x},{"y",prefs_.y},{"width",prefs_.width},{"height",prefs_.height}}},
            {"limits",{{"minWidth",spec_.limits.minWidth},{"maxWidth",spec_.limits.maxWidth},{"minHeight",spec_.limits.minHeight},{"maxHeight",spec_.limits.maxHeight}}}};
    }
    bool HandleSetting(const std::string& action,const nlohmann::json& fields,HWND owner){
        if(stopped_||path_.empty()||!fields.is_object())return false;
        if(action=="snapshot")return fields.empty();
        if(action=="geometry"){
            if(fields.size()!=4)return false;
            auto next=prefs_;
            const auto read=[&](const char* key,int low,int high,int& value){
                const auto it=fields.find(key);if(it==fields.end()||!it->is_number_integer())return false;
                if(it->is_number_unsigned()){
                    const auto n=it->get<unsigned long long>();if(high<0||n>static_cast<unsigned long long>(high)||(low>0&&n<static_cast<unsigned long long>(low)))return false;
                    value=static_cast<int>(n);return true;
                }
                const auto n=it->get<long long>();if(n<low||n>high)return false;value=static_cast<int>(n);return true;};
            if(!read("x",-32768,32767,next.x)||!read("y",-32768,32767,next.y)||
               !read("width",spec_.limits.minWidth,spec_.limits.maxWidth,next.width)||
               !read("height",spec_.limits.minHeight,spec_.limits.maxHeight,next.height))return false;
            next.placed=true;return Apply(next);
        }
        return feature_->HandleSetting(action,fields,owner?owner:window_.Handle());
    }
    nlohmann::json State()const{
        return {{"id",spec_.id},{"enabled",prefs_.enabled},{"running",Running()},
            {"material",prefs_.transparent?"none":prefs_.frosted?"frosted-glass":prefs_.acrylic?"acrylic":"liquid-glass"},
            {"width",prefs_.width},{"height",prefs_.height},{"error",error_}};
    }
private:
    WidgetWindowPorts Ports(){
        WidgetWindowPorts p;
        p.glassScope=spec_.scope;
        p.keepShowDesktopIntent=true;
        p.passiveMouse=true;if(mount_){p.desktopChildParent=mount_->host;p.monitorInfo=mount_->monitorInfoForTest;}
        // System and game wall default to zero whole-plate amplitude; an
        // explicit per-component setting can enable their whole animation.
        p.wholeCardHover=true;
        // The Steam wall is a group of individual posters, not one material pane.
        if(spec_.scope==glass_scope::CanvasSteam){p.glass=false;p.hoverPane=false;}
        // A loaded game poster is an opaque image; the material backend must not create an independent input surface over it.
        if(glass_scope::KindOf(spec_.scope)==glass_scope::CanvasGameCover)p.hoverPane=false;
        p.draw=[this](WidgetCanvas& c,float w,float h){width_=w;height_=h;feature_->Draw(c,w,h);};
        p.action=[this](WidgetAction action,const widget::Preferences& bounds){Action(action,bounds);};
        p.update=[this]{if(window_.Handle())window_.Paint();};
        p.event=[this](HWND hwnd,UINT msg,WPARAM w,LPARAM l)->std::optional<LRESULT>{
            if(msg==CanvasPreviewDismissMessage()&&(!previewOpen_||(w&&!previewWatch_.Accept(w))))return 0;
            return feature_->Event(hwnd,msg,w,l);
        };
        p.interactiveAt=[this](float x,float y){return x>=8&&y>=8&&x<width_-8&&y<height_-8&&feature_->InteractiveAt(x,y);};
        p.dragBodyAt=[this](float x,float y){return x>=8&&y>=8&&x<width_-8&&y<height_-8&&feature_->DragBodyAt(x,y);};
        if(spec_.scope==glass_scope::CanvasSteam||glass_scope::KindOf(spec_.scope)==glass_scope::CanvasGameCover){
            p.resizeEdgesAt=[this](float x,float y){return feature_->ResizeEdgesAt(x,y);};
            p.resizeGuideBounds=[this]{return feature_->ResizeGuideBounds();};
        }
        p.contentVisibilityChanged=[this](bool visible){
            if(!visible)previewWatch_.Stop();
            feature_->Visible(visible);
            if(visible&&previewOpen_&&window_.Handle())previewWatch_.Start(window_.Handle());
        };
        // Common settings goes to the manager's secondary page. Material
        // controls live there, not in the desktop context menu.
        p.showCloseButton=false;
        p.selectionOutline=glass_scope::KindOf(spec_.scope)!=glass_scope::CanvasGameCover&&spec_.scope!=glass_scope::CanvasSteam;
        if(glass_scope::KindOf(spec_.scope)==glass_scope::CanvasGameCover)p.materialBottomInset=[](float,float){return 28u;};
        p.menu=[this](HWND hwnd,POINT point,const widget::Preferences& prefs){
            const auto show=[&]{
                if(spec_.scope==glass_scope::CanvasSystem||spec_.scope==glass_scope::CanvasSteam||spec_.scope==glass_scope::CanvasRing||spec_.scope==glass_scope::CanvasContainer||glass_scope::KindOf(spec_.scope)==glass_scope::CanvasGameCover)return feature_->Menu(hwnd,point);
                return LumeWidgetMenu::ShowActions(hwnd,point,false,false,false,false,
                    prefs.frosted,false,prefs.locked,false,0,false,create_?L"\u65b0\u5efa\u6e38\u620f\u5c55\u793a\u5361":nullptr);
            };
            if(!mount_)return show();
            if(!mount_->menuAnchor||!mount_->menuAllowed||!mount_->placeMenu||!mount_->host)return 0u;
            const auto verify=[&]{const auto host=mount_->host();return host&&IsWindow(hwnd)&&GetParent(hwnd)==host&&mount_->menuAllowed();};
            return LumeWidgetMenu::RunMountedMenu(hwnd,mount_->menuAnchor(),verify,mount_->placeMenu,show);
        };
        p.command=[this](UINT command,const widget::Preferences&){feature_->Command(command);};
        return p;
    }
    void Changed(){if(!stopped_&&changed_)changed_();}
    bool PreviewResize(int w,int h,bool expand){
        if(stopped_||applying_||!prefs_.enabled||!Running())return false;
        // While open a folder-preview animation may submit several transient
        // sizes. A close of an already-closed preview is the only no-op.
        if(!expand&&!previewOpen_)return true;
        auto next=prefs_;
        if(expand){next.width=w;next.height=h;next=widget::Clamped(next,spec_.limits);}
        applying_=true;
        // Set flag first so callbacks from Configure can never persist expanded size.
        const bool old=previewOpen_;
        previewOpen_=expand;
        const bool ok=window_.Configure(next);
        if(!ok){previewOpen_=old;window_.Configure(prefs_);previewOpen_=false;}
        applying_=false;
        if(ok&&previewOpen_&&window_.ContentVisible())previewWatch_.Start(window_.Handle());
        else if(!previewOpen_)previewWatch_.Stop();
        return ok;
    }
    void Stop(){previewWatch_.Stop();previewOpen_=false;auto hwnd=window_.Handle();if(hwnd||mount_)feature_->Running(hwnd,false);window_.Stop();}
    bool Runtime(const widget::Preferences& next){
        auto surface=next;
        // Preserve persisted material choice; never render a whole-wall background.
        if(spec_.scope==glass_scope::CanvasSteam){surface.transparent=true;surface.frosted=false;surface.acrylic=false;surface.solid=false;}
        if(!next.enabled){Stop();return window_.Configure(surface);}
        const bool wasRunning=Running();
        if(!window_.Configure(surface)||!window_.Start())return false;
        if(!wasRunning)feature_->Running(window_.Handle(),true);
        return true;
    }
    bool Apply(widget::Preferences next){
        if(stopped_||applying_||path_.empty())return false;
        if(previewOpen_){PreviewResize(0,0,false);previewOpen_=false;} // Normal Apply repairs geometry even if a temporary restore fails.
        applying_=true;const auto previous=prefs_;
        if(!Runtime(next)){Runtime(previous);error_="runtime";applying_=false;Changed();return false;}
        if(next.enabled){const auto bounds=widget::Clamped(window_.PreferredBounds(),spec_.limits);
            next.x=bounds.x;next.y=bounds.y;next.placed=bounds.placed;next.width=bounds.width;next.height=bounds.height;}
        if(!store_.Save(path_,next)){Runtime(previous);error_="save";applying_=false;Changed();return false;}
        prefs_=next;error_.clear();applying_=false;Changed();return true;
    }
    void Action(WidgetAction action,const widget::Preferences& bounds){
        if(stopped_||applying_)return;
        auto next=prefs_;
        if(action==WidgetAction::Bounds&&previewOpen_){PreviewResize(0,0,false);return;}
        switch(action){
            case WidgetAction::Settings:if(previewOpen_)PreviewResize(0,0,false);Configure(window_.Handle());return;
            case WidgetAction::Close:next.enabled=false;break;
            case WidgetAction::Bounds:next.x=bounds.x;next.y=bounds.y;next.placed=true;next.width=bounds.width;next.height=bounds.height;break;
            case WidgetAction::Lock:next.locked=!next.locked;break;
            case WidgetAction::Liquid:next.frosted=false;next.acrylic=false;next.transparent=false;break;
            case WidgetAction::Frosted:next.frosted=true;next.acrylic=false;next.transparent=false;break;
            case WidgetAction::Acrylic:next.frosted=false;next.acrylic=true;next.transparent=false;break;
            case WidgetAction::Transparent:next.frosted=false;next.acrylic=false;next.transparent=true;break;
            case WidgetAction::Reset:next=widget::Defaults(spec_.limits);next.enabled=prefs_.enabled;break;
            case WidgetAction::Refresh:if(Running())window_.Paint();return;
            case WidgetAction::Create:if(create_)create_();return;
            default:return;
        }
        const bool before=prefs_.locked;
        if(Apply(widget::Clamped(next,spec_.limits))&&action==WidgetAction::Lock&&
            spec_.scope==glass_scope::CanvasSteam&&before!=next.locked){
            // Only successful explicit menu toggles are audited. The renderer
            // forwards fixed booleans to the shell's existing rotating log.
            try{
                if(mount_&&mount_->gameWallLockAudit)mount_->gameWallLockAudit(before,next.locked);
                else diag::Log("canvasSteam",next.locked?"position lock menu command=12 locked=false -> true":
                    "position lock menu command=12 locked=true -> false");
            }catch(...){}
        }
    }
    Spec spec_;std::string path_;LocalSettingsFileStore files_;widget::PreferencesStore store_;
    widget::Preferences prefs_;std::unique_ptr<CanvasFeature> feature_;std::function<void()> changed_,open_,create_;
    std::shared_ptr<const CanvasMountPorts> mount_;NativeWidgetWindow window_;
    PreviewDismissWatch previewWatch_;
    bool applying_=false,stopped_=false,previewOpen_=false;float width_=0,height_=0;std::string error_;
};
}
struct CanvasWidgets::Impl {
    std::array<std::unique_ptr<Item>,4> items;
    std::array<std::unique_ptr<Item>,CoverSlots> covers;
    std::unique_ptr<Item> emptyCover; // Read-only placeholder for the zero-card state, never persisted or mounted.
    HINSTANCE instance;
    std::string path;
    Notify notify;
    OpenSettings open;std::shared_ptr<const CanvasMountPorts> mount;
    CoverFixture coverFixture;
    std::function<void(uint32_t,uint32_t)> copyCoverScope;
    std::optional<size_t> active;
    size_t selectedCover=0;
    bool batching=false;
    Impl(HINSTANCE handle,const std::string& source,Notify n,OpenSettings settings,std::shared_ptr<const CanvasMountPorts> desktopMount,CoverFixture coverTest):
      instance(handle),path(source),notify(std::move(n)),open(std::move(settings)),mount(std::move(desktopMount)),coverFixture(std::move(coverTest)){
        for(size_t i=0;i<items.size();i++)
            items[i]=std::make_unique<Item>(instance,specs[i],PathFor(path,specs[i]),[this,i]{
                if(batching||!notify)return;
                notify(State());
                if(active&&*active==i&&items[i])notify(Wide(items[i]->SettingsState().dump(-1,' ',false,nlohmann::json::error_handler_t::replace)));
            },[this,i]{
                active=i;
                if(open)open(specs[i].id);
                if(notify&&items[i])notify(Wide(items[i]->SettingsState().dump(-1,' ',false,nlohmann::json::error_handler_t::replace)));
            },std::function<void()>{},mount);
        emptyCover=std::make_unique<Item>(instance,coverSpec,std::string{},std::function<void()>{},std::function<void()>{});
        if(!DeletedCover(0))EnsureCover(0);
        for(size_t slot=1;slot<covers.size();++slot){
            const auto file=CoverPath(path,slot);std::error_code ec;
            if(!file.empty()&&!DeletedCover(slot)){
                const bool primary=std::filesystem::is_regular_file(std::filesystem::u8path(file),ec);ec.clear();
                const bool backup=std::filesystem::is_regular_file(std::filesystem::u8path(file+".bak"),ec);ec.clear();
                if(primary||backup)EnsureCover(slot);
            }
        }
        SelectRemaining();
    }
    bool HasCover()const{return selectedCover<covers.size()&&static_cast<bool>(covers[selectedCover]);}
    Item& Cover(){return HasCover()?*covers[selectedCover]:*emptyCover;}
    const Item& Cover()const{return HasCover()?*covers[selectedCover]:*emptyCover;}
    bool DeletedCover(size_t slot)const{
        const auto file=CoverPath(path,slot);if(file.empty())return false;
        LocalSettingsFileStore files;
        return files.Exists(file+".deleted");
    }
    // Only these application's own slot preference/metadata files are ever
    // removed. Never inspect a game path or artwork reference for deletion.
    bool CleanCoverFiles(size_t slot)const{
        const auto file=CoverPath(path,slot);if(file.empty())return false;
        LocalSettingsFileStore files;bool ok=true;
        for(const char* suffix:{"",".bak",".tmp",".bak.tmp",".gamecover",".gamecover.tmp"})
            if(!files.Remove(file+suffix))ok=false;
        return ok;
    }
    bool MarkDeleted(size_t slot)const{
        const auto file=CoverPath(path,slot);if(file.empty())return false;
        LocalSettingsFileStore files;const auto pending=file+".deleted.tmp";
        if(files.Write(pending,"deleted\n")&&files.Rename(pending,file+".deleted"))return true;
        files.Remove(pending);return false;
    }
    void SelectRemaining(){
        selectedCover=0;
        for(size_t slot=0;slot<covers.size();++slot)if(covers[slot]){selectedCover=slot;break;}
        for(size_t slot=0;slot<covers.size();++slot)if(covers[slot]&&covers[slot]->Enabled()){selectedCover=slot;break;}
    }
    bool DeleteCover(size_t slot,HWND owner){
        if(path.empty()||slot>=covers.size()||!covers[slot]||!MarkDeleted(slot))return false;
        // The tombstone commits deletion before destroying a window or
        // touching metadata. Even if a file is temporarily locked, it cannot
        // resurrect a removed card on restart.
        batching=true;
        covers[slot]->HandleSetting("closeOnlineCover",nlohmann::json::object(),owner);
        covers[slot]->Shutdown();covers[slot].reset();
        CleanCoverFiles(slot);
        if(selectedCover==slot)SelectRemaining();
        if(copyCoverScope)copyCoverScope(0,glass_scope::ForInstance(coverSpec.scope,static_cast<uint32_t>(slot)));
        batching=false;
        if(notify)notify(State());return true;
    }
    uint32_t CoverGlassScope()const{return HasCover()?glass_scope::ForInstance(glass_scope::CanvasGameCover,static_cast<uint32_t>(selectedCover)):glass_scope::None;}
    void EnsureCover(size_t slot){
        if(covers[slot])return;
        auto spec=coverSpec;spec.scope=glass_scope::ForInstance(coverSpec.scope,static_cast<uint32_t>(slot));
        covers[slot]=std::make_unique<Item>(instance,spec,CoverPath(path,slot),[this,slot]{
            if(batching||!notify||!covers[slot])return;
            notify(State());
            if(active&&*active==items.size()&&selectedCover==slot)notify(CoverDetail());
        },[this,slot]{
            selectedCover=slot;active=items.size();
            if(open)open(coverSpec.id);
            if(notify){notify(State());notify(CoverDetail());}
        },[this,slot]{
            selectedCover=slot;active=items.size();
            if(CreateCover()){
                if(open)open(coverSpec.id);
                if(notify){notify(State());notify(CoverDetail());}
            }
        },mount,coverFixture);
    }
    nlohmann::json CoverInstances()const{
        auto values=nlohmann::json::array();
        for(size_t slot=0;slot<covers.size();++slot)if(covers[slot]){
            auto item=covers[slot]->State();item.erase("id");item["slot"]=slot;values.push_back(std::move(item));
        }
        return values;
    }
    nlohmann::json CoverSummary()const{
        auto item=Cover().State();item["instance"]=selectedCover;item["instances"]=CoverInstances();return item;
    }
    std::wstring CoverDetail(bool ok=true)const{
        auto detail=Cover().SettingsState(ok);detail["instance"]=selectedCover;detail["instances"]=CoverInstances();
        return Wide(detail.dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
    }
    std::wstring State()const{
        auto values=nlohmann::json::array();
        for(const auto& item:items)if(item)values.push_back(item->State());
        values.push_back(CoverSummary());
        return Wide(nlohmann::json{{"version",1},{"type","canvas-state"},{"items",values}}.dump());
    }
    bool CreateCover(){
        if(path.empty())return false;
        size_t slot=covers.size();
        const auto prior=Cover().Prefs();
        const bool hasPrior=HasCover();
        const auto previous=selectedCover;const uint32_t fromScope=hasPrior?CoverGlassScope():0u;
        // Preserve legacy first-card activation when no additional card
        // exists. Empty and removed slots are allocated before closed cards.
        if(covers[0]&&!covers[0]->Enabled()&&std::none_of(covers.begin()+1,covers.end(),[](const auto& item){return static_cast<bool>(item);}))slot=0;
        if(slot==covers.size())for(size_t i=0;i<covers.size();++i)if(!covers[i]){slot=i;break;}
        if(slot==covers.size())for(size_t i=0;i<covers.size();++i)if(!covers[i]->Enabled()){slot=i;break;}
        if(slot==covers.size())return false;
        const bool fresh=!covers[slot],deleted=fresh&&DeletedCover(slot);
        // Do not load old metadata from a deleted slot. Until the tombstone
        // is removed, a failed creation or interrupted process remains deleted.
        if(deleted&&!CleanCoverFiles(slot))return false;
        EnsureCover(slot);
        selectedCover=slot;batching=true;
        const bool configured=fresh?Cover().NewCover(prior):Cover().SetEnabled(true);
        LocalSettingsFileStore files;
        const bool ok=configured&&(!deleted||files.Remove(CoverPath(path,slot)+".deleted"));
        if(!ok){
            if(fresh){Cover().Shutdown();covers[slot].reset();CleanCoverFiles(slot);}
            selectedCover=previous;
            if(!HasCover())SelectRemaining();
        }else if(fresh&&copyCoverScope)copyCoverScope(fromScope,CoverGlassScope());
        batching=false;
        if(notify)notify(State());
        return ok;
    }
    bool CoverSetting(const std::string& action,const nlohmann::json& fields,HWND owner){
        active=items.size();
        if(action=="createInstance"){if(!fields.empty())return false;Cover().HandleSetting("closeOnlineCover",nlohmann::json::object(),owner);return CreateCover();}
        if(action=="deleteInstance"){
            const auto it=fields.find("slot");
            if(fields.size()!=1||it==fields.end()||!it->is_number_integer())return false;
            const auto slot=it->get<long long>();
            return slot>=0&&slot<static_cast<long long>(covers.size())&&DeleteCover(static_cast<size_t>(slot),owner);
        }
        if(action=="snapshot")return fields.empty();
        if(!HasCover())return false;
        if(action=="selectInstance"){
            const auto it=fields.find("slot");
            if(fields.size()!=1||it==fields.end()||!it->is_number_integer())return false;
            const auto slot=it->get<long long>();
            if(slot<0||slot>=static_cast<long long>(covers.size())||!covers[static_cast<size_t>(slot)])return false;
            if(selectedCover!=static_cast<size_t>(slot))Cover().HandleSetting("closeOnlineCover",nlohmann::json::object(),owner);
            selectedCover=static_cast<size_t>(slot);if(notify)notify(State());return true;
        }
        if(action=="setInstanceEnabled"){
            const auto it=fields.find("enabled");
            if(fields.size()!=1||it==fields.end()||!it->is_boolean())return false;
            const bool enabled=it->get<bool>();if(!enabled)Cover().HandleSetting("closeOnlineCover",nlohmann::json::object(),owner);
            return Cover().SetEnabled(enabled);
        }
        if(action=="setCoverSize"){
            const auto it=fields.find("orientation");
            if(fields.size()!=1||it==fields.end()||!it->is_string())return false;
            if(*it=="portrait")return Cover().CoverSize(false);
            if(*it=="landscape")return Cover().CoverSize(true);
            return false;
        }
        return Cover().HandleSetting(action,fields,owner);
    }
};
CanvasWidgets::CanvasWidgets(HINSTANCE instance,const std::string& path,Notify notify,OpenSettings settings,std::shared_ptr<const CanvasMountPorts> mount,CoverFixture coverFixture):
    impl_(std::make_unique<Impl>(instance,path,std::move(notify),std::move(settings),std::move(mount),std::move(coverFixture))){}
CanvasWidgets::~CanvasWidgets()=default;
void CanvasWidgets::SuspendMountedWindows(){for(auto& item:impl_->items)item->SuspendMounted();for(auto& item:impl_->covers)if(item)item->SuspendMounted();}
void CanvasWidgets::RefreshMountedWindows(){for(auto& item:impl_->items)item->RefreshMounted();for(auto& item:impl_->covers)if(item)item->RefreshMounted();}
void CanvasWidgets::Restore(){for(auto& item:impl_->items)item->Restore();for(auto& item:impl_->covers)if(item)item->Restore();}
void CanvasWidgets::Shutdown(){for(auto& item:impl_->items)item->Shutdown();for(auto& item:impl_->covers)if(item)item->Shutdown();}
bool CanvasWidgets::Running()const{for(const auto& item:impl_->items)if(item->Running())return true;for(const auto& item:impl_->covers)if(item&&item->Running())return true;return false;}
std::wstring CanvasWidgets::State()const{return impl_->State();}
uint32_t CanvasWidgets::SelectedGameCoverGlassScope()const{return impl_->CoverGlassScope();}
bool CanvasWidgets::GameCoverSettingsActive()const{return impl_->active&&*impl_->active==impl_->items.size();}
void CanvasWidgets::SetGameCoverScopeHandler(std::function<void(uint32_t,uint32_t)> handler){impl_->copyCoverScope=std::move(handler);}
std::optional<std::wstring> CanvasWidgets::ActiveSettingsState()const{
    if(!impl_->active)return {};
    if(GameCoverSettingsActive())return impl_->CoverDetail();
    return Wide(impl_->items[*impl_->active]->SettingsState().dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
}
std::optional<std::wstring> CanvasWidgets::HandleMessage(std::wstring_view raw,HWND owner){
    if(raw.size()>16384||raw.empty())return {};
    const auto message=nlohmann::json::parse(raw.begin(),raw.end(),nullptr,false);
    if(!message.is_object()||message.size()!=5||!message.contains("version")||!message["version"].is_number_integer()||
       message["version"]!=1||!message.contains("scope")||message["scope"]!="canvas-settings"||
       !message.contains("id")||!message["id"].is_string()||!message.contains("action")||!message["action"].is_string()||
       !message.contains("fields")||!message["fields"].is_object())return {};
    const auto id=message["id"].get<std::string>(),action=message["action"].get<std::string>();
    if(action.size()>32)return {};
    if(id==coverSpec.id)return impl_->CoverDetail(impl_->CoverSetting(action,message["fields"],owner));
    for(size_t i=0;i<impl_->items.size();i++)if(id==specs[i].id){
        impl_->active=i;
        const bool ok=impl_->items[i]->HandleSetting(action,message["fields"],owner);
        return Wide(impl_->items[i]->SettingsState(ok).dump(-1,' ',false,nlohmann::json::error_handler_t::replace));
    }
    return {};
}
bool CanvasWidgets::SetAllMaterial(bool frosted,bool acrylic,bool transparent){
    impl_->batching=true;
    std::vector<std::pair<Item*,widget::Preferences>> changed;
    bool success=true;
    const auto apply=[&](auto& collection){
        for(auto& item:collection)if(item&&success){
            auto previous=item->Prefs();
            if(item->SetMaterial(frosted,acrylic,transparent))changed.emplace_back(item.get(),previous);
            else success=false;
        }
    };
    apply(impl_->items);apply(impl_->covers);
    if(!success)for(const auto& entry:changed)entry.first->SetMaterial(entry.second.frosted,entry.second.acrylic,entry.second.transparent);
    impl_->batching=false;if(impl_->notify)impl_->notify(State());return success;
}
std::optional<std::wstring> CanvasWidgets::HandlePage(PageCommand command,HWND owner){
    const auto code=static_cast<int>(command)-static_cast<int>(PageCommand::CanvasRingEnable);
    if(code<0||code>=35)return {};
    const size_t type=static_cast<size_t>(code/7);
    const bool cover=type==impl_->items.size();
    if(cover&&!impl_->HasCover()){
        if(code%7==0)impl_->CreateCover();
        else if(code%7==2){impl_->active=impl_->items.size();if(impl_->open)impl_->open(coverSpec.id);}
        return State();
    }
    auto& item=cover?impl_->Cover():*impl_->items[type];
    switch(code%7){
      case 0:item.SetEnabled(true);break;
      case 1:item.SetEnabled(false);break;
      case 2:item.Configure(owner);break;
      case 3:item.SetMaterial(false,false,false);break;
      case 4:item.SetMaterial(true,false,false);break;
      case 5:item.SetMaterial(false,true,false);break;
      case 6:item.SetMaterial(false,false,true);break;
    }
    return State();
}
}

