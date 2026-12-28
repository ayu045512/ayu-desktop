#include "platform/windows/widget_ui/visual_frame_timer.h"
#include "apps/shell/canvas_ring.h"
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include "apps/shell/canvas_folder_location.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/organizer/organizer_icon_client.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include "vendor/nlohmann/json.hpp"
#include <windowsx.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <vector>

namespace lume::shell {
namespace hover_settings=platform::windows::widget_hover;
namespace {
using namespace platform::windows;
namespace fs=std::filesystem;
constexpr int Slots=8;
constexpr float Pi=3.14159265358979323846f, Step=2*Pi/Slots;
constexpr UINT_PTR AnimateTimer=0x7651, IconMessage=0x7652, IconRetryTimer=0x7653;
constexpr UINT RingOpenFolder=9130;
using Json=nlohmann::json;
using Paths=std::array<std::wstring,Slots>;

constexpr int Wrap(long value){const auto rem=value%Slots;return static_cast<int>(rem<0?rem+Slots:rem);}
// Physical marker positions rotate, but each application's ordinal remains
// the settings-list slot number. The nearest top slot is the selected one
// while spinning; a resting hover may inspect another fixed slot.
constexpr int PositionIndex(int slot,long top){return slot<0?0:Wrap(static_cast<long>(slot)-top);}
constexpr int ReadoutIndex(int hovered,long top,bool turning){return turning||hovered<0?Wrap(top):hovered;}
static_assert(ReadoutIndex(-1,5,false)==5&&ReadoutIndex(5,7,false)==5&&
    ReadoutIndex(6,2,true)==2&&ReadoutIndex(-1,-1,false)==7&&PositionIndex(0,7)==1,
    "Ring readout follows stable settings order; marker position remains physical");
float LimitAngle(float angle){while(angle>Pi)angle-=2*Pi;while(angle< -Pi)angle+=2*Pi;return angle;}
float Length(float x,float y){return std::sqrt(x*x+y*y);}
float Clamp(float x,float a,float b){return std::clamp(x,a,b);}
bool LocalPath(const std::wstring& path){
    if(path.size()<4||path.size()>32760||!std::iswalpha(path[0])||path[1]!=L':'||path[2]!=L'\\'||
        path.find(L'\0')!=std::wstring::npos)return false;
    const wchar_t root[]{path[0],L':',L'\\',0};
    const auto drive=GetDriveTypeW(root);
    return drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE;
}
bool ApplicationPath(const std::wstring& path){
    if(!LocalPath(path))return false;
    const auto extension=fs::path(path).extension().wstring();
    if(_wcsicmp(extension.c_str(),L".exe")!=0&&_wcsicmp(extension.c_str(),L".lnk")!=0)return false;
    const auto attrs=GetFileAttributesW(path.c_str());
    return attrs!=INVALID_FILE_ATTRIBUTES&&!(attrs&FILE_ATTRIBUTE_DIRECTORY);
}
bool SamePath(const std::wstring& a,const std::wstring& b){
    return !a.empty()&&!b.empty()&&_wcsicmp(a.c_str(),b.c_str())==0;
}
std::wstring Name(const std::wstring& path){
    if(path.empty())return L"\u6dfb\u52a0\u5e94\u7528";
    return fs::path(path).stem().wstring();
}
std::wstring Number(int slot){return (slot<9?L"0":L"")+std::to_wstring(slot+1);}
std::wstring Known(REFKNOWNFOLDERID id){
    PWSTR value=nullptr;
    if(FAILED(SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&value))||!value)return {};
    std::wstring result(value);CoTaskMemFree(value);return result;
}
Paths Discover(){
    Paths result{};
    std::vector<std::wstring> candidates;
    auto add=[&](const fs::path& file){
        auto path=file.wstring();
        if(ApplicationPath(path)&&std::none_of(candidates.begin(),candidates.end(),
            [&](const auto& other){return SamePath(path,other);})){candidates.push_back(std::move(path));}
    };
    unsigned visited=0;
    auto scan=[&](const std::wstring& root,bool recursive){
        if(!LocalPath(root))return;
        std::vector<fs::path> pending{fs::path(root)};
        while(!pending.empty()&&visited<240&&candidates.size()<32){
            auto directory=std::move(pending.back());pending.pop_back();
            std::error_code error;
            fs::directory_iterator it(directory,fs::directory_options::skip_permission_denied,error),end;
            for(;!error&&it!=end&&visited<240&&candidates.size()<32;it.increment(error)){
                ++visited;
                const auto file=it->path();
                const auto attrs=GetFileAttributesW(file.c_str());
                if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_REPARSE_POINT)))continue;
                if(attrs&FILE_ATTRIBUTE_DIRECTORY){if(recursive&&pending.size()<40)pending.push_back(file);}
                else add(file);
            }
        }
    };
    scan(Known(FOLDERID_Desktop),false);scan(Known(FOLDERID_PublicDesktop),false);
    if(candidates.size()<Slots)scan(Known(FOLDERID_Programs),true);
    if(candidates.size()<Slots)scan(Known(FOLDERID_CommonPrograms),true);
    for(std::size_t i=0;i<std::min(candidates.size(),result.size());++i)result[i]=std::move(candidates[i]);
    return result;
}
std::wstring Pick(HWND owner){
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    const COMDLG_FILTERSPEC filters[]={{L"\u5e94\u7528\u548c\u5feb\u6377\u65b9\u5f0f",L"*.exe;*.lnk"}};
    FILEOPENDIALOGOPTIONS options{};
    if(FAILED(dialog->GetOptions(&options))||
       FAILED(dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS)))return {};
    dialog->SetFileTypes(1,filters);dialog->SetTitle(L"\u9009\u62e9\u672c\u5730\u5e94\u7528");
    if(FAILED(dialog->Show(owner)))return {};
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR value=nullptr;
    if(FAILED(dialog->GetResult(&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value))||!value)return {};
    std::wstring path(value);CoTaskMemFree(value);
    return ApplicationPath(path)?path:std::wstring{};
}
std::wstring Fit(WidgetCanvas& canvas,std::wstring label,float width,float size,bool bold=false){
    if(canvas.MeasureText(label,size,bold)<=width)return label;
    while(!label.empty()&&canvas.MeasureText(label+L"\u2026",size,bold)>width)label.pop_back();
    // Avoid leaving the high half of a surrogate pair at the truncation boundary.
    if(!label.empty()&&label.back()>=0xd800&&label.back()<=0xdbff)label.pop_back();
    return label+L"\u2026";
}
WidgetRect Inset(WidgetRect b,float value){return {b.x+value,b.y+value,b.width-2*value,b.height-2*value};}
bool Contains(WidgetRect r,float x,float y){return x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;}
std::optional<int> SlotIndex(const Json& fields,const char* key){
    if(!fields.is_object())return {};
    const auto found=fields.find(key);if(found==fields.end()||!found->is_number_integer())return {};
    if(found->is_number_unsigned()){
        const auto n=found->get<std::uint64_t>();if(n>=Slots)return {};return static_cast<int>(n);
    }
    const auto n=found->get<std::int64_t>();if(n<0||n>=Slots)return {};return static_cast<int>(n);
}
// Mouse activation is intentionally separate from rotation and hover. Native
// WM_LBUTTONDBLCLK is the second press; neither first release, blank tile, drag,
// wheel nor stale/mismatched click can invoke an application.
struct RingClickGate {
    int first=-1,pressed=-1,armed=-1;
    ULONGLONG firstAt=0;
    bool active=false,second=false;
    constexpr void Begin(UINT message,int icon,ULONGLONG now,UINT maxDelay){
        second=message==WM_LBUTTONDBLCLK;
        armed=second&&icon>=0&&icon==first&&now>=firstAt&&now-firstAt<=maxDelay?icon:-1;
        pressed=icon;first=-1;active=true;
    }
    constexpr int End(int icon,bool moved,ULONGLONG now){
        const bool clean=active&&!moved&&icon>=0&&pressed==icon;
        const int result=clean&&second&&armed==icon?icon:-1;
        first=clean&&!second?icon:-1;firstAt=now;
        active=false;pressed=armed=-1;second=false;return result;
    }
    constexpr void Cancel(){first=pressed=armed=-1;active=false;second=false;}
};
constexpr bool RingClickRegression(){
    RingClickGate gate;
    gate.Begin(WM_LBUTTONDOWN,2,10,500);
    if(gate.End(2,false,20)!=-1)return false; // single
    gate.Begin(WM_LBUTTONDBLCLK,2,30,500);
    if(gate.End(2,false,40)!=2)return false; // exact native double-click
    gate.Begin(WM_LBUTTONDBLCLK,2,50,500);
    if(gate.End(2,false,60)!=-1)return false; // unsolicited second press
    gate.Begin(WM_LBUTTONDOWN,-1,100,500);
    if(gate.End(-1,false,110)!=-1)return false; // center / blank
    gate.Begin(WM_LBUTTONDBLCLK,-1,120,500);
    if(gate.End(-1,false,130)!=-1)return false;
    gate.Begin(WM_LBUTTONDOWN,3,200,500);
    if(gate.End(3,true,210)!=-1)return false; // drag
    gate.Begin(WM_LBUTTONDBLCLK,3,220,500);
    if(gate.End(3,false,230)!=-1)return false;
    gate.Begin(WM_LBUTTONDOWN,3,300,500);gate.End(3,false,310);
    gate.Cancel(); // wheel, hide, capture loss, reorder
    gate.Begin(WM_LBUTTONDBLCLK,3,320,500);
    if(gate.End(3,false,330)!=-1)return false;
    gate.Begin(WM_LBUTTONDOWN,3,400,500);gate.End(3,false,410);
    gate.Begin(WM_LBUTTONDBLCLK,4,420,500);
    if(gate.End(4,false,430)!=-1)return false; // different icon
    gate.Begin(WM_LBUTTONDOWN,3,500,500);gate.End(3,false,510);
    gate.Begin(WM_LBUTTONDBLCLK,3,520,500);
    if(gate.End(3,true,530)!=-1)return false; // dragged second press
    gate.Begin(WM_LBUTTONDOWN,3,600,500);gate.End(3,false,610);
    gate.Begin(WM_LBUTTONDBLCLK,3,1200,500);
    return gate.End(3,false,1210)==-1; // expired
}
static_assert(RingClickRegression(),"Only completed native double-clicks on one icon may launch");
class RingFeature final:public CanvasFeature {
public:
    explicit RingFeature(std::string path):path_(std::move(path)){Load();}
    ~RingFeature() override{Stop();}
    void Draw(WidgetCanvas& canvas,float w,float h)override{
        width_=w;height_=h;
        if(w<=0||h<=0)return;
        const auto d=std::min(w,h);
        const auto fg=theme_.foreground,muted=theme_.secondary;
        const float cx=w*.5f,cy=h*.5f,radius=d*.324f;
        // All eight physical dots remain visible and the top dot stays dark
        // red. Unlike the old relative position counter, the readout is the
        // persistent settings-list ordinal of the current application.
        if(!hover_settings::Get(HoverScope()).item)StaticHover();
        const bool turning=dragging_||std::abs(target_-rotation_)>.003f;
        const int slot=!dragging_?hover_:-1;
        const auto topRotationSlot=std::lround(rotation_);
        const int readout=ReadoutIndex(slot,topRotationSlot,turning);
        const int position=PositionIndex(turning?-1:slot,topRotationSlot);
        for(int i=0;i<Slots;++i){
            const float angle=static_cast<float>(i)*Step-Pi/2;
            const float x=cx+std::cos(angle)*radius*.70f,y=cy+std::sin(angle)*radius*.70f;
            const bool top=i==0,active=i==position;
            // Position one is always the top marker, independent of hover.
            // Keep every marker opaque; the hovered position still grows.
            const float size=std::max(top||active?4.8f:3.6f,d*(top||active?.014f:.009f));
            const std::uint32_t color=top?(theme_.dark?0xa3433cu:0x91382fu):fg;
            canvas.Ellipse({x-size/2,y-size/2,size,size},color,1.f);
        }
        const float numberSize=Clamp(d*.123f,20,64),indexWidth=canvas.MeasureText(Number(readout),numberSize,false);
        const float suffixSize=Clamp(d*.037f,8,18),suffixWidth=canvas.MeasureText(L"/08",suffixSize,false);
        const float allWidth=indexWidth+suffixWidth+4;
        const float numX=cx-allWidth*.5f;
        canvas.Text(Number(readout),{numX,cy-numberSize*.65f,indexWidth+2,numberSize*1.25f},numberSize,fg,.96f,WidgetTextWeight::Light,WidgetTextAlign::Center);
        canvas.Text(L"/08",{numX+indexWidth+4,cy-numberSize*.1f,suffixWidth+2,numberSize*.57f},suffixSize,muted,.90f,false,WidgetTextAlign::Center);
        if(slot>=0){
            const float titleSize=Clamp(d*.042f,9,20),titleWidth=d*.40f;
            const auto name=paths_[readout].empty()?L"\u7a7a\u4f4d":Name(paths_[readout]);
            canvas.Text(Fit(canvas,name,titleWidth,titleSize,true),{cx-titleWidth*.5f,cy+numberSize*.56f,titleWidth,titleSize*1.45f},
                titleSize,fg,.94f,true,WidgetTextAlign::Center);
        }
        for(int i=0;i<Slots;++i)if(i!=hover_)Tile(canvas,i);
        if(hover_>=0)Tile(canvas,hover_);
    }
    bool InteractiveAt(float x,float y)override{
        if(x<=8||y<=8||x>=width_-8||y>=height_-8)return false;
        // Leave the widget's outer gutter and all four corners free for the
        // existing move/resize/snap behavior.
        if(Hit(x,y)>=0)return true;
        const auto d=std::min(width_,height_),r=Length(x-width_*.5f,y-height_*.5f);
        return r<=d*.43f;
    }
    std::optional<LRESULT> Event(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)override{
        if(message==WM_TIMER){
            if(wp==IconMessage){if(visible_&&hwnd==window_)Repaint();return 0;}
            if(wp==IconRetryTimer){if(++iconRetries_>=2||!visible_)KillTimer(hwnd,IconRetryTimer);if(visible_)icons_.RetryMissing();return 0;}
            if(wp==AnimateTimer){const auto frameDone=animationFrames_.FinishFrame();if(timer_)Tick();return 0;}
        }
        if(message==WM_SETTINGCHANGE){theme_=WindowsTheme();Repaint();return {};}
        if(message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL){
            clicks_.Cancel();
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&point);
            const float dpi=static_cast<float>(std::max(96u,GetDpiForWindow(hwnd)));
            const float x=static_cast<float>(point.x)*96.f/dpi,y=static_cast<float>(point.y)*96.f/dpi;
            if(!InteractiveAt(x,y)||dragging_)return {};
            pointerInside_=true;pointerX_=x;pointerY_=y;
            wheel_+=GET_WHEEL_DELTA_WPARAM(wp);
            const int steps=wheel_/WHEEL_DELTA;wheel_%=WHEEL_DELTA;
            if(steps){target_-=static_cast<float>(std::clamp(steps,-8,8));StartTimer();}
            UpdateHover();return 0;
        }
        const float dpi=static_cast<float>(std::max(96u,GetDpiForWindow(hwnd)));
        const float x=static_cast<float>(GET_X_LPARAM(lp))*96.f/dpi,y=static_cast<float>(GET_Y_LPARAM(lp))*96.f/dpi;
        if((message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK)&&InteractiveAt(x,y)){
            dragging_=true;moved_=false;downX_=x;downY_=y;
            pointerInside_=true;pointerX_=x;pointerY_=y;
            clicks_.Begin(message,HitIcon(x,y),GetTickCount64(),GetDoubleClickTime());
            const float r=Length(x-width_*.5f,y-height_*.5f);
            lastAngleValid_=r>std::min(width_,height_)*.12f;lastAngle_=Angle(x,y);
            lastMove_=GetTickCount64();velocity_=0;target_=rotation_;
            SetCapture(hwnd);
            if(GetCapture()!=hwnd){dragging_=false;clicks_.Cancel();return 0;}
            StartTimer();return 0;
        }
        if(message==WM_MOUSEMOVE){
            pointerInside_=true;pointerX_=x;pointerY_=y;
            if(dragging_){
                const auto now=GetTickCount64();
                const bool valid=Length(x-width_*.5f,y-height_*.5f)>std::min(width_,height_)*.12f;
                const auto angle=Angle(x,y);
                if(Length(x-downX_,y-downY_)>5)moved_=true;
                if(moved_){
                    clicks_.Cancel();
                    // Re-anchor after crossing the center to avoid an angle jump.
                    if(valid&&lastAngleValid_){
                        const float change=-LimitAngle(angle-lastAngle_)/Step;
                        rotation_+=change;target_=rotation_;
                        const float ms=static_cast<float>(std::max<ULONGLONG>(1,now-lastMove_));
                        velocity_=Clamp(.57f*velocity_+.43f*change*1000.f/ms,-10.f,10.f);
                    }else velocity_=0;
                    lastMove_=now;Repaint();
                }
                lastAngle_=angle;lastAngleValid_=valid;
                return 0;
            }
            UpdateHover();
            // Let native widget process its own hover and close button.
            return {};
        }
        if(message==WM_MOUSELEAVE){
            pointerInside_=false;
            if(!dragging_)UpdateHover();
            return {};
        }
        if(message==WM_LBUTTONUP&&dragging_){
            const auto clicked=HitIcon(x,y);const bool moved=moved_;
            const int launch=clicks_.End(clicked,moved,GetTickCount64());
            dragging_=false;if(GetCapture()==hwnd)ReleaseCapture();
            pointerInside_=x>=0&&y>=0&&x<width_&&y<height_;pointerX_=x;pointerY_=y;
            if(moved){
                const auto stale=GetTickCount64()-lastMove_>100;
                target_=std::round(rotation_+Clamp(stale?0.f:velocity_*.16f,-2.f,2.f));
            }else target_=std::round(rotation_);
            UpdateHover();StartTimer();
            if(launch>=0)Activate(launch,hwnd);
            return 0;
        }
        if(message==WM_CAPTURECHANGED&&dragging_){
            clicks_.Cancel();dragging_=false;target_=std::round(rotation_);velocity_=0;UpdateHover();StartTimer();return {};
        }
        return {};
    }
    void Running(HWND hwnd,bool on)override{
        if(!on){Stop();return;}
        if(window_&&window_!=hwnd)Stop();
        window_=hwnd;visible_=true;
        theme_=WindowsTheme();
        if(!initialized_){paths_=Discover();initialized_=true;Save(paths_);}
        Icons();Repaint();
    }
    void Visible(bool shown)override{
        visible_=shown;
        if(!window_)return;
        if(!shown){
            animationFrames_.Stop();KillTimer(window_,IconRetryTimer);timer_=false;
            if(dragging_&&GetCapture()==window_)ReleaseCapture();
            dragging_=false;hover_=-1;pointerInside_=false;clicks_.Cancel();levels_.fill(0);velocity_=0;target_=rotation_=std::round(rotation_);
            icons_.Suspend();
        }else{Icons();Repaint();}
    }
    UINT Menu(HWND owner,POINT point)override{
        menuFolder_.clear();
        POINT cp=point;ScreenToClient(owner,&cp);
        const float ratio=96.f/std::max(96u,GetDpiForWindow(owner));
        const auto slot=Hit(cp.x*ratio,cp.y*ratio);
        const bool locked=host_.locked&&host_.locked();
        if(slot>=0&&!paths_[slot].empty())menuFolder_=canvas_location::ProgramFolder(paths_[slot]);
        if(menuFolder_.empty())return LumeWidgetMenu::ShowActions(owner,point,false,false,false,false,false,false,locked);
        return LumeWidgetMenu::ShowItems(owner,point,{
            {L"\u6253\u5f00\u6240\u5728\u6587\u4ef6\u5939",RingOpenFolder},
            {L"",0},{L"\u6253\u5f00\u8bbe\u7f6e",11},
            {locked?L"\u89e3\u9501\u4f4d\u7f6e":L"\u9501\u5b9a\u4f4d\u7f6e",12},{L"\u5173\u95ed\u7ec4\u4ef6",1}
        },true);
    }
    void Command(UINT id)override{
        const auto folder=std::move(menuFolder_);menuFolder_.clear();
        if(id==RingOpenFolder&&!folder.empty())canvas_location::Open(window_,folder,host_.revealFolder);
    }
    void Configure(HWND owner)override{
        (void)owner;if(host_.requestSettings)host_.requestSettings();
    }
    Json Settings()const override{
        Json items=Json::array();
        for(int i=0;i<Slots;++i){
            const auto& path=paths_[i];
            items.push_back({{"index",i},{"name",path.empty()?std::string{}:fs::path(path).stem().u8string()},
                {"path",path.empty()?std::string{}:fs::path(path).u8string()},{"empty",path.empty()}});
        }
        return {{"items",items}};
    }
    bool HandleSetting(const std::string& action,const Json& fields,HWND owner)override{
        if(action=="pick"){
            const auto slot=SlotIndex(fields,"index");if(!slot)return false;
            const auto path=Pick(owner);if(path.empty())return false;
            auto next=paths_;
            for(int i=0;i<Slots;++i)if(i!=*slot&&SamePath(next[i],path))next[i].clear();
            next[*slot]=path;
            return Commit(std::move(next));
        }
        if(action=="remove"){
            const auto slot=SlotIndex(fields,"index");if(!slot)return false;
            auto next=paths_;next[*slot].clear();return Commit(std::move(next));
        }
        if(action=="move"){
            const auto from=SlotIndex(fields,"from"),to=SlotIndex(fields,"to");if(!from||!to)return false;
            if(*from==*to)return true;
            auto next=paths_;
            if(*from<*to)std::rotate(next.begin()+*from,next.begin()+*from+1,next.begin()+*to+1);
            else std::rotate(next.begin()+*to,next.begin()+*from,next.begin()+*from+1);
            return Commit(std::move(next));
        }
        return false;
    }
