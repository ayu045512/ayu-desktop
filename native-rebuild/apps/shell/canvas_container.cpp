#include "platform/windows/widget_ui/visual_frame_timer.h"
#include "apps/shell/canvas_container.h"
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include "apps/shell/canvas_folder_location.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/organizer/organizer_icon_client.h"
#include "vendor/nlohmann/json.hpp"
#include <shobjidl.h>
#include <wincodec.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <vector>

namespace lume::shell {
namespace hover_settings=platform::windows::widget_hover;
namespace {
using namespace platform::windows;
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using Json=nlohmann::json;
constexpr UINT_PTR Tick=0x73b1, MotionTick=0x73b2, MigrationTick=0x73b3, PreviewLeaveTick=0x73b4, PreviewSizeTick=0x73b5;
constexpr int CompactWidth=160,CompactHeight=120;
constexpr size_t ThumbnailLimit=48;
constexpr int Limit=256;
constexpr UINT SettingsId=31001,ContainerOpenFolder=9132;
UINT PreviewDismissMessage(){static const UINT message=RegisterWindowMessageW(L"Lume.CanvasPreviewDismiss.v1");return message;}
constexpr float Padding=12.f, BodyTop=12.f;
constexpr int PreviewRow=82,LandscapeCell=120,IconCell=86;
constexpr ULONGLONG PreviewDuration=180;
constexpr UINT PreviewFrameMs=30;
enum class SizePhase { Idle, Opening, Closing };
struct PreviewSize { int width=160,height=120,columns=1,cellWidth=LandscapeCell; };
PreviewSize SnugSize(size_t count,bool header,bool landscape,int availableWidth,int availableHeight){
    const int maximumWidth=std::clamp(availableWidth,120,1200),maximumHeight=std::clamp(availableHeight,112,1000);
    const int top=header?30:12,cellWidth=landscape?LandscapeCell:IconCell;
    const int maxCols=std::clamp((maximumWidth-24)/cellWidth,1,5),maxRows=std::clamp((maximumHeight-top-12)/PreviewRow,1,4);
    const int n=static_cast<int>(std::clamp<size_t>(count,1,Limit));
    // Prefer a short, balanced grid. Small groups never get a mostly-empty
    // oversized flyout; a large group gains a bounded scrollable viewport.
    int cols=n<=3?n:n==4?2:n<=6?3:n<=8?4:n==9?3:n<=16?4:5;
    cols=std::clamp(cols,1,maxCols);
    if(n>cols*maxRows)cols=std::clamp((n+maxRows-1)/maxRows,cols,maxCols);
    const int rows=std::clamp((n+cols-1)/cols,1,maxRows);
    return {std::clamp(cols*cellWidth+24,std::min(160,maximumWidth),maximumWidth),
            std::clamp(top+rows*PreviewRow+12,std::min(120,maximumHeight),maximumHeight),cols,cellWidth};
}
std::wstring Wide(const std::string& s) {
    if(s.empty()||s.size()>131072)return {};
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0);
    if(!n)return {};
    std::wstring result(static_cast<size_t>(n),L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),result.data(),n);
    return result;
}
std::string Utf8(const std::wstring& s) {
    if(s.empty())return {};
    const int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
    if(!n)return {};
    std::string result(static_cast<size_t>(n),'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),result.data(),n,nullptr,nullptr);
    return result;
}
bool Same(const std::wstring& a,const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool Contains(const std::vector<std::wstring>& p,const std::wstring& item) {
    return std::any_of(p.begin(),p.end(),[&](const auto& x){return Same(x,item);});
}
// Only native filesystem paths on a local volume; never accept arbitrary
// web-supplied URIs or commands as launchable targets.
bool LocalPath(const std::wstring& p) {
    if(p.size()<3||p.size()>32760||p.find(L'\0')!=std::wstring::npos||
       p[1]!=L':'||(p[2]!=L'\\'&&p[2]!=L'/'))return false;
    if(!((p[0]>=L'a'&&p[0]<=L'z')||(p[0]>=L'A'&&p[0]<=L'Z')))return false;
    const wchar_t root[]{p[0],L':',L'\\',0};
    const auto drive=GetDriveTypeW(root);
    return drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE||drive==DRIVE_CDROM;
}
std::wstring Title(const std::wstring& p){
    try {
        fs::path path(p);auto name=path.filename();
        if(name.empty())return p;
        if(Same(name.extension().wstring(),L".lnk")||Same(name.extension().wstring(),L".url")||Same(name.extension().wstring(),L".exe"))return name.stem().wstring();
        return name.wstring();
    }catch(...){return p;}
}
std::wstring CleanName(std::wstring name){
    if(name.size()>64||std::any_of(name.begin(),name.end(),[](wchar_t c){return c<32;}))return {};
    const auto start=std::find_if_not(name.begin(),name.end(),[](wchar_t c){return std::iswspace(c)!=0;});
    const auto finish=std::find_if_not(name.rbegin(),name.rend(),[](wchar_t c){return std::iswspace(c)!=0;}).base();
    return start<finish?std::wstring(start,finish):std::wstring{};
}
struct Stored {
    std::wstring name=L"\u7075\u52a8\u6536\u7eb3\u76d2", folder;
    std::vector<std::wstring> extra, order, hidden;
    bool list=false,preview=false;
    // Compatibility only: the old minimized window is expanded on first
    // startup and no collapse action is exposed in this version.
    bool legacyCollapsed=false;
    int expandedWidth=400,expandedHeight=280;
};
Stored Load(const std::string& path,LocalSettingsFileStore& files){
    Stored s;std::string value;
    if(path.empty()||!files.ReadBounded(path,1024*1024,value))return s;
    const auto j=Json::parse(value,nullptr,false);if(!j.is_object())return s;
    const auto string=[&](const char* key){const auto i=j.find(key);return i!=j.end()&&i->is_string()?Wide(i->get<std::string>()):std::wstring{};};
    auto title=CleanName(string("name"));if(!title.empty())s.name=std::move(title);
    auto f=string("folder");if(LocalPath(f))s.folder=std::move(f);
    const auto readList=[&](const char* key,std::vector<std::wstring>& out){
        const auto i=j.find(key);if(i==j.end()||!i->is_array())return;
        for(const auto& entry:*i){if(out.size()>=Limit)break;if(!entry.is_string())continue;auto p=Wide(entry.get<std::string>());
            if(LocalPath(p)&&!Contains(out,p))out.push_back(std::move(p));}
    };
    readList("extra",s.extra);readList("order",s.order);readList("hidden",s.hidden);
    const auto flag=[&](const char* key,bool& out){auto i=j.find(key);if(i!=j.end()&&i->is_boolean())out=i->get<bool>();};
    const auto size=[&](const char* key,int low,int high,int& out){auto i=j.find(key);if(i!=j.end()&&i->is_number_integer()&&*i>=low&&*i<=high)out=i->get<int>();};
    flag("list",s.list);flag("collapsed",s.legacyCollapsed);size("width",120,1200,s.expandedWidth);size("height",112,1000,s.expandedHeight);
    const auto layout=string("layout");if(layout==L"preview"){s.preview=true;s.list=false;}else if(layout==L"grid"||layout==L"list")s.list=layout==L"list";
    return s;
}
bool Save(const std::string& path,LocalSettingsFileStore& files,const Stored& s){
    if(path.empty())return true;
    auto encode=[](const std::vector<std::wstring>& in){auto a=Json::array();for(const auto& item:in)a.push_back(Utf8(item));return a;};
    const Json j{{"version",1},{"name",Utf8(s.name)},{"folder",Utf8(s.folder)},{"extra",encode(s.extra)},
        {"order",encode(s.order)},{"hidden",encode(s.hidden)},{"list",s.list},{"layout",s.preview?"preview":s.list?"list":"grid"},{"collapsed",s.legacyCollapsed},
        {"width",s.expandedWidth},{"height",s.expandedHeight}};
    const auto temp=path+".tmp";
    if(files.Write(temp,j.dump())&&files.Rename(temp,path))return true;
    files.Remove(temp);return false;
}
std::optional<std::wstring> Pick(HWND owner,bool folder){
    ComPtr<IFileOpenDialog> d;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&d))))return {};
    DWORD options=0;d->GetOptions(&options);
    d->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|(folder?FOS_PICKFOLDERS:FOS_FILEMUSTEXIST));
    d->SetTitle(folder?L"\u9009\u62e9\u672c\u5730\u6587\u4ef6\u5939":L"\u6dfb\u52a0\u672c\u5730\u9879\u76ee");
    if(FAILED(d->Show(owner)))return {};
    ComPtr<IShellItem> result;PWSTR text=nullptr;
    if(FAILED(d->GetResult(&result))||FAILED(result->GetDisplayName(SIGDN_FILESYSPATH,&text))||!text)return {};
    std::wstring value(text);CoTaskMemFree(text);
    if(!LocalPath(value))return {};
    return value;
}
bool ImageExtension(const std::wstring& path){
    try{const auto ext=fs::path(path).extension().wstring();
        for(const auto* value:{L".png",L".jpg",L".jpeg",L".bmp",L".gif",L".tif",L".tiff",L".webp",L".heic"})
            if(Same(ext,value))return true;
    }catch(...){}return false;
}
// Worker-side read-only image decoding. Walk the local path before opening
// it, so a reparse directory cannot send the decoder onto another volume.
bool ThumbnailFile(const std::wstring& path){
    if(!LocalPath(path)||!ImageExtension(path))return false;
    try{
        const fs::path source(path);auto current=source.root_path();
        for(const auto& part:source.relative_path()){
            if(part==L"."||part==L".."||part.empty())return false;
            current/=part;const auto attrs=GetFileAttributesW(current.c_str());
            if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        }
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if(!GetFileAttributesExW(source.c_str(),GetFileExInfoStandard,&data)||
           (data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||data.nFileSizeHigh||data.nFileSizeLow>32u*1024u*1024u)return false;
        return data.nFileSizeLow>0;
    }catch(...){return false;}
}
std::shared_ptr<const WidgetBitmap> Thumbnail(const std::wstring& path,const std::atomic_bool& cancelled,unsigned pixelSize){
    if(cancelled||!ThumbnailFile(path)||!pixelSize||pixelSize>256)return {};
    struct Apartment{
        HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
    } apartment;
    if(FAILED(apartment.result)&&apartment.result!=RPC_E_CHANGED_MODE)return {};
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapClipper> clip;ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> convert;
    UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))||
       FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||!w||!h||w>8192||h>8192||
       static_cast<uint64_t>(w)*h>32ull*1024ull*1024ull||cancelled)return {};
    // Landscape art is a display-only cover crop (16:9). Portraits retain
    // their aspect instead of losing most of the original composition.
    IWICBitmapSource* source=frame.Get();
    if(w>=h){
        const UINT cw=std::min(w,std::max<UINT>(1,h*16/9)),ch=std::min(h,std::max<UINT>(1,w*9/16));
        WICRect cut{static_cast<INT>((w-cw)/2),static_cast<INT>((h-ch)/2),static_cast<INT>(cw),static_cast<INT>(ch)};
        if(FAILED(factory->CreateBitmapClipper(&clip))||FAILED(clip->Initialize(frame.Get(),&cut)))return {};
        source=clip.Get();w=cw;h=ch;
    }
    const auto longest=std::max(w,h);const auto edge=std::min<UINT>(longest,pixelSize);
    const UINT tw=std::max<UINT>(1,w*edge/longest),th=std::max<UINT>(1,h*edge/longest);
    if(FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(source,tw,th,WICBitmapInterpolationModeFant))||
       FAILED(factory->CreateFormatConverter(&convert))||
       FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))||cancelled)return {};
    auto bitmap=std::make_shared<WidgetBitmap>();bitmap->width=tw;bitmap->height=th;bitmap->pixels.resize(static_cast<size_t>(tw)*th);
    if(FAILED(convert->CopyPixels(nullptr,tw*4,tw*th*4,reinterpret_cast<BYTE*>(bitmap->pixels.data())))||cancelled)return {};
    return bitmap;
}
bool Hit(WidgetRect r,float x,float y){return x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;}
struct Tile {size_t index;WidgetRect rect;};
class Container final:public CanvasFeature {
public:
    explicit Container(std::string path):path_(path.empty()?path:path+".container"),stored_(Load(path_,files_)),icons_({},true,Limit),thumbnails_(Thumbnail,true,ThumbnailLimit,false,12u*1024u*1024u){Refresh(true,false);}
    ~Container()override{thumbnails_.Stop();icons_.Stop();}
    void Draw(WidgetCanvas& c,float w,float h)override{
        if(!hover_settings::Get(HoverScope()).item)StaticHover();
        width_=w;height_=h;tiles_.clear();
        if(stored_.preview){
            // Geometry/material edits may have asked the host to close the
            // transient popup. A restored compact size must never render the
            // expanded contents or leave a phantom expanded interaction.
            if(previewExpanded_&&!transitioning_&&popupWidth_>0&&popupHeight_>0&&
               (std::abs(w-popupWidth_)>5.f||std::abs(h-popupHeight_)>5.f)){
                previewExpanded_=false;pendingClose_=true;StopSizeMotion();selected_=-1;pressed_=-1;hovered_=-1;scroll_=0;levels_.fill(0);
                if(hwnd_)SetTimer(hwnd_,PreviewLeaveTick,50,nullptr);
            }
            if(!previewExpanded_){DrawCompact(c,w,h);return;}
        }
        if(items_.empty()){
            c.Text(L"\u8fd8\u6ca1\u6709\u9879\u76ee",{12,std::max(16.f,h*.5f-23),std::max(0.f,w-24),28},15,0xffffff,.9f,true,WidgetTextAlign::Center);
            c.Text(L"\u53f3\u952e\u8bbe\u7f6e\u6dfb\u52a0\u672c\u5730\u9879\u76ee",{12,std::max(44.f,h*.5f+5),std::max(0.f,w-24),22},11,0xffffff,.75f,false,WidgetTextAlign::Center);
            maxScroll_=0;return;
        }
        const bool animatedPreview=stored_.preview&&sizePhase_!=SizePhase::Idle;
        const float layoutW=animatedPreview?static_cast<float>(previewPlan_.width):w;
        const float tileSize=stored_.preview?static_cast<float>(previewPlan_.cellWidth):78.f;
        const float bodyTop=stored_.preview&&!stored_.folder.empty()?30.f:BodyTop;
        if(bodyTop>BodyTop){FolderGlyph(c,{Padding,9,15,12});c.Text(Title(stored_.folder),{Padding+20,5,std::max(0.f,w-2*Padding-20),21},12,0xffffff,.95f,true);}
        const int cols=stored_.list?1:animatedPreview?previewPlan_.columns:std::clamp(static_cast<int>((w-2*Padding+(stored_.preview?1.f:0.f))/tileSize),1,stored_.preview?5:16);
        const float step=stored_.preview?static_cast<float>(PreviewRow):stored_.list?50.f:tileSize,cell=(layoutW-2*Padding)/cols;
        const int rows=static_cast<int>((items_.size()+cols-1)/cols);
        const int visibleRows=std::max(1,static_cast<int>((h-bodyTop-12+(stored_.preview?1.f:0.f))/step));
        maxScroll_=std::max(0,rows-visibleRows);scroll_=std::clamp(scroll_,0,maxScroll_);
        if(!c.PushClip({8,8,std::max(0.f,w-16),std::max(0.f,h-16)}))return;
        for(int row=scroll_;row<std::min(rows,scroll_+visibleRows+(stored_.preview?0:1));++row)for(int col=0;col<cols;++col){
            const auto index=static_cast<size_t>(row*cols+col);if(index>=items_.size())break;
            const float gap=stored_.preview?2.f:3.f;
            const WidgetRect rect{Padding+col*cell+gap,bodyTop+(row-scroll_)*step+gap,std::max(0.f,cell-2*gap),step-2*gap};
            tiles_.push_back({index,rect});
        }
        // Draw lifted glass last, so the tile's bevel and shadow remain above
        // neighboring tiles while their geometry/interaction stays stationary.
        for(const auto& tile:tiles_)if(static_cast<int>(tile.index)!=hovered_&&static_cast<int>(tile.index)!=pressed_)DrawTile(c,tile);
        for(const auto& tile:tiles_)if(static_cast<int>(tile.index)==hovered_||static_cast<int>(tile.index)==pressed_)DrawTile(c,tile);
        c.PopClip();
        if(maxScroll_>0){const float span=std::max(0.f,h-bodyTop-14.f);
            const float barHeight=std::max(12.f,span*visibleRows/std::max(visibleRows,rows));
            const float y=bodyTop+static_cast<float>(scroll_)/maxScroll_*std::max(0.f,span-barHeight);
            c.Rounded({w-7,y,3,barHeight},1.5f,0xffffff,.55f);}
    }
    bool InteractiveAt(float x,float y)override{
        // Outer edges remain available to the native move/resize/snap logic.
        if(x<=8||y<=8||x>=width_-8||y>=height_-8)return false;
        return stored_.preview&&(!previewExpanded_||sizePhase_!=SizePhase::Idle)?true:TileAt(x,y)>=0;
    }
    bool DragBodyAt(float x,float y)override{return stored_.preview&&!previewExpanded_&&sizePhase_==SizePhase::Idle&&InteractiveAt(x,y);}
    void Running(HWND hwnd,bool on)override{
        if(!on){StopTimers();thumbnails_.Suspend();icons_.Suspend();hwnd_=nullptr;ResetPreview();levels_.fill(0);hovered_=-1;pressed_=-1;return;}
        hwnd_=hwnd;
        if(hwnd_&&!stored_.preview&&stored_.legacyCollapsed&&!migrationAttempted_)SetTimer(hwnd_,MigrationTick,50,nullptr);
        if(hwnd_&&visible_){SetTimer(hwnd_,Tick,1200,nullptr);Refresh(true,false);}
    }
    void Visible(bool visible)override{
        visible_=visible;if(!hwnd_)return;
        if(visible){if(pendingClose_)SetTimer(hwnd_,PreviewLeaveTick,50,nullptr);SetTimer(hwnd_,Tick,1200,nullptr);Refresh(true,false);}
        else{if(previewExpanded_){previewExpanded_=false;pendingClose_=true;StopSizeMotion();SetTimer(hwnd_,PreviewLeaveTick,50,nullptr);}
            KillTimer(hwnd_,Tick);hoverFrames_.Stop();hoverTick_=0;thumbnails_.Suspend();thumbWanted_.clear();icons_.Suspend();levels_.fill(0);hovered_=-1;pressed_=-1;selected_=-1;dragged_=false;compactPressed_=false;compactHover_=false;compactLevel_=0;}
    }
    std::optional<LRESULT> Event(HWND hwnd,UINT m,WPARAM w,LPARAM l)override{
        if(m==WM_TIMER&&w==MigrationTick){KillTimer(hwnd,MigrationTick);Migrate();return 0;}
        if(m==WM_TIMER&&w==PreviewSizeTick){const auto frameDone=sizeFrames_.FinishFrame();if(sizeFrames_.Active())StepSizeMotion();return 0;}
        if(m==PreviewDismissMessage()&&m!=0){
            if(previewExpanded_){if(transitioning_){pendingDismiss_=true;if(hwnd_)SetTimer(hwnd_,PreviewLeaveTick,50,nullptr);}else BeginCloseMotion();}
            return 0;
        }
        if(m==WM_TIMER&&w==PreviewLeaveTick){
            if(transitioning_)return 0;
            KillTimer(hwnd,PreviewLeaveTick);
            if(pendingClose_){pendingDismiss_=false;ClosePreview();return 0;}
            if(pendingDismiss_){pendingDismiss_=false;BeginCloseMotion();}
            return 0;
        }
        if(m==WM_TIMER&&w==Tick){if(visible_){Refresh(false,true);if(iconsChanged_.exchange(false))Paint();}return 0;}
        if(m==WM_TIMER&&w==MotionTick){
            const auto frameDone=hoverFrames_.FinishFrame();if(!hoverFrames_.Active()||!visible_)return 0;
            if(!hover_settings::Get(HoverScope()).item){hoverFrames_.Stop();hoverTick_=0;StaticHover();Paint();return 0;}
            const auto now=VisualAnimationMilliseconds();const auto elapsed=std::clamp(hoverTick_?now-hoverTick_:16.,.5,50.);
            hoverTick_=now;const float mix=1.f-std::pow(.70f,static_cast<float>(elapsed)/16.f*hover_settings::Rate(HoverScope()));
            bool animate=false;
            const float compactTarget=stored_.preview&&!previewExpanded_&&compactHover_?1.f:0.f;
            compactLevel_+=(compactTarget-compactLevel_)*mix;
            if(std::abs(compactLevel_-compactTarget)<.015f)compactLevel_=compactTarget;else animate=true;
            for(size_t i=0;i<items_.size();++i){
                const auto target=static_cast<int>(i)==hovered_||static_cast<int>(i)==pressed_?1.f:stored_.preview&&previewExpanded_&&static_cast<int>(i)==selected_?.50f:0.f;
                auto& level=levels_[i];level+=(target-level)*mix;
                if(std::abs(level-target)<.015f)level=target;else animate=true;
            }
            Paint();if(!animate){hoverFrames_.Stop();hoverTick_=0;}return 0;
        }
        if(m==WM_MOUSELEAVE){hovered_=-1;compactHover_=false;StartMotion();return {};}
        if(m==WM_CAPTURECHANGED){pressed_=-1;dragged_=false;compactPressed_=false;StartMotion();return {};}
        const auto dpi=GetDpiForWindow(hwnd);const float scale=96.f/(dpi?dpi:96);
        const float x=static_cast<float>(GET_X_LPARAM(l))*scale,y=static_cast<float>(GET_Y_LPARAM(l))*scale;
        if(m==WM_MOUSEMOVE){
            const bool compact=stored_.preview&&!previewExpanded_&&InteractiveAt(x,y);
            if(compactHover_!=compact){compactHover_=compact;StartMotion();}
            const int at=sizePhase_==SizePhase::Idle?TileAt(x,y):-1;
            if(hovered_!=at){hovered_=at;StartMotion();}
            if((pressed_>=0||compactPressed_)&&((x-startX_)*(x-startX_)+(y-startY_)*(y-startY_))>64.f)dragged_=true;
            return {};
        }
        if(m==WM_MOUSEWHEEL&&sizePhase_!=SizePhase::Idle)return 0;
        if(m==WM_MOUSEWHEEL&&maxScroll_>0){
            scroll_=std::clamp(scroll_-(GET_WHEEL_DELTA_WPARAM(w)>0?1:-1),0,maxScroll_);hovered_=-1;
            levels_.fill(0);Paint();UpdateThumbnails();return 0;
        }
        if(sizePhase_!=SizePhase::Idle&&(m==WM_LBUTTONDOWN||m==WM_LBUTTONUP||m==WM_LBUTTONDBLCLK)){
            if(sizePhase_==SizePhase::Closing&&m==WM_LBUTTONDOWN)BeginOpenMotion();
            return 0;
        }
        if(m==WM_KEYDOWN&&w==VK_ESCAPE&&previewExpanded_){BeginCloseMotion();return 0;}
        if(m==WM_LBUTTONDBLCLK&&stored_.preview){
            if(previewExpanded_){const int at=TileAt(x,y);if(ValidIndex(at)&&at==selected_){const auto target=items_[static_cast<size_t>(at)];
                if(LocalPath(target))OpenOrganizerTarget(target);}}
            return 0;
        }
        if(m==WM_LBUTTONDOWN){
            if(stored_.preview&&!previewExpanded_&&InteractiveAt(x,y)){
                compactPressed_=true;dragged_=false;startX_=x;startY_=y;if(IsWindowVisible(hwnd))SetCapture(hwnd);return 0;}
            const int at=TileAt(x,y);if(at>=0){
                if(static_cast<size_t>(at)>=items_.size())return 0;
                pressed_=at;dragged_=false;startX_=x;startY_=y;SetCapture(hwnd);StartMotion();return 0;}
        }
        if(m==WM_LBUTTONUP&&compactPressed_){
            const bool open=!dragged_&&InteractiveAt(x,y);compactPressed_=false;dragged_=false;if(GetCapture()==hwnd)ReleaseCapture();
            if(open)OpenPreview();return 0;
        }
        if(m==WM_LBUTTONUP&&pressed_>=0){
            const int from=pressed_,to=TileAt(x,y);const bool drag=dragged_;
            pressed_=-1;dragged_=false;if(GetCapture()==hwnd)ReleaseCapture();
            if(ValidIndex(from)&&ValidIndex(to)){
                if(drag&&from!=to)Move(from,to);
                else if(!drag&&from==to){if(stored_.preview&&previewExpanded_)selected_=from;
                    else{const auto target=items_[static_cast<size_t>(from)];if(LocalPath(target))OpenOrganizerTarget(target);}}
            }
            StartMotion();return 0;
        }
        return {};
    }
    UINT Menu(HWND owner,POINT point)override{
        menuFolder_.clear();
        POINT cp=point;ScreenToClient(owner,&cp);
        const float ratio=96.f/std::max(96u,GetDpiForWindow(owner));
        const bool locked=host_.locked&&host_.locked();
        const int index=sizePhase_==SizePhase::Idle&&(!stored_.preview||previewExpanded_)?TileAt(cp.x*ratio,cp.y*ratio):-1;
        if(ValidIndex(index))menuFolder_=canvas_location::ItemFolder(items_[static_cast<size_t>(index)]);
        if(menuFolder_.empty())return LumeWidgetMenu::ShowActions(owner,point,false,false,false,false,false,false,locked);
        return LumeWidgetMenu::ShowItems(owner,point,{
            {L"\u6253\u5f00\u6240\u5728\u6587\u4ef6\u5939",ContainerOpenFolder},
            {L"",0},{L"\u6253\u5f00\u8bbe\u7f6e",11},
            {locked?L"\u89e3\u9501\u4f4d\u7f6e":L"\u9501\u5b9a\u4f4d\u7f6e",12},{L"\u5173\u95ed\u7ec4\u4ef6",1}
        },true);
    }
    void Command(UINT command)override{
        const auto folder=std::move(menuFolder_);menuFolder_.clear();
        if(command==ContainerOpenFolder&&!folder.empty())canvas_location::Open(hwnd_,folder,host_.revealFolder);
        else if(command==SettingsId)Configure(hwnd_);
    }
    Json Settings()const override{
        auto entries=Json::array();
        for(size_t i=0;i<items_.size()&&i<Limit;++i){const auto& p=items_[i];
            entries.push_back({{"index",i},{"name",Utf8(Title(p))},{"path",Utf8(p)},{"mapped",Contains(mapped_,p)}});}
        return {{"name",Utf8(stored_.name)},{"folder",Utf8(stored_.folder)},{"layout",stored_.preview?"preview":stored_.list?"list":"grid"},{"items",std::move(entries)}};
    }
    bool HandleSetting(const std::string& action,const Json& fields,HWND owner)override{
        if(!fields.is_object())return false;
        auto string=[&](const char* key)->std::string{const auto it=fields.find(key);return it!=fields.end()&&it->is_string()?it->get<std::string>():std::string{};};
        auto next=stored_;
        if(action=="chooseFolder"){
            const auto p=Pick(owner,true);if(!p)return false;
            if(!Same(next.folder,*p))next.hidden.clear();
            next.folder=*p;scroll_=0;
        }else if(action=="addItem"||action=="addFile"||action=="addFolder"){
            const auto kind=string("kind");
            if(action=="addItem"&&!kind.empty()&&kind!="file"&&kind!="folder")return false;
            const bool folder=action=="addFolder"||(action=="addItem"&&kind=="folder");
            const auto p=Pick(owner,folder);if(!p)return false;
            if(!Contains(next.extra,*p)){
                if(next.extra.size()>=Limit)return false;
                next.extra.push_back(*p);
            }
            // Re-adding an explicitly chosen local project makes a previously
            // removed mapped reference visible again.
            Erase(next.hidden,*p);
        }else if(action=="unlink"){
            next.folder.clear();next.hidden.clear();scroll_=0;
        }else if(action=="setLayout"){
            if(fields.size()!=1)return false;
            const auto value=string("value");return SetLayout(value);
        }else if(action=="rename"){
            auto value=CleanName(Wide(string("value")));if(value.empty())return false;
            next.name=std::move(value);
        }else if(action=="remove"){
            const auto index=ItemIndex(fields);if(!index)return false;
            const auto path=items_[static_cast<size_t>(*index)];
            if(Contains(mapped_,path)&&!Contains(next.hidden,path)){
                if(next.hidden.size()>=Limit)return false;
                next.hidden.push_back(path);
            }
            Erase(next.extra,path);Erase(next.order,path);
        }else if(action=="move"){
            const auto from=Index(fields,"from"),to=Index(fields,"to");
            return from&&to&&Move(*from,*to);
        }else if(action=="refresh"){
            Refresh(true,false);if(host_.notify)host_.notify();return true;
        }else return false;
        return Commit(next);
    }
private:
    static void FolderGlyph(WidgetCanvas& c,WidgetRect r){
        c.Rounded({r.x,r.y,r.width*.46f,r.height*.32f},3,0xf3c66b,1);
        c.Rounded({r.x,r.y+r.height*.22f,r.width,r.height*.78f},4,0xf8ce78,1);
        c.Rounded({r.x+2,r.y+r.height*.38f,std::max(0.f,r.width-3),r.height*.59f},3,0xffdfa0,1);
    }
    void DrawItem(WidgetCanvas& c,size_t index,WidgetRect box,bool preview){
        if(index>=items_.size())return;
        const auto thumbnail=preview?thumbnails_.Find(items_[index]):std::shared_ptr<const WidgetBitmap>{};
        if(thumbnail&&thumbnail->width&&thumbnail->height){
            const float scale=std::min(box.width/thumbnail->width,box.height/thumbnail->height);
            const float w=thumbnail->width*scale,h=thumbnail->height*scale;
            c.ImageBitmap(thumbnail,{box.x+(box.width-w)/2,box.y+(box.height-h)/2,w,h},1,5);return;
        }
        const auto bitmap=icons_.Find(items_[index]);
        if(bitmap)c.ImageBitmap(bitmap,box,1,5);
        else FolderGlyph(c,{box.x+4,box.y+6,std::max(0.f,box.width-8),std::max(0.f,box.height-10)});
    }
    void DrawCompact(WidgetCanvas& c,float w,float h){
        maxScroll_=0;scroll_=0;
        const size_t count=std::min<size_t>(4,items_.size());
        if(!count){
            c.Text(L"\u6682\u65e0\u9879\u76ee",{8,10,std::max(0.f,w-16),std::max(0.f,h-20)},13,0xffffff,.82f,true,WidgetTextAlign::Center);return;
        }
        const int cols=count==1?1:2,rows=count<=2?1:2;
        const float innerWidth=std::max(16.f,w-28.f),innerHeight=std::max(16.f,h-24.f);
        const float cell=std::clamp(std::min(innerWidth/cols,innerHeight/rows),16.f,84.f);
        const float x0=(w-cell*cols)/2,y0=(h-cell*rows)/2;
        for(size_t index=0;index<count;++index){
            const auto col=static_cast<int>(index)%cols,row=static_cast<int>(index)/cols;
            const float margin=std::min(3.f,cell*.08f);
            const float base=cell-margin*2;
            const float compactAmount=hover_settings::ItemAmount(HoverScope(),compactLevel_);
            const float side=std::min(cell-.6f,base*(1+.14f*compactAmount));
            WidgetRect r{x0+col*cell+(cell-side)/2,y0+row*cell+(cell-side)/2-compactAmount,side,side};
            c.Rounded({r.x,r.y+2,r.width,r.height},8,0x15232c,.16f);
            c.Rounded(r,8,0xffffff,.22f);
            DrawItem(c,index,{r.x+3,r.y+3,std::max(0.f,r.width-6),std::max(0.f,r.height-6)},true);
        }
    }
    void UpdateThumbnails(){
        if(!stored_.preview||!visible_||!hwnd_){if(!thumbWanted_.empty()){thumbnails_.Suspend();thumbWanted_.clear();}return;}
        std::vector<std::wstring> wanted;
        if(previewExpanded_){
            for(const auto& tile:tiles_)if(tile.index<items_.size()&&ImageExtension(items_[tile.index])){
                if(wanted.size()>=ThumbnailLimit)break;wanted.push_back(items_[tile.index]);}
        }else{
            for(size_t i=0;i<std::min<size_t>(4,items_.size());++i)if(ImageExtension(items_[i]))wanted.push_back(items_[i]);
        }
        if(wanted==thumbWanted_)return;
        if(thumbnails_.SetPaths(wanted,[this]{iconsChanged_=true;},256))thumbWanted_=std::move(wanted);
    }
    void ResetPreview(){
        StopSizeMotion();previewExpanded_=false;pendingClose_=false;pendingDismiss_=false;transitioning_=false;compactPressed_=false;
        popupWidth_=0;popupHeight_=0;selected_=-1;scroll_=0;thumbWanted_.clear();compactHover_=false;compactLevel_=0;
    }
    PreviewSize PlanPreview()const{
        int availableWidth=1200,availableHeight=1000;
        const HMONITOR monitor=MonitorFromWindow(hwnd_,MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof(info)};
        if(monitor&&GetMonitorInfoW(monitor,&info)){
            const auto dpi=GetDpiForWindow(hwnd_);const int scale=static_cast<int>(dpi?dpi:96);
            availableWidth=MulDiv(info.rcWork.right-info.rcWork.left,96,scale);
            availableHeight=MulDiv(info.rcWork.bottom-info.rcWork.top,96,scale);
        }
        const bool landscape=std::any_of(items_.begin(),items_.end(),[](const auto& item){return ImageExtension(item);});
        return SnugSize(items_.size(),!stored_.folder.empty(),landscape,availableWidth,availableHeight);
    }
    bool ReducedMotion()const{
        BOOL enabled=TRUE;return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&!enabled;
    }
    void StopSizeMotion(){if(hwnd_)sizeFrames_.Stop();sizePhase_=SizePhase::Idle;}
    bool SizeFrame(float progress){
        const float t=std::clamp(progress,0.f,1.f),eased=1.f-(1.f-t)*(1.f-t)*(1.f-t);
        const int w=static_cast<int>(std::round(sizeFromW_+(sizeToW_-sizeFromW_)*eased));
        const int h=static_cast<int>(std::round(sizeFromH_+(sizeToH_-sizeFromH_)*eased));
        if(w==lastSizeW_&&h==lastSizeH_)return true;
        transitioning_=true;const bool ok=host_.previewResize&&host_.previewResize(w,h,true);transitioning_=false;
        if(ok){lastSizeW_=w;lastSizeH_=h;popupWidth_=width_;popupHeight_=height_;}
        return ok;
    }
    void FinishOpen(){
        StopSizeMotion();
        // The host observes real dismissal actions only while expanded.
        // Merely leaving this window never retracts the preview.
        Paint();UpdateThumbnails();
    }
    void StepSizeMotion(){
        if(sizePhase_==SizePhase::Idle){StopSizeMotion();return;}
        const float t=std::min(1.f,static_cast<float>(VisualAnimationMilliseconds()-sizeStarted_)/static_cast<float>(PreviewDuration));
        const auto phase=sizePhase_;
        if(phase==SizePhase::Closing&&t>=1.f){ClosePreview();return;}
        if(!SizeFrame(t)){ClosePreview();return;}
        if(t>=1.f&&phase==SizePhase::Opening)FinishOpen();
    }
    bool BeginSizeMotion(SizePhase phase,int toW,int toH){
        sizePhase_=phase;sizeFromW_=width_;sizeFromH_=height_;
        sizeToW_=static_cast<float>(toW);sizeToH_=static_cast<float>(toH);lastSizeW_=-1;lastSizeH_=-1;sizeStarted_=VisualAnimationMilliseconds();
        if(ReducedMotion()||!hwnd_||(!sizeFrames_.Start(hwnd_,PreviewSizeTick,PreviewFrameMs))){
            if(phase==SizePhase::Closing)return ClosePreview();
            if(!SizeFrame(1.f)){ClosePreview();return false;}
            FinishOpen();return true;
        }
        // Give immediate visual feedback without jumping straight to the target.
        if(!SizeFrame(.08f)){ClosePreview();return false;}
        return true;
    }
    bool BeginOpenMotion(){
        if(!stored_.preview||transitioning_||!host_.previewResize||items_.empty())return false;
        previewPlan_=PlanPreview();
        previewExpanded_=true;compactHover_=false;compactLevel_=0;
        if(hwnd_)KillTimer(hwnd_,PreviewLeaveTick);
        return BeginSizeMotion(SizePhase::Opening,previewPlan_.width,previewPlan_.height);
    }
    bool OpenPreview(){
        if(!stored_.preview||previewExpanded_||transitioning_||!host_.previewResize||items_.empty())return false;
        if(pendingClose_&&!ClosePreview())return false;
        compactW_=std::max(120,static_cast<int>(std::round(width_)));
        compactH_=std::max(112,static_cast<int>(std::round(height_)));
        selected_=-1;hovered_=-1;pressed_=-1;scroll_=0;levels_.fill(0);
        return BeginOpenMotion();
    }
    void BeginCloseMotion(){
        if(!previewExpanded_||transitioning_||sizePhase_==SizePhase::Closing)return;
        if(hwnd_)KillTimer(hwnd_,PreviewLeaveTick);
        pendingDismiss_=false;BeginSizeMotion(SizePhase::Closing,compactW_,compactH_);
    }
    bool ClosePreview(){
        if(!previewExpanded_&&!pendingClose_)return true;
        if(transitioning_)return false;
        StopSizeMotion();transitioning_=true;previewExpanded_=false;selected_=-1;hovered_=-1;pressed_=-1;scroll_=0;levels_.fill(0);
        const bool ok=host_.previewResize&&host_.previewResize(0,0,false);
        transitioning_=false;pendingClose_=!ok;pendingDismiss_=false;popupWidth_=0;popupHeight_=0;
        if(hwnd_)KillTimer(hwnd_,PreviewLeaveTick);
        Paint();UpdateThumbnails();return ok;
    }
    bool SetLayout(const std::string& value){
        if(value!="grid"&&value!="list"&&value!="preview")return false;
        const bool preview=value=="preview",list=value=="list";
        if(preview==stored_.preview&&list==stored_.list)return true;
        if((previewExpanded_||pendingClose_)&&!ClosePreview())return false;
        const auto previous=stored_;auto next=stored_;
        const bool changeGeometry=preview!=next.preview;
        if(preview&&!next.preview&&hwnd_){
            next.expandedWidth=std::clamp(static_cast<int>(std::round(width_)),120,1200);
            next.expandedHeight=std::clamp(static_cast<int>(std::round(height_)),112,1000);
        }
        next.preview=preview;next.list=list;next.legacyCollapsed=false;
        if(!Save(path_,files_,next))return false;
        stored_=next;scroll_=0;
        if(changeGeometry&&host_.resize&&!host_.resize(preview?CompactWidth:next.expandedWidth,preview?CompactHeight:next.expandedHeight)){
            Save(path_,files_,previous);stored_=previous;Refresh(true,false);if(host_.notify)host_.notify();return false;
        }
        Refresh(true,false);if(host_.notify)host_.notify();return true;
    }
    uint32_t HoverScope()const{return host_.hoverScope?host_.hoverScope:platform::windows::glass_scope::CanvasContainer;}
    void DrawPreviewCover(WidgetCanvas& c,const Tile& tile,const WidgetBitmap& bitmap,const std::shared_ptr<const WidgetBitmap>& thumbnail){
        const float hot=levels_[tile.index];
        const float amount=hover_settings::ItemAmount(HoverScope(),hot);
        const float grow=std::min(7.f,tile.rect.width*.06f)*amount;
        const float zoom=1.f+.10f*amount;
        // A permanent filename strip scales with the artwork. There is no
        // title reveal or extra content appearing underneath on hover.
        const float stripHeight=12.f*zoom;
        const float w=tile.rect.width+2*grow;
        const float artHeight=std::max(24.f,tile.rect.height-12.f)*zoom;
        float x=tile.rect.x-grow,y=tile.rect.y-3.4f*amount;
        // The raised cover may overlap neighbouring visuals, but is drawn
        // last and clipped at the popup boundary. Its interaction target is
        // still the stable base tile, never the artwork's expanded rectangle.
        x=std::clamp(x,8.f,std::max(8.f,width_-8.f-w));
        const float top=stored_.folder.empty()?8.f:30.f;
        y=std::clamp(y,top,std::max(top,height_-8.f-artHeight-stripHeight));
        const WidgetRect plate{x,y,w,artHeight+stripHeight};
        if(hot>.01f){
            c.Rounded({plate.x-2,plate.y+2,plate.width+4,plate.height+4},8,0x18232d,.27f*hot);
            c.Rounded(plate,7,0xffffff,.30f*hot);
        }
        const WidgetRect image{x+1,y+1,std::max(0.f,w-2),std::max(0.f,artHeight-1)};
        const float scale=std::min(image.width/bitmap.width,image.height/bitmap.height);
        const float iw=bitmap.width*scale,ih=bitmap.height*scale;
        c.ImageBitmap(thumbnail,{image.x+(image.width-iw)/2,image.y+(image.height-ih)/2,iw,ih},1,5);
        const WidgetRect strip{x+1,y+artHeight,std::max(0.f,w-2),stripHeight};
        if(hot>.01f)c.Rounded(strip,4,0xf2f8fc,.26f*hot);
        c.Text(Title(items_[tile.index]),strip,10.f*zoom,0xffffff,.90f+.10f*hot,true,WidgetTextAlign::Center);
        const auto outline=selection_outline::Get();
        if(hot>.01f&&outline.mode!=selection_outline::Mode::Off)
            c.Outline(plate,7,outline.colorA,outline.mode==selection_outline::Mode::Solid?outline.colorA:outline.colorB,.82f*hot,1.1f);
    }
    void DrawTile(WidgetCanvas& c,const Tile& tile){
        const auto index=tile.index;
        if(index>=items_.size())return;
        if(stored_.preview){const auto thumbnail=thumbnails_.Find(items_[index]);
            if(thumbnail&&thumbnail->width&&thumbnail->height){DrawPreviewCover(c,tile,*thumbnail,thumbnail);return;}}
        const float hot=levels_[index],amount=hover_settings::ItemAmount(HoverScope(),hot),raise=amount*3.4f,zoom=1.f+.09f*amount;
        auto rect=tile.rect;
        rect.width*=zoom;rect.height*=zoom;
        rect.x-=(rect.width-tile.rect.width)/2;rect.y-=(rect.height-tile.rect.height)/2+raise;
        const float top=stored_.preview&&!stored_.folder.empty()?30.f:8.f;
        rect.x=std::clamp(rect.x,8.f,std::max(8.f,width_-8.f-rect.width));
        rect.y=std::clamp(rect.y,top,std::max(top,height_-8.f-rect.height));
        if(hot>.01f){
            for(int i=3;i>=1;--i){
                const float spread=static_cast<float>(i)*1.5f;
                c.Rounded({rect.x-spread,rect.y+2-spread,rect.width+spread*2,rect.height+spread*2},
                    10+spread,0x102230,.045f*hot);
            }
            c.Rounded(rect,10,0xf6fbff,.37f*hot);
            c.Rounded({rect.x+1.3f,rect.y+1.3f,std::max(0.f,rect.width-2.6f),std::max(0.f,rect.height-2.6f)},9,0xb5cbd8,.22f*hot);
            c.Line(rect.x+10,rect.y+1,rect.x+rect.width-10,rect.y+1,0xffffff,.86f*hot,1.2f);
            c.Line(rect.x+10,rect.y+rect.height-1,rect.x+rect.width-10,rect.y+rect.height-1,0x243948,.33f*hot,1);
            const auto style=selection_outline::Get();
            if(style.mode!=selection_outline::Mode::Off)
                c.Outline(rect,10,style.colorA,style.mode==selection_outline::Mode::Solid?style.colorA:style.colorB,.88f*hot,1.2f);
        }
        const float iconSide=(stored_.preview?std::max(24.f,std::min(46.f,rect.width-12.f)):stored_.list?34.f:40.f)*(1+.16f*amount);
        const WidgetRect icon{stored_.list?rect.x+8:rect.x+(rect.width-iconSide)/2,
            stored_.list?rect.y+(rect.height-iconSide)/2:rect.y+4,iconSide,iconSide};
        DrawItem(c,index,icon,stored_.preview);
        const auto text=stored_.list?WidgetRect{rect.x+50,rect.y+2,std::max(0.f,rect.width-55),rect.height-4}:
            WidgetRect{rect.x+2,rect.y+(stored_.preview?56.f:51.f)+4.f*amount,std::max(0.f,rect.width-4),20};
        c.Text(Title(items_[index]),text,12.f*zoom,0xffffff,.95f,false,stored_.list?WidgetTextAlign::Left:WidgetTextAlign::Center);
    }
    void StopTimers(){hoverTick_=0;if(hwnd_){KillTimer(hwnd_,Tick);hoverFrames_.Stop();hoverTick_=0;KillTimer(hwnd_,MigrationTick);KillTimer(hwnd_,PreviewLeaveTick);sizeFrames_.Stop();}}
    void StaticHover(){
        compactLevel_=stored_.preview&&!previewExpanded_&&compactHover_?1.f:0.f;
        for(size_t i=0;i<items_.size();++i)levels_[i]=static_cast<int>(i)==hovered_||static_cast<int>(i)==pressed_?1.f:
            stored_.preview&&previewExpanded_&&static_cast<int>(i)==selected_?.50f:0.f;
    }
    void StartMotion(){
        if(!hover_settings::Get(HoverScope()).item){if(hwnd_)hoverFrames_.Stop();hoverTick_=0;StaticHover();Paint();return;}
        if(hwnd_&&visible_){if(!hoverTick_&&hoverFrames_.Start(hwnd_,MotionTick,16))hoverTick_=VisualAnimationMilliseconds();}else Paint();
    }
    int TileAt(float x,float y)const{
        if(y<8||y>height_-8||x<8||x>width_-8)return -1;
        for(const auto& t:tiles_){
            auto hit=t.rect;
            // Extend only through each tile's own small lift. The 6-DIP gaps
            // keep these hit regions disjoint; painted and interactive tiles
            // remain consistent throughout the hover transition.
            const float raised=t.index<levels_.size()?hover_settings::ItemAmount(HoverScope(),levels_[t.index])*3.4f:0.f;
            hit.y-=raised;hit.height+=raised;
            if(Hit(hit,x,y))return static_cast<int>(t.index);
        }
        return -1;
    }
    bool ValidIndex(int v)const{return v>=0&&static_cast<size_t>(v)<items_.size();}
    std::optional<int> Index(const Json& fields,const char* key)const{
        const auto it=fields.find(key);if(it==fields.end()||!it->is_number_integer())return {};
        const auto n=it->get<std::int64_t>();if(n<0||n>=Limit||!ValidIndex(static_cast<int>(n)))return {};
        return static_cast<int>(n);
    }
    std::optional<int> ItemIndex(const Json& fields)const{
        const auto index=Index(fields,"index");const auto it=fields.find("path");
        if(it==fields.end())return index;
        if(!it->is_string())return {};
        const auto path=Wide(it->get<std::string>());if(!LocalPath(path))return {};
        // A path supplied by the manager is only usable as a reference to an
        // already-present item; it is never passed to a file operation.
        for(size_t i=0;i<items_.size();++i)if(Same(items_[i],path)){
            if(index&&*index!=static_cast<int>(i))return {};
            return static_cast<int>(i);
        }
        return {};
    }
    static void Erase(std::vector<std::wstring>& paths,const std::wstring& path){
        paths.erase(std::remove_if(paths.begin(),paths.end(),[&](const auto& p){return Same(p,path);}),paths.end());
    }
    bool Move(int from,int to){
        if(!ValidIndex(from)||!ValidIndex(to))return false;
        if(from==to)return true;
        auto order=items_;auto item=order[static_cast<size_t>(from)];
        order.erase(order.begin()+from);order.insert(order.begin()+to,std::move(item));
        auto next=stored_;next.order=std::move(order);return Commit(next);
    }
    void Paint(){if(host_.repaint)host_.repaint();}
    bool Commit(const Stored& s){
        if(!Save(path_,files_,s))return false;
        stored_=s;Refresh(true,false);if(host_.notify)host_.notify();return true;
    }
    void Migrate(){
        if(migrationAttempted_||!stored_.legacyCollapsed)return;
        migrationAttempted_=true;
        // Run after the host's initial Apply stack has finished. If resizing
        // fails, the widget still draws normal items at its current size and
        // remains manually resizable; the persisted marker allows next launch
        // to retry rather than leaving an inaccessible collapsed mode.
        if(host_.resize&&host_.resize(stored_.expandedWidth,stored_.expandedHeight)){
            auto next=stored_;next.legacyCollapsed=false;
            Save(path_,files_,next);stored_=std::move(next);
            if(host_.notify)host_.notify();Paint();
        }
    }
    void Refresh(bool force,bool publish){
        std::vector<std::wstring> values,mapped;values.reserve(Limit);mapped.reserve(Limit);
        auto add=[&](const std::wstring& p){if(values.size()<Limit&&LocalPath(p)&&!Contains(values,p))values.push_back(p);};
        for(const auto& item:stored_.extra)add(item);
        if(LocalPath(stored_.folder)){
            // Shallow, bounded, read-only enumeration. Do not follow reparse
            // directories or add hidden/system/reparse children.
            const auto attrs=GetFileAttributesW(stored_.folder.c_str());
            if(attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&FILE_ATTRIBUTE_DIRECTORY)&&!(attrs&FILE_ATTRIBUTE_REPARSE_POINT)){
                std::wstring pattern=stored_.folder;
                if(pattern.back()!=L'\\'&&pattern.back()!=L'/')pattern+=L'\\';
                const auto prefix=pattern;pattern+=L"*";
                WIN32_FIND_DATAW data{};HANDLE handle=FindFirstFileExW(pattern.c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
                if(handle!=INVALID_HANDLE_VALUE){unsigned scanned=0;do{++scanned;
                    if(data.cFileName[0]==L'.'&&(data.cFileName[1]==0||(data.cFileName[1]==L'.'&&data.cFileName[2]==0)))continue;
                    if((data.dwFileAttributes&(FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM|FILE_ATTRIBUTE_REPARSE_POINT))!=0)continue;
                    auto path=prefix+data.cFileName;
                    if(Contains(stored_.hidden,path))continue;
                    if(values.size()<Limit)add(path);
                    if(Contains(values,path)&&!Contains(mapped,path))mapped.push_back(std::move(path));
                }while(scanned<2048&&FindNextFileW(handle,&data));FindClose(handle);}
            }
        }
        std::stable_sort(values.begin(),values.end(),[](const auto& a,const auto& b){return CompareStringOrdinal(Title(a).c_str(),-1,Title(b).c_str(),-1,TRUE)==CSTR_LESS_THAN;});
        std::vector<std::wstring> reordered;reordered.reserve(values.size());
        for(const auto& needle:stored_.order){
            const auto f=std::find_if(values.begin(),values.end(),[&](const auto& p){return Same(p,needle);});
            if(f!=values.end()&&!Contains(reordered,*f))reordered.push_back(*f);
        }
        for(const auto& p:values)if(!Contains(reordered,p))reordered.push_back(p);
        const bool changed=reordered!=items_,metadataChanged=mapped!=mapped_;
        if(changed){items_=std::move(reordered);hovered_=-1;pressed_=-1;selected_=-1;levels_.fill(0);}
        mapped_=std::move(mapped);
        if((force||changed)&&visible_&&hwnd_){
            icons_.SetPaths(items_,[this]{iconsChanged_=true;},OrganizerIconPixelsForDpi(GetDpiForWindow(hwnd_)));
            iconsChanged_=true;
        }
        if(changed&&previewExpanded_&&sizePhase_!=SizePhase::Closing){
            if(items_.empty())ClosePreview();
            else{const auto plan=PlanPreview();if(plan.width!=previewPlan_.width||plan.height!=previewPlan_.height||plan.cellWidth!=previewPlan_.cellWidth)BeginOpenMotion();}
        }
        if(changed||force){Paint();if(sizePhase_==SizePhase::Idle)UpdateThumbnails();}
        if(publish&&(changed||metadataChanged)&&host_.notify)host_.notify();
    }
    std::string path_;LocalSettingsFileStore files_;Stored stored_;
    OrganizerIconCache icons_,thumbnails_;HWND hwnd_=nullptr;bool visible_=true,migrationAttempted_=false;
    std::vector<std::wstring> thumbWanted_;
    fs::path menuFolder_;
    std::vector<std::wstring> items_,mapped_;std::vector<Tile> tiles_;
    std::array<float,Limit> levels_{};
    int hovered_=-1,pressed_=-1,selected_=-1,scroll_=0,maxScroll_=0;
    float width_=400,height_=280,startX_=0,startY_=0,popupWidth_=0,popupHeight_=0;
    bool dragged_=false,compactPressed_=false,previewExpanded_=false,transitioning_=false,pendingClose_=false,pendingDismiss_=false,compactHover_=false;
    float compactLevel_=0,sizeFromW_=0,sizeFromH_=0,sizeToW_=0,sizeToH_=0;
    int compactW_=160,compactH_=120,lastSizeW_=-1,lastSizeH_=-1;
    VisualFrameTimer hoverFrames_,sizeFrames_;
    double sizeStarted_=0,hoverTick_=0;SizePhase sizePhase_=SizePhase::Idle;PreviewSize previewPlan_{};
    std::atomic_bool iconsChanged_{false};
};
}
std::unique_ptr<CanvasFeature> MakeContainerCanvasFeature(const std::string& path){return std::make_unique<Container>(path);}
}