private:
    uint32_t HoverScope()const{return host_.hoverScope?host_.hoverScope:platform::windows::glass_scope::CanvasRing;}
    float Angle(float x,float y)const{return std::atan2(y-height_*.5f,x-width_*.5f);}
    WidgetRect Bounds(int slot)const{
        const auto d=std::min(width_,height_),r=d*.324f,side=d*.213f;
        const auto angle=(static_cast<float>(slot)-rotation_)*Step-Pi/2;
        const float level=hover_settings::ItemAmount(HoverScope(),levels_[slot]),grow=1.f+.20f*level;
        return {width_*.5f+std::cos(angle)*r-side*grow*.5f,height_*.5f+std::sin(angle)*r-side*grow*.5f-d*.025f*level,side*grow,side*grow};
    }
    int Hit(float x,float y)const{
        if(width_<=0||height_<=0)return -1;
        if(hover_>=0&&Contains(Bounds(hover_),x,y))return hover_;
        for(int i=0;i<Slots;++i)if(Contains(Bounds(i),x,y))return i;
        return -1;
    }
    int HitIcon(float x,float y)const{
        if(width_<=0||height_<=0)return -1;
        const auto slot=Hit(x,y);if(slot<0||paths_[slot].empty())return -1;
        const auto b=Bounds(slot);const float icon=b.width*(.48f+.035f*hover_settings::ItemAmount(HoverScope(),levels_[slot]));
        const WidgetRect rect{b.x+(b.width-icon)*.5f,b.y+b.width*.08f,icon,icon};
        return Contains(rect,x,y)?slot:-1;
    }
    void UpdateHover(){
        const int next=!dragging_&&pointerInside_?Hit(pointerX_,pointerY_):-1;
        if(next!=hover_){hover_=next;StartTimer();}
    }
    void Tile(WidgetCanvas& canvas,int slot){
        auto b=Bounds(slot);
        const float side=b.width,corner=side*.17f,hot=levels_[slot];
        // Only live pointer hover raises a tile; there is no fixed selection.
        const float raised=hot;
        if(raised>0.01f){
            // Layered shadows and highlights articulate a raised glass bevel
            // rather than a flat opaque tile. Alpha rests over live material.
            for(int i=4;i>=1;--i){
                const float spread=static_cast<float>(i)*side*.022f;
                canvas.Rounded({b.x-spread,b.y+side*.035f-spread,b.width+spread*2,b.height+spread*2},
                    corner+spread,0x101d30,.055f*raised);
            }
            canvas.Rounded(b,corner,0xf6fbff,.51f*raised);
            const auto inner=Inset(b,std::max(1.f,side*.025f));
            canvas.Rounded(inner,corner*.85f,theme_.dark?0xaac5d4:0xdbeaf0,.30f*raised);
            canvas.Line(b.x+corner,b.y+1,b.x+b.width-corner,b.y+1,0xffffff,.88f*raised,1.2f);
            canvas.Line(b.x+corner,b.y+b.height-1,b.x+b.width-corner,b.y+b.height-1,0x243948,.35f*raised,1.f);
            const auto outline=selection_outline::Get();
            if(hot>.1f&&outline.mode!=selection_outline::Mode::Off)
                canvas.Outline(Inset(b,1),corner*.88f,outline.colorA,outline.mode==selection_outline::Mode::Solid?outline.colorA:outline.colorB,
                    .42f+.50f*raised,std::max(1.f,side*.018f));
            const float glint=side*.15f,gx=b.x+side*.26f;
            canvas.Line(gx-glint,b.y+1,gx+glint,b.y+1,0xffffff,.35f*raised,1.f);
            canvas.Line(gx-glint*.4f,b.y+1,gx+glint*.4f,b.y+1,0xffffff,.80f*raised,1.6f);
        }
        const float icon=side*(.48f+.035f*hover_settings::ItemAmount(HoverScope(),hot)),iconX=b.x+(side-icon)*.5f,iconY=b.y+side*.08f;
        if(!paths_[slot].empty()){
            if(const auto bitmap=icons_.Find(paths_[slot])){
                canvas.ImageBitmap(bitmap,{iconX,iconY,icon,icon},1,0);
            }else{
                canvas.Rounded({iconX,iconY,icon,icon},icon*.23f,theme_.foreground,.12f);
                canvas.Text(L"\u25a1",{iconX,iconY,icon,icon},icon*.62f,theme_.foreground,.85f,true,WidgetTextAlign::Center);
            }
        }else{
            canvas.Rounded({iconX,iconY,icon,icon},icon*.22f,theme_.foreground,.09f);
            const float mx=iconX+icon*.5f,my=iconY+icon*.5f,len=icon*.21f;
            canvas.Line(mx-len,my,mx+len,my,theme_.foreground,.70f,1.4f);
            canvas.Line(mx,my-len,mx,my+len,theme_.foreground,.70f,1.4f);
        }
        // Small muted slot label in the tile's free corner, separate from
        // the icon/name and fixed even when the wheel rotates.
        const float badgeSize=Clamp(side*.13f,7,12);
        canvas.Text(Number(slot),{b.x+side*.015f,b.y+side*.075f,side*.24f,side*.24f},
            badgeSize,theme_.secondary,.92f,false,WidgetTextAlign::Center);
        const float size=Clamp(side*.155f,8,15);
        const float labelW=side*.96f;
        const auto label=paths_[slot].empty()?L"\u7a7a\u4f4d":Name(paths_[slot]);
        canvas.Text(Fit(canvas,label,labelW,size),{b.x+(side-labelW)/2,b.y+side*.62f,labelW,side*.29f},size,theme_.foreground,.94f,false,WidgetTextAlign::Center);
    }
    void Repaint(){if(host_.repaint)host_.repaint();}
    void StaticHover(){for(int i=0;i<Slots;++i)levels_[i]=i==hover_&&!dragging_?1.f:0.f;}
    void StartTimer(){if(window_&&visible_){
        if(!hover_settings::Get(HoverScope()).item){
            StaticHover();
            if(dragging_||std::abs(target_-rotation_)<=.003f){if(timer_)animationFrames_.Stop();timer_=false;Repaint();return;}
        }
        if(!timer_){lastTick_=VisualAnimationMilliseconds();timer_=animationFrames_.Start(window_,AnimateTimer,16);}Repaint();
    }}
    void Tick(){
        if(!window_||!visible_){if(window_)animationFrames_.Stop();timer_=false;return;}
        const auto now=VisualAnimationMilliseconds();
        const float dt=Clamp(static_cast<float>(now-lastTick_)/1000.f,.001f,.05f);lastTick_=now;
        bool still=false;
        if(!dragging_){
            float diff=target_-rotation_;
            if(std::abs(diff)<.003f)rotation_=target_;
            else{rotation_+=diff*(1.f-std::exp(-14.f*dt));still=true;}
        }
        if(!dragging_)hover_=pointerInside_?Hit(pointerX_,pointerY_):-1;
        for(int i=0;i<Slots;++i){
            const float next=i==hover_&&!dragging_?1.f:0.f,diff=next-levels_[i];
            if(!hover_settings::Get(HoverScope()).item||std::abs(diff)<.015f)levels_[i]=next;
            else{levels_[i]+=diff*(1.f-std::exp(-18.f*dt*hover_settings::Rate(HoverScope())));still=true;}
        }
        Repaint();
        if(!still){
            animationFrames_.Stop();timer_=false;
            // Bound angles after each settled motion; keeps precision over days.
            if(!dragging_)rotation_=target_=static_cast<float>(Wrap(std::lround(rotation_)));
            // Rotation never writes a selected application to disk.
        }
    }
    void Activate(int slot,HWND owner){
        if(slot<0||slot>=Slots||paths_[slot].empty())return;
        if(!ApplicationPath(paths_[slot])||!OpenDesktopApplication(paths_[slot]))
            MessageBoxW(owner,L"\u65e0\u6cd5\u6253\u5f00\u5e94\u7528\uff0c\u8bf7\u68c0\u67e5\u8def\u5f84\u6216\u91cd\u65b0\u6dfb\u52a0\u3002",L"\u963f\u865e\u684c\u9762",MB_OK|MB_ICONWARNING);
    }
    bool Commit(Paths next){
        if(!Save(next))return false;
        paths_=std::move(next);initialized_=true;clicks_.Cancel();hover_=-1;pointerInside_=false;levels_.fill(0);
        Icons();Repaint();if(host_.notify)host_.notify();return true;
    }
    void Icons(){
        if(!window_||!visible_)return;
        std::vector<std::wstring> wanted;
        for(const auto& p:paths_)if(!p.empty()&&ApplicationPath(p))wanted.push_back(p);
        const HWND receiver=window_;
        const auto pixels=OrganizerIconPixelsForDpi(GetDpiForWindow(receiver));
        icons_.SetPaths(wanted,[receiver]{PostMessageW(receiver,WM_TIMER,IconMessage,0);},pixels);
        iconRetries_=0;KillTimer(window_,IconRetryTimer);
        if(!wanted.empty())SetTimer(window_,IconRetryTimer,650,nullptr);
    }
    bool Save(const Paths& paths){
        if(path_.empty())return false;
        try{
            nlohmann::json values=nlohmann::json::array();
            for(const auto& item:paths)values.push_back(item.empty()?std::string{}:fs::path(item).u8string());
            const auto data=nlohmann::json{{"version",1},{"apps",values}}.dump();
            const auto temporary=path_+".tmp";
            if(files_.Write(temporary,data)&&files_.Rename(temporary,path_))return true;
            files_.Remove(temporary);
        }catch(...){return false;}
        return false;
    }
    void Load(){
        if(path_.empty())return;
        // A dedicated .apps preferences file is never the host bounds store.
        path_+=".apps";
        try{
            std::string data;if(!files_.ReadBounded(path_,256*1024,data))return;
            const auto json=nlohmann::json::parse(data,nullptr,false);
            if(!json.is_object()||json.value("version",0)!=1||!json.contains("apps")||!json["apps"].is_array()||json["apps"].size()!=Slots)return;
            Paths next{};
            for(int i=0;i<Slots;++i){
                if(!json["apps"][i].is_string())return;
                const auto value=json["apps"][i].get<std::string>();
                if(value.empty())continue;
                const auto path=fs::u8path(value).wstring();
                if(LocalPath(path)&&(_wcsicmp(fs::path(path).extension().c_str(),L".exe")==0||
                    _wcsicmp(fs::path(path).extension().c_str(),L".lnk")==0))next[i]=path;
            }
            // Legacy selected slot is deliberately ignored; only app paths survive.
            rotation_=target_=0;
            paths_=std::move(next);initialized_=true;
        }catch(...){return;}
    }
    void Stop(){
        if(window_){
            animationFrames_.Stop();KillTimer(window_,IconRetryTimer);timer_=false;
            if(dragging_&&GetCapture()==window_)ReleaseCapture();
        }
        window_=nullptr;visible_=false;dragging_=false;timer_=false;hover_=-1;pointerInside_=false;clicks_.Cancel();levels_.fill(0);
        rotation_=target_=std::round(rotation_);icons_.Stop();
    }
    std::string path_;
    LocalSettingsFileStore files_;
    Paths paths_{};
    OrganizerIconCache icons_{};
    WindowsThemeColors theme_{};
    HWND window_=nullptr;
    float width_=0,height_=0,rotation_=0,target_=0,downX_=0,downY_=0,lastAngle_=0,velocity_=0;
    int hover_=-1,wheel_=0,iconRetries_=0;
    bool initialized_=false,visible_=false,dragging_=false,moved_=false,timer_=false,pointerInside_=false,lastAngleValid_=false;
    float pointerX_=0,pointerY_=0;
    RingClickGate clicks_;
    VisualFrameTimer animationFrames_;
    double lastTick_=0;ULONGLONG lastMove_=0;
    fs::path menuFolder_;
    std::array<float,Slots> levels_{};
};
}
std::unique_ptr<CanvasFeature> MakeRingCanvasFeature(const std::string& path){
    return std::make_unique<RingFeature>(path);
}
}





