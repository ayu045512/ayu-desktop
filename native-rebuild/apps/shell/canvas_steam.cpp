#include "platform/windows/widget_ui/visual_frame_timer.h"
#include "apps/shell/canvas_steam.h"
#include "apps/shell/online_game_cover.h"
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include "apps/shell/canvas_folder_location.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/dock/dock_spring.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "vendor/nlohmann/json.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <winver.h>
#include <iterator>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <vector>

namespace lume::shell {
namespace hover_settings=platform::windows::widget_hover;
namespace {
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
using platform::windows::VisualFrameTimer;
using platform::windows::VisualAnimationMilliseconds;
using platform::windows::WidgetBitmap;
using platform::windows::LocalSettingsFileStore;
using platform::windows::OrganizerIconCache;
using platform::windows::DockSpring;
using platform::windows::AnimationSeconds;
using platform::windows::MagnifyOmega;
using platform::windows::MagnifyZeta;
using platform::windows::SlideOmega;
using platform::windows::SlideZeta;
using Json=nlohmann::json;
constexpr UINT_PTR pollTimer=0x79f1,motionTimer=0x79f2,coverTimer=0x79f3;
constexpr UINT artReadyMessage=WM_APP+0x793,onlineReadyMessage=WM_APP+0x794,thumbReadyMessage=WM_APP+0x795;
constexpr size_t maxArtPaths=64;
constexpr UINT hideId=9104,wallPickId=9106,wallResetId=9107,wallRemoveId=9109,wallOnlineId=9110;
constexpr size_t maxGames=4096,maxFolders=32,maxFolderBytes=4096,maxStoredIds=8192,maxWallCovers=512;
bool Id(std::string_view v){if(v.empty()||v.size()>10||v[0]=='0')return false;uint64_t n=0;for(char c:v){if(c<'0'||c>'9')return false;n=n*10+c-'0';}return n<=UINT32_MAX;}
bool WallId(std::string_view v){return Id(v)||(v.rfind("local-",0)==0&&Id(v.substr(6)));}
constexpr UINT GameOpenFolder=9131;
constexpr size_t maxLocalPrograms=128;
std::wstring W(std::string_view v){if(v.empty()||v.size()>100000)return {};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,v.data(),static_cast<int>(v.size()),nullptr,0);if(n<=0)return {};std::wstring s(n,L'\0');return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,v.data(),static_cast<int>(v.size()),s.data(),n)==n?s:std::wstring{};}
std::string U(std::wstring_view v){if(v.empty()||v.size()>32767)return {};int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,v.data(),static_cast<int>(v.size()),nullptr,0,nullptr,nullptr);if(n<=0)return {};std::string s(n,'\0');return WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,v.data(),static_cast<int>(v.size()),s.data(),n,nullptr,nullptr)==n?s:std::string{};}
std::string Lower(std::string s){for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');return s;}
bool Same(const fs::path& a,const fs::path& b){return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;}
bool LocalSyntax(const fs::path& p){
    const auto root=p.root_name().native();
    return p.is_absolute()&&root.size()==2&&root[1]==L':'&&((root[0]>=L'A'&&root[0]<=L'Z')||(root[0]>=L'a'&&root[0]<=L'z'));
}
bool Local(const fs::path& p){if(!LocalSyntax(p))return false;const auto type=GetDriveTypeW(p.root_path().c_str());return type==DRIVE_FIXED||type==DRIVE_REMOVABLE;}
bool Dir(const fs::path& p){std::error_code e;return Local(p)&&fs::is_directory(p,e)&&!e;}
bool File(const fs::path& p){std::error_code e;return Local(p)&&fs::is_regular_file(p,e)&&!e;}
fs::path Root(fs::path p){
    p=p.lexically_normal();
    if(p.filename().empty())p=p.parent_path();
    if(Same(p.filename(),fs::path(L"steamapps")))p=p.parent_path();
    if(!Dir(p/L"steamapps"))return {};
    std::error_code e;auto canonical=fs::canonical(p,e);
    if(e||!Local(canonical)||!Dir(canonical/L"steamapps"))return {};
    const auto apps=fs::canonical(canonical/L"steamapps",e);
    return !e&&Local(apps)?canonical:fs::path{};
}

fs::path Reg(HKEY key,const wchar_t* name,REGSAM mode=0){HKEY h=nullptr;if(RegOpenKeyExW(key,L"Software\\Valve\\Steam",0,KEY_QUERY_VALUE|mode,&h)!=ERROR_SUCCESS)return {};wchar_t buf[32768]{};DWORD type=0,n=sizeof(buf);auto err=RegQueryValueExW(h,name,nullptr,&type,reinterpret_cast<BYTE*>(buf),&n);RegCloseKey(h);buf[32767]=0;if(err||n>sizeof(buf)||type!=REG_SZ)return {};return Root(fs::path(buf));}
fs::path Detect(){auto p=Reg(HKEY_CURRENT_USER,L"SteamPath");if(!p.empty())return p;for(auto mode:{KEY_WOW64_32KEY,KEY_WOW64_64KEY}){p=Reg(HKEY_LOCAL_MACHINE,L"InstallPath",mode);if(!p.empty())return p;}return {};}
std::string Read(const fs::path& p,size_t cap){std::error_code e;if(!File(p))return {};auto n=fs::file_size(p,e);if(e||!n||n>cap)return {};std::ifstream f(p,std::ios::binary);std::string s(static_cast<size_t>(n),'\0');return f.read(s.data(),static_cast<std::streamsize>(n))?s:std::string{};}
struct Kv{std::string key,value;std::vector<Kv> children;};
class Parser{
public:explicit Parser(std::string_view s):s_(s){if(s.size()>=3&&s.substr(0,3)=="\xef\xbb\xbf")p_=3;}
std::vector<Kv> Parse(){auto v=Block(0,false);return bad_?std::vector<Kv>{}:v;}
private:
void Skip(){for(;;){while(p_<s_.size()&&static_cast<unsigned char>(s_[p_])<=32)++p_;if(p_+1<s_.size()&&s_[p_]=='/'&&s_[p_+1]=='/'){p_+=2;while(p_<s_.size()&&s_[p_]!='\n')++p_;}else break;}}
std::string Token(){Skip();std::string r;if(p_>=s_.size()||s_[p_]=='{'||s_[p_]=='}'){bad_=true;return {};}if(s_[p_]=='"'){++p_;while(p_<s_.size()){char c=s_[p_++];if(c=='"')return r;if(c=='\\'&&p_<s_.size()&&(s_[p_]=='\\'||s_[p_]=='"'))c=s_[p_++];r+=c;if(r.size()>32767)break;}bad_=true;return {};}while(p_<s_.size()&&static_cast<unsigned char>(s_[p_])>32&&s_[p_]!='{'&&s_[p_]!='}')r+=s_[p_++];if(r.empty()||r.size()>32767)bad_=true;return r;}
std::vector<Kv> Block(int d,bool close){std::vector<Kv> out;if(d>24){bad_=true;return out;}for(;;){Skip();if(p_>=s_.size()){if(close)bad_=true;break;}if(s_[p_]=='}'){++p_;if(!close)bad_=true;break;}if(++n_>100000){bad_=true;break;}Kv x;x.key=Token();Skip();if(bad_)break;if(p_<s_.size()&&s_[p_]=='{'){++p_;x.children=Block(d+1,true);}else x.value=Token();if(bad_)break;out.push_back(std::move(x));}return out;}
std::string_view s_;size_t p_=0,n_=0;bool bad_=false;};
const Kv* Get(const std::vector<Kv>& v,const char* key){for(const auto& x:v)if(Lower(x.key)==key)return &x;return nullptr;}
std::string Val(const std::vector<Kv>& v,const char* key){auto x=Get(v,key);return x?x->value:std::string{};}

struct Game{std::string id;std::wstring name;fs::path cover,landscape,installedPortrait,installedLandscape,installation,program,fallback;};
struct ScanResult{std::vector<Game> games;bool detected=false;};
fs::path Cover(const fs::path& cache,const std::string& id,bool landscape=false,bool portraitOnly=false){
    if(!Dir(cache))return {};const auto wide=W(id);
    const wchar_t* portrait[]={L"library_600x900.jpg",L"library_600x900.png",L"library_600x900_schinese.jpg",L"library_600x900_schinese.png",L"library_600x900_2x.jpg",L"library_hero.jpg",L"header.jpg"};
    const wchar_t* strictPortrait[]={L"library_600x900.jpg",L"library_600x900.png",L"library_600x900_schinese.jpg",L"library_600x900_schinese.png",L"library_600x900_2x.jpg"};
    const wchar_t* horizontal[]={L"library_hero_schinese.jpg",L"library_hero.jpg",L"library_hero.png",L"library_hero_2x.jpg",L"header.jpg",L"header.png",L"capsule_616x353.jpg",L"library_capsule.jpg"};
    const auto find=[&](const auto& candidates)->fs::path{
        for(const auto* name:candidates){auto p=cache/(wide+L"_"+name);if(File(p))return p;}
        const auto root=cache/wide;if(!Dir(root))return {};
        for(const auto* name:candidates){auto p=root/name;if(File(p))return p;}
        std::error_code e;size_t count=0;
        for(fs::directory_iterator i(root,fs::directory_options::skip_permission_denied,e),end;i!=end&&!e&&count++<64;i.increment(e)){
            const auto sub=i->path();if(!Dir(sub))continue;for(const auto* name:candidates){auto p=sub/name;if(File(p))return p;}
        }
        return {};
    };
    return landscape?find(horizontal):portraitOnly?find(strictPortrait):find(portrait);
}
std::wstring LocalGameName(const Kv& state,const std::string& id){
    // Use only actual names present in the user's local Steam manifest. The
    // standard AppState name is the authoritative fallback, never a guessed
    // translation. Some localized manifests additionally contain these keys.
    for(const auto* key:{"name_schinese","name_zh-cn","name_zh_cn"}){
        const auto localized=W(Val(state.children,key));if(!localized.empty())return localized.substr(0,300);
    }
    if(const auto* names=Get(state.children,"name_localized")){
        const auto localized=W(Val(names->children,"schinese"));if(!localized.empty())return localized.substr(0,300);
    }
    auto title=W(Val(state.children,"name"));
    if(title.empty())title=L"Steam "+W(id);
    if(title.size()>300)title.resize(300);return title;
}

bool IsChild(const fs::path& parent,const fs::path& child){
    auto a=parent.begin(),b=child.begin();
    for(;a!=parent.end();++a,++b)if(b==child.end()||!Same(*a,*b))return false;
    return b!=child.end();
}
fs::path InstalledCover(const fs::path& common,const fs::path& game,bool horizontal){
    std::error_code e;
    const auto base=fs::canonical(common,e);if(e||!Dir(base))return {};
    const auto installation=fs::canonical(game,e);if(e||!Dir(installation)||!IsChild(base,installation))return {};
    // Directly inspect only well-known cover filenames. Never enumerate or
    // recurse through unrelated game textures/assets or user directories.
    const wchar_t* portrait[]={L"library_600x900",L"poster",L"cover",L"gamecover",L"boxart",L"capsule"};
    const wchar_t* landscape[]={L"library_hero",L"header",L"capsule_616x353",L"capsule"};
    const wchar_t* suffixes[]={L".jpg",L".jpeg",L".png",L".webp"};
    const auto find=[&](const auto& names)->fs::path{
        for(const auto* name:names)for(const auto* ext:suffixes){
            const auto p=installation/(std::wstring(name)+ext);
            if(!File(p))continue;
            auto canonical=fs::canonical(p,e);
            if(e||!IsChild(installation,canonical)||!File(canonical)){e.clear();continue;}
            const auto bytes=fs::file_size(canonical,e);
            if(!e&&bytes>0&&bytes<=32*1024*1024)return canonical;
            e.clear();
        }
        return {};
    };
    return horizontal?find(landscape):find(portrait);
}

ScanResult Scan(const std::vector<std::string>& selected,bool automatic,bool large=false){
    ScanResult r;if(!automatic&&selected.empty())return r;const auto installed=Detect();std::vector<fs::path> libraries,roots,caches;
    const auto addUnique=[](std::vector<fs::path>& values,fs::path value,size_t limit){
        if(value.empty()||values.size()>=limit||std::any_of(values.begin(),values.end(),[&](const auto& x){return Same(value,x);}))return;
        values.push_back(std::move(value));
    };
    if(automatic)addUnique(roots,installed,maxFolders);
    else for(const auto& item:selected)addUnique(roots,Root(fs::path(W(item))),maxFolders);
    if(roots.empty())return r;r.detected=true;
    // Manual mappings are exact; only automatic mode extends them from a
    // detected Steam installation. Cache roots are local, canonical
    // library/install paths only, not addresses or user-provided web URLs.
    for(const auto& root:roots)addUnique(libraries,root,64);
    for(const auto& root:roots){
        if(!automatic)continue;
        auto raw=Read(root/L"steamapps"/L"libraryfolders.vdf",2*1024*1024);auto tree=Parser(raw).Parse();
        if(auto rows=Get(tree,"libraryfolders"))for(const auto& row:rows->children){
            const auto path=row.children.empty()?row.value:Val(row.children,"path");
            addUnique(libraries,Root(fs::path(W(path))),64);
        }
    }
    const auto addCache=[&](const fs::path& root){
        if(root.empty())return;const auto cache=root/L"appcache"/L"librarycache";
        if(Dir(cache))addUnique(caches,cache,65);
    };
    for(const auto& root:roots)addCache(root);
    for(const auto& lib:libraries)addCache(lib);
    addCache(installed);
    std::set<std::string> seen;
    for(const auto& lib:libraries){
        const auto folder=lib/L"steamapps";std::error_code e;size_t inspected=0;
        for(fs::directory_iterator i(folder,fs::directory_options::skip_permission_denied,e),end;i!=end&&!e&&inspected++<16384&&r.games.size()<maxGames;i.increment(e)){
            auto name=Lower(i->path().filename().u8string());
            if(name.size()<=16||name.compare(0,12,"appmanifest_")||name.compare(name.size()-4,4,".acf"))continue;
            const auto id=name.substr(12,name.size()-16);if(!Id(id)||seen.count(id))continue;
            auto raw=Read(i->path(),256*1024);auto tree=Parser(raw).Parse();const auto* state=Get(tree,"appstate");
            if(!state||Val(state->children,"appid")!=id)continue;
            const auto dir=W(Val(state->children,"installdir"));
            if(dir.empty()||dir==L"."||dir==L".."||dir.find_first_of(L"\\/:")!=std::wstring::npos||!Dir(folder/L"common"/dir))continue;
            auto title=LocalGameName(*state,id);
            fs::path cover,landscape,installedPortrait,installedLandscape;
            for(const auto& cache:caches){cover=Cover(cache,id,false,large);if(!cover.empty())break;}
            if(large){
                for(const auto& cache:caches){landscape=Cover(cache,id,true);if(!landscape.empty())break;}
                installedPortrait=InstalledCover(folder/L"common",folder/L"common"/dir,false);
                installedLandscape=InstalledCover(folder/L"common",folder/L"common"/dir,true);
            }
            seen.insert(id);r.games.push_back({id,std::move(title),std::move(cover),std::move(landscape),std::move(installedPortrait),std::move(installedLandscape),folder/L"common"/dir,{},{}});
        }
    }
    std::sort(r.games.begin(),r.games.end(),[](const auto& a,const auto& b){return CompareStringOrdinal(a.name.c_str(),-1,b.name.c_str(),-1,TRUE)==CSTR_LESS_THAN;});return r;
}

// Recently completed cover-mode catalog scans are immutable and shared only
// for identical source mappings. Concurrent card instances do not multiply
// disk scans. Manual refresh starts a new result when the old one is ready.
ScanResult CoverCatalog(const std::vector<std::string>& selected,bool automatic,bool force){
    struct Entry{std::shared_future<ScanResult> result;ULONGLONG started=0;};
    static std::mutex mutex;static std::map<std::string,Entry> entries;
    const auto key=Json{{"folders",selected},{"automatic",automatic}}.dump();
    std::shared_future<ScanResult> shared;std::shared_ptr<std::promise<ScanResult>> producer;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it=entries.find(key);const auto now=GetTickCount64();
        if(it!=entries.end()){
            const bool pending=it->second.result.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready;
            if(pending||(!force&&now-it->second.started<45000))shared=it->second.result;
        }
        if(!shared.valid()){
            producer=std::make_shared<std::promise<ScanResult>>();shared=producer->get_future().share();
            if(entries.size()>=8){
                for(auto i=entries.begin();i!=entries.end()&&entries.size()>=8;){
                    if(i->second.result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready)i=entries.erase(i);else ++i;
                }
            }
            if(entries.size()<8||entries.count(key))entries[key]={shared,now};
        }
    }
    if(producer){
        try{producer->set_value(Scan(selected,automatic,true));}
        catch(...){producer->set_value(ScanResult{});}
    }
    try{return shared.get();}catch(...){return {};}
}
// Large, aspect-preserved local Steam art decoded away from the UI thread.
// The original cache file is only read; no downloads, upscaling or writes.
std::shared_ptr<const WidgetBitmap> LargeArt(const fs::path& path){
    if(!File(path))return {};std::error_code e;const auto bytes=fs::file_size(path,e);if(e||bytes>32*1024*1024)return {};
    struct Apartment{
        HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
    } apartment;
    if(FAILED(apartment.result)&&apartment.result!=RPC_E_CHANGED_MODE)return {};
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> convert;UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))||FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||!w||!h||w>8192||h>8192||static_cast<uint64_t>(w)*h>32ull*1024ull*1024ull)return {};
    const UINT longest=std::max(w,h),edge=std::min<UINT>(longest,1600),tw=std::max<UINT>(1,w*edge/longest),th=std::max<UINT>(1,h*edge/longest);
    if(FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(frame.Get(),tw,th,WICBitmapInterpolationModeFant))||
       FAILED(factory->CreateFormatConverter(&convert))||FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return {};
    auto bitmap=std::make_shared<WidgetBitmap>();bitmap->width=tw;bitmap->height=th;bitmap->pixels.resize(static_cast<size_t>(tw)*th);
    if(FAILED(convert->CopyPixels(nullptr,tw*4,tw*th*4,reinterpret_cast<BYTE*>(bitmap->pixels.data()))))return {};
    return bitmap;
}

// Decode local cover pixels on a bounded worker, never from Draw or a
// wheel event. The caller only sees immutable premultiplied pixels.
std::shared_ptr<const WidgetBitmap> Art(const std::wstring& filename,const std::atomic_bool& cancelled,unsigned){
    if(cancelled)return {};const fs::path path(filename);
    if(!File(path))return {};std::error_code e;auto bytes=fs::file_size(path,e);if(e||bytes>32*1024*1024)return {};
    struct Apartment{
        HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
    } apartment;
    if(FAILED(apartment.result)&&apartment.result!=RPC_E_CHANGED_MODE)return {};
    ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICBitmapClipper> clip;ComPtr<IWICBitmapScaler> scaler;ComPtr<IWICFormatConverter> convert;UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)))||
       FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))||FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||!w||!h||w>8192||h>8192||static_cast<uint64_t>(w)*h>32ull*1024ull*1024ull||cancelled)return {};
    constexpr UINT tw=168,th=252;WICRect cut{};cut.Width=static_cast<INT>(std::min(w,std::max<UINT>(1,h*tw/th)));cut.Height=static_cast<INT>(std::min(h,std::max<UINT>(1,w*th/tw)));cut.X=(static_cast<INT>(w)-cut.Width)/2;cut.Y=(static_cast<INT>(h)-cut.Height)/2;
    if(FAILED(factory->CreateBitmapClipper(&clip))||FAILED(clip->Initialize(frame.Get(),&cut))||FAILED(factory->CreateBitmapScaler(&scaler))||FAILED(scaler->Initialize(clip.Get(),tw,th,WICBitmapInterpolationModeFant))||FAILED(factory->CreateFormatConverter(&convert))||FAILED(convert->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))||cancelled)return {};
    auto bitmap=std::make_shared<WidgetBitmap>();bitmap->width=tw;bitmap->height=th;bitmap->pixels.resize(tw*th);
    if(FAILED(convert->CopyPixels(nullptr,tw*4,tw*th*4,reinterpret_cast<BYTE*>(bitmap->pixels.data())))||cancelled)return {};
    // Bake a small antialiased rounded alpha mask once on the worker.
    // During animation the cached thumbnail then needs only DrawBitmap,
    // not a fresh D2D bitmap brush and rounded geometry each frame.
    constexpr int radius=11;
    for(int y=0;y<radius;++y)for(int x=0;x<radius;++x){
        const float dx=radius-x-.5f,dy=radius-y-.5f;
        const float a=std::clamp(radius+.5f-std::sqrt(dx*dx+dy*dy),0.f,1.f);
        if(a>=1.f)continue;
        for(const unsigned py:{static_cast<unsigned>(y),th-1u-static_cast<unsigned>(y)})
            for(const unsigned px:{static_cast<unsigned>(x),tw-1u-static_cast<unsigned>(x)}){
                auto& pixel=bitmap->pixels[py*tw+px];uint32_t masked=0;
                for(unsigned shift=0;shift<32;shift+=8)masked|=static_cast<uint32_t>(std::lround(((pixel>>shift)&255u)*a))<<shift;
                pixel=masked;
            }
    }
    return bitmap;
}

bool Inside(WidgetRect r,float x,float y){return r.width>0&&r.height>0&&x>=r.x&&y>=r.y&&x<r.x+r.width&&y<r.y+r.height;}
void Rim(WidgetCanvas& c,WidgetRect r,float alpha){
    namespace outline=platform::windows::selection_outline;
    const auto style=outline::Get();
    if(style.mode==outline::Mode::Off)return;
    c.Outline(r,7,style.colorA,style.mode==outline::Mode::Solid?style.colorA:style.colorB,alpha,1.3f);
}
fs::path Pick(HWND owner,bool library=false){
    ComPtr<IFileOpenDialog> d;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&d))))return {};
    DWORD o=0;d->GetOptions(&o);d->SetOptions(o|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);d->SetTitle(library?L"\u9009\u62e9\u672c\u5730\u6e38\u620f\u6587\u4ef6\u5939":L"\u9009\u62e9 Steam \u6e38\u620f\u5e93\u6587\u4ef6\u5939");
    ComPtr<IShellItem> item;PWSTR p=nullptr;if(FAILED(d->Show(owner))||FAILED(d->GetResult(&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&p)))return {};fs::path result(p);CoTaskMemFree(p);return result;
}

fs::path PickImage(HWND owner){
    ComPtr<IFileOpenDialog> d;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&d))))return {};
    DWORD o=0;d->GetOptions(&o);d->SetOptions(o|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_FILEMUSTEXIST);
    const COMDLG_FILTERSPEC types[]={{L"\u56fe\u7247",L"*.jpg;*.jpeg;*.png;*.webp;*.bmp;*.gif;*.tif;*.tiff"}};
    d->SetFileTypes(1,types);d->SetTitle(L"\u9009\u62e9\u672c\u5730\u6e38\u620f\u5c01\u9762");
    ComPtr<IShellItem> item;PWSTR p=nullptr;
    if(FAILED(d->Show(owner))||FAILED(d->GetResult(&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&p)))return {};
    fs::path result(p);CoTaskMemFree(p);return result;
}
fs::path ValidImage(const fs::path& p){
    if(!File(p))return {};std::error_code e;
    auto canonical=fs::canonical(p,e);if(e||!File(canonical))return {};
    const auto ext=Lower(canonical.extension().u8string());
    if(ext!=".jpg"&&ext!=".jpeg"&&ext!=".png"&&ext!=".webp"&&ext!=".bmp"&&ext!=".gif"&&ext!=".tif"&&ext!=".tiff")return {};
    const auto bytes=fs::file_size(canonical,e);
    return !e&&bytes>0&&bytes<=32*1024*1024?canonical:fs::path{};
}

// The local program is selected explicitly by the user; never crawl an
// arbitrary drive and never execute a shortcut while discovering artwork.
fs::path ValidProgramPath(const fs::path& p){
    const auto raw=p.native();
    if(raw.size()>32760||!LocalSyntax(p)||raw.find(L'\0')!=std::wstring::npos||raw.find(L':',2)!=std::wstring::npos||!File(p))return {};
    std::error_code e;const auto path=fs::canonical(p,e);
    if(e||!File(path))return {};
    const auto ext=Lower(path.extension().u8string());
    return ext==".exe"||ext==".lnk"?path:fs::path{};
}
struct ProgramInfo{fs::path launch,exe;};
ProgramInfo ResolveProgram(const fs::path& chosen){
    auto launch=ValidProgramPath(chosen);if(launch.empty())return {};
    if(Lower(launch.extension().u8string())==".exe")return {launch,launch};
    ComPtr<IShellLinkW> link;ComPtr<IPersistFile> persist;wchar_t target[32768]{};
    if(FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))||
       FAILED(link.As(&persist))||FAILED(persist->Load(launch.c_str(),STGM_READ))||
       FAILED(link->GetPath(target,32768,nullptr,SLGP_RAWPATH)))return {};
    // GetPath only: Resolve could search the network or prompt the shell.
    const auto exe=ValidProgramPath(fs::path(target));
    if(exe.empty()||Lower(exe.extension().u8string())!=".exe")return {};
    return {launch,exe};
}
fs::path PickProgram(HWND owner){
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    DWORD options=0;
    if(FAILED(dialog->GetOptions(&options))||
       FAILED(dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR|FOS_NODEREFERENCELINKS)))return {};
    const COMDLG_FILTERSPEC types[]={{L"\u6e38\u620f\u542f\u52a8\u7a0b\u5e8f",L"*.exe;*.lnk"},{L"\u7a0b\u5e8f",L"*.exe"},{L"\u5feb\u6377\u65b9\u5f0f",L"*.lnk"}};
    if(FAILED(dialog->SetFileTypes(3,types)))return {};
    dialog->SetTitle(L"\u9009\u62e9\u6e38\u620f\u542f\u52a8\u7a0b\u5e8f");
    ComPtr<IShellItem> item;PWSTR value=nullptr;
    if(FAILED(dialog->Show(owner))||FAILED(dialog->GetResult(&item))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&value)))return {};
    const fs::path path(value);CoTaskMemFree(value);return path;
}
// Never walk an entire drive for artwork or include arbitrary textures.
// Only named launcher directories and named artwork locations are considered.
bool LaunchDirectory(const fs::path& directory){
    const auto name=Lower(directory.filename().u8string());
    return name=="binaries"||name=="win64"||name=="win32"||name=="bin"||name=="x64"||name=="x86"||name=="deploy"||name=="launcher"||name=="client";
}
std::vector<fs::path> ProgramDirectories(const ProgramInfo& program,bool includeShortcut=true){
    std::vector<fs::path> result;
    const auto add=[&](const fs::path& p){if(!p.empty()&&p!=p.root_path()&&std::none_of(result.begin(),result.end(),[&](const auto& x){return Same(x,p);}))result.push_back(p);};
    auto directory=program.exe.parent_path();
    for(unsigned depth=0;depth<6&&!directory.empty()&&directory!=directory.root_path();++depth){
        add(directory);if(!LaunchDirectory(directory))break;directory=directory.parent_path();
    }
    if(includeShortcut)add(program.launch.parent_path());return result;
}
fs::path GameProgramFolder(const fs::path& launch){
    const auto program=ResolveProgram(launch);
    const auto dirs=ProgramDirectories(program,false);
    return dirs.empty()?fs::path{}:canvas_location::LocalExisting(dirs.back(),true);
}
fs::path GameFolder(const Game& game){
    return !game.program.empty()?GameProgramFolder(game.program):canvas_location::LocalExisting(game.installation,true);
}
bool WritableGameFolder(const fs::path& folder){
    if(folder.empty()||folder==folder.root_path()||!Dir(folder))return false;
    std::error_code e;const auto canonical=fs::canonical(folder,e);if(e||!Same(canonical,folder))return false;
    wchar_t windows[32768]{};const auto n=GetWindowsDirectoryW(windows,32768);
    if(!n||n>=32768)return false;
    const auto system=fs::canonical(windows,e);if(e||Same(system,folder)||IsChild(system,folder))return false;
    return true;
}
bool SameOpenedParent(HANDLE file,const fs::path& folder){
    wchar_t path[32768]{};const DWORD n=GetFinalPathNameByHandleW(file,path,32768,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
    if(!n||n>=32768)return false;std::wstring real(path,n);
    if(real.rfind(L"\\\\?\\UNC\\",0)==0)return false;
    if(real.rfind(L"\\\\?\\",0)==0)real.erase(0,4);
    return Same(fs::path(real).parent_path(),folder);
}
fs::path PersistOnlinePoster(const fs::path& folder,const std::string& appId,std::string_view bytes,const online_game_cover::CancelSignal& cancel,bool landscape,bool uniqueOnly=false){
    if(!WritableGameFolder(folder)||!online_game_cover::ValidCandidateId(appId)||bytes.empty()||bytes.size()>4*1024*1024||cancel.Cancelled())return {};
    // Reserved filenames are intentionally *not* recognized by the automatic
    // cover scanner; restoring default only drops the override reference.
    // Never overwrite a pre-existing file, even an older downloaded poster.
    const auto stem=L"ayu-cover-"+W(appId)+(landscape?L"-landscape":L"");
    const auto extension=bytes.size()>=8&&bytes.substr(0,8)==std::string_view("\x89PNG\r\n\x1a\n",8)?L".png":L".jpg";
    for(unsigned suffix=0;suffix<32&&!cancel.Cancelled();++suffix){
        const auto path=folder/(stem+(suffix?L"-"+std::to_wstring(suffix):L"")+extension);
        if(path.native().size()>32760||U(path.native()).size()>maxFolderBytes)return {};
        if(GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES){
            std::error_code e;const auto canonical=fs::canonical(path,e);
            if(!uniqueOnly&&!e&&Same(canonical.parent_path(),folder)&&File(canonical)&&Read(canonical,4*1024*1024)==bytes)return canonical;
            continue;
        }
        const HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE){if(GetLastError()==ERROR_FILE_EXISTS||GetLastError()==ERROR_ALREADY_EXISTS)continue;return {};}
        bool ok=SameOpenedParent(file,folder)&&!cancel.Cancelled();
        DWORD written=0;if(ok)ok=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file)&&!cancel.Cancelled();
        if(!ok){FILE_DISPOSITION_INFO remove{TRUE};SetFileInformationByHandle(file,FileDispositionInfo,&remove,sizeof(remove));}
        CloseHandle(file);
        if(!ok)return {};
        return path;
    }
    return {};
}
fs::path OnlineDownloadsDirectory(const std::wstring& fixture={}){
    if(!fixture.empty())return canvas_location::LocalExisting(fs::path(fixture),true);
    PWSTR known=nullptr;
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_DEFAULT,nullptr,&known))||!known){if(known)CoTaskMemFree(known);return {};}
    const fs::path path(known);CoTaskMemFree(known);return canvas_location::LocalExisting(path,true);
}
bool RevealDownloadedPoster(HWND owner,const fs::path& requested,const std::function<void(const std::wstring&)>& test){
    const auto file=canvas_location::LocalExisting(requested,false);
    if(file.empty()||!Same(file,requested))return false;
    const auto folder=canvas_location::LocalExisting(file.parent_path(),true);
    if(folder.empty())return false;
    if(test)return canvas_location::Open(owner,folder,test);
    // PIDL selects the verified local image in Explorer, never executes it
    // and never builds a command line from an untrusted path.
    if(PIDLIST_ABSOLUTE item=ILCreateFromPathW(file.c_str())){
        const auto opened=SHOpenFolderAndSelectItems(item,0,nullptr,0);ILFree(item);
        if(SUCCEEDED(opened))return true;
    }
    return canvas_location::Open(owner,folder);
}
std::wstring ProgramTitle(const ProgramInfo& program){
    auto title=program.launch.stem().native();
    const auto stem=Lower(fs::path(title).stem().u8string());
    if(stem=="launcher"||stem=="launch"||stem=="game"||stem=="start"||stem=="client"){
        DWORD ignored=0;const DWORD bytes=GetFileVersionInfoSizeW(program.exe.c_str(),&ignored);
        if(bytes>0&&bytes<=1024*1024){
            std::vector<unsigned char> data(bytes);
            if(GetFileVersionInfoW(program.exe.c_str(),0,bytes,data.data())){
                struct Language{WORD lang,code;};Language* languages=nullptr;UINT count=0;
                if(VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",reinterpret_cast<void**>(&languages),&count)&&languages&&count>=sizeof(Language)){
                    for(size_t n=0;n<std::min<size_t>(count/sizeof(Language),16);++n){
                        for(const auto* field:{L"ProductName",L"FileDescription"}){
                            wchar_t query[100]{};
                            swprintf_s(query,L"\\StringFileInfo\\%04x%04x\\%ls",static_cast<unsigned>(languages[n].lang),static_cast<unsigned>(languages[n].code),field);
                            wchar_t* value=nullptr;UINT length=0;
                            if(VerQueryValueW(data.data(),query,reinterpret_cast<void**>(&value),&length)&&value&&length>1&&length<=301){
                                std::wstring candidate(value,length-1);
                                if(candidate.find_first_of(L"\\/:*?\"<>|")==std::wstring::npos&&!std::any_of(candidate.begin(),candidate.end(),[](wchar_t ch){return ch<0x20||ch==0x7f;})&&!candidate.empty()){
                                    const auto lowered=Lower(U(candidate));
                                    if(lowered!="launcher"&&lowered!="game"&&lowered!="client")return candidate;
                                }
                            }
                        }
                    }
                }
            }
        }
        const auto directories=ProgramDirectories(program);
        if(!directories.empty()){
            auto directory=program.exe.parent_path();
            while(LaunchDirectory(directory)&&directory!=directory.root_path())directory=directory.parent_path();
            if(!directory.filename().empty())title=directory.filename().native();
        }
    }
    if(title.size()>300)title.resize(300);return title;
}
fs::path ProgramCover(const ProgramInfo& program,bool horizontal){
    if(program.exe.empty())return {};
    const wchar_t* suffixes[]={L".jpg",L".jpeg",L".png",L".webp",L".bmp"};
    const wchar_t* portrait[]={L"library_600x900",L"poster",L"cover",L"gamecover",L"boxart",L"capsule",L"portrait",L"cover_portrait"};
    const wchar_t* landscape[]={L"library_hero",L"header",L"capsule_616x353",L"capsule",L"landscape",L"cover_landscape",L"banner"};
    const auto actualRoots=ProgramDirectories(program,false);const auto roots=ProgramDirectories(program);const auto title=ProgramTitle(program);
    const auto tryDir=[&](const fs::path& directory,const fs::path& root)->fs::path{
        if(!Dir(directory))return {};
        std::error_code ec;const auto actual=fs::canonical(directory,ec);
        if(ec||(!Same(root,actual)&&!IsChild(root,actual)))return {};
        const auto find=[&](const std::wstring& name)->fs::path{
            // Online posters are explicit override references only, even
            // if a selected game's unusual title/stem matches this prefix.
            if(name.empty()||Lower(U(name)).rfind("ayu-cover-",0)==0)return {};
            for(const auto* ext:suffixes){const auto image=ValidImage(actual/(name+ext));if(!image.empty()&&IsChild(root,image))return image;}
            return {};
        };
        const bool actualGameDirectory=std::any_of(actualRoots.begin(),actualRoots.end(),[&](const auto& p){return Same(root,p);});
        if(!actualGameDirectory){
            // A shortcut may reside on the desktop or in another shared
            // folder; a generic cover there could belong to a different game.
            if(!horizontal)for(const auto& name:{program.launch.stem().native(),title}){
                const auto stem=Lower(fs::path(name).stem().u8string());
                if(stem=="launcher"||stem=="launch"||stem=="game"||stem=="client"||stem=="start")continue;
                auto image=find(name);if(!image.empty())return image;
            }
            return {};
        }
        if(horizontal){for(const auto* name:landscape){auto image=find(name);if(!image.empty())return image;}}
        else{
            for(const auto* name:portrait){auto image=find(name);if(!image.empty())return image;}
            for(const auto& stem:{program.exe.stem().native(),program.launch.stem().native(),root.filename().native(),title}){auto image=find(stem);if(!image.empty())return image;}
        }
        return {};
    };
    for(const auto& directory:roots){
        std::error_code ec;const auto root=fs::canonical(directory,ec);if(ec||!Dir(root))continue;
        auto image=tryDir(root,root);if(!image.empty())return image;
        for(const auto* sub:{L"artwork",L"covers",L"cover",L"posters",L"poster",L"images",L"assets",L"media"}){
            image=tryDir(root/sub,root);if(!image.empty())return image;
        }
    }
    return {};
}
std::string ExplicitProgramSteamId(const ProgramInfo& program){
    for(const auto& d:ProgramDirectories(program,false)){
        auto id=Read(d/L"steam_appid.txt",32);
        while(!id.empty()&&static_cast<unsigned char>(id.back())<=32)id.pop_back();
        while(!id.empty()&&static_cast<unsigned char>(id.front())<=32)id.erase(id.begin());
        if(Id(id))return id;
    }
    return {};
}
fs::path ExplicitProgramSteamCover(const ProgramInfo& program,const std::vector<std::string>& folders,bool horizontal){
    const auto id=ExplicitProgramSteamId(program);if(id.empty())return {};
    std::vector<fs::path> roots{Detect()};for(const auto& path:folders)roots.push_back(Root(fs::path(W(path))));
    for(const auto& root:roots){
        if(root.empty())continue;
        const auto path=Cover(root/L"appcache"/L"librarycache",id,horizontal,!horizontal);
        if(!path.empty())return path;
    }
    return {};
}
const Game* ProgramSteamMatch(const ProgramInfo& program,const std::vector<Game>& games){
    if(program.exe.empty())return nullptr;
    for(const auto& g:games){
        if(!Id(g.id)||g.installation.empty())continue;
        std::error_code ec;const auto installation=fs::canonical(g.installation,ec);
        if(!ec&&IsChild(installation,program.exe))return &g;
    }
    // Only the app ID from the actual game installation may identify a
    // Steam game, never a similarly named launcher or a shortcut directory.
    const auto id=ExplicitProgramSteamId(program);
    if(!id.empty())for(const auto& game:games)if(game.id==id)return &game;
    return nullptr;
}
bool ImportCandidate(const fs::path& path){
    const auto ext=Lower(path.extension().u8string());if(ext!=".exe"&&ext!=".lnk")return false;
    const auto stem=Lower(path.stem().u8string());
    for(const auto* token:{"unins","uninstall","update","updater","setup","install","crash","reporter","helper","repair","redist","vc_redist","dxsetup","benchmark","diagnostic","config","tool","anti-cheat","anticheat","easyanticheat","battleye","bootstrap","service"})
        if(stem.find(token)!=std::string::npos)return false;
    return true;
}
struct ImportResult{std::vector<fs::path> programs;unsigned skipped=0;bool incomplete=false;};
ImportResult ImportPrograms(const fs::path& selected){
    ImportResult result;std::error_code ec;
    if(!Dir(selected))return result;
    const auto root=fs::canonical(selected,ec);
    if(ec||root==root.root_path()||!Dir(root))return result;
    const auto safeDir=[&](const fs::path& p){
        std::error_code e;const auto a=fs::canonical(p,e);
        return !e&&Dir(a)&&(Same(root,a)||IsChild(root,a));
    };
    size_t remaining=16384;
    const auto collect=[&](const fs::path& game){
        std::vector<fs::path> queue{game};std::vector<ProgramInfo> candidates;
        if(!remaining){result.incomplete=true;return;}
        for(size_t n=0;n<queue.size()&&n<18;++n){
            std::error_code e;size_t count=0;
            for(fs::directory_iterator i(queue[n],fs::directory_options::skip_permission_denied,e),end;i!=end&&!e;i.increment(e)){
                if(!remaining||count++>=1024){result.incomplete=true;return;}
                --remaining;const auto p=i->path();
                if(LaunchDirectory(p)&&safeDir(p)&&queue.size()<18){queue.push_back(p);continue;}
                if(!ImportCandidate(p))continue;
                auto info=ResolveProgram(p);
                if(info.exe.empty()||!IsChild(root,info.exe)||!IsChild(root,info.launch)||!ImportCandidate(info.exe))continue;
                // A shortcut and its identical target are one candidate;
                // prefer the shortcut, which retains game arguments.
                const auto old=std::find_if(candidates.begin(),candidates.end(),[&](const auto& v){return Same(v.exe,info.exe);});
                if(old==candidates.end())candidates.push_back(std::move(info));
                else if(Lower(info.launch.extension().u8string())==".lnk")*old=std::move(info);
                if(candidates.size()>16)break;
            }
        }
        // Distinct EXEs may be different games, editions, or utilities.
        // Never pick one on a filename hunch; leave it to manual selection.
        if(candidates.size()!=1){if(!candidates.empty())++result.skipped;return;}
        const auto& path=candidates.front().launch;
        if(std::none_of(result.programs.begin(),result.programs.end(),[&](const auto& p){return Same(p,path);}))result.programs.push_back(path);
    };
    collect(root);const auto topLevel=result.programs;result.programs.clear();
    size_t count=0;ec.clear();
    for(fs::directory_iterator i(root,fs::directory_options::skip_permission_denied,ec),end;i!=end&&!ec;i.increment(ec)){
        if(!remaining||count++>=512||result.programs.size()>=maxLocalPrograms){result.incomplete=true;break;}
        --remaining;const auto child=i->path();const auto name=Lower(child.filename().u8string());
        if(!LaunchDirectory(child)&&name!="assets"&&name!="images"&&name!="engine"&&name!="localdata"&&name!="data"&&name!="packages"&&name!="package"&&name!="resources"&&name!="logs"&&name!="saved"&&name!="cache"&&name!="userdata"&&safeDir(child))collect(child);
    }
    // If the selected folder looks like a collection, do not add its
    // umbrella launcher as a separate game. Choosing that folder directly
    // is safe only when no child game was confidently identified.
    if(result.programs.empty())result.programs=topLevel;
    else if(!topLevel.empty())++result.skipped;
    if(result.incomplete)++result.skipped;
    return result;
}

class Steam final:public CanvasFeature{
public:
    Steam(std::string p,bool coverOnly=false,std::function<void(const std::string&)> launch={},std::function<std::wstring(HWND)> picker={},std::function<std::wstring(HWND)> programPicker={},std::function<std::wstring(HWND)> folderPicker={},online_game_cover::Transport onlineTransport={},bool failGameWriteForTest=false,std::wstring downloadsForTest={}):path_(p.empty()?std::string{}:std::move(p)+(coverOnly?".gamecover":".games")),singleCover_(coverOnly),launchOverride_(std::move(launch)),pickOverride_(std::move(picker)),programPickOverride_(std::move(programPicker)),folderPickOverride_(std::move(folderPicker)),onlineTransport_(std::move(onlineTransport)),failGameWriteForTest_(failGameWriteForTest),downloadsForTest_(std::move(downloadsForTest)){Load();}
    ~Steam()override{
        if(onlineCancel_)onlineCancel_->Cancel();
        if(onlineFuture_.valid())onlineFuture_.wait();

        if(thumbCancel_)thumbCancel_->Cancel();if(thumbFuture_.valid())thumbFuture_.wait();
        artCache_.Stop();
        if(hwnd_)motionFrames_.Stop();
        if(scanWindow_){KillTimer(scanWindow_,pollTimer);KillTimer(scanWindow_,coverTimer);DestroyWindow(scanWindow_);scanWindow_=nullptr;}
        if(scan_.valid())scan_.wait();
        if(coverFuture_.valid())coverFuture_.wait();
    }
    void Running(HWND h,bool on)override{
        if(on){hwnd_=h;if(!scan_.valid()&&!loaded_)Begin();else Paint();}
        else{
            if(hwnd_){motionFrames_.Stop();if(GetCapture()==hwnd_)ReleaseCapture();}
            hwnd_=nullptr;ResetInteraction();artCache_.Suspend();artWanted_.clear();artDirty_=false;if(singleCover_)ClearCover();
        }
    }
    void Visible(bool on)override{
        visible_=on;
        if(!on){ResetInteraction();if(hwnd_)motionFrames_.Stop();artCache_.Suspend();artWanted_.clear();artDirty_=false;}
        else Paint();
    }

    bool InteractiveAt(float x,float y)override{return singleCover_?Inside(coverHit_,x,y):Hit(x,y)>=0;}
    bool DragBodyAt(float x,float y)override{
        // A normal drag moves the desktop widget; Alt+drag remains the
        // deliberate shortcut for rearranging poster order on the desktop.
        return singleCover_?(ResizeEdgesAt(x,y)==0&&Inside(coverHit_,x,y)):(ResizeEdgesAt(x,y)==0&&Hit(x,y)>=0&&(GetKeyState(VK_MENU)&0x8000)==0);
    }
    uint32_t HoverScope()const{return host_.hoverScope?host_.hoverScope:singleCover_?platform::windows::glass_scope::CanvasGameCover:platform::windows::glass_scope::CanvasSteam;}
    unsigned ResizeEdgesAt(float x,float y)override{
        if(host_.locked&&host_.locked())return 0;
        constexpr float reach=7.f;unsigned horizontal=0,vertical=0;
        if(singleCover_){
            if(!coverMediaBounds_)return 0;
            const auto r=*coverMediaBounds_;
            const bool across=x>=r.x-reach&&x<=r.x+r.width+reach;
            const bool along=y>=r.y-reach&&y<=r.y+r.height+reach;
            if(along&&std::abs(x-r.x)<=reach)horizontal=1;
            else if(along&&std::abs(x-(r.x+r.width))<=reach)horizontal=2;
            if(across&&std::abs(y-r.y)<=reach)vertical=4;
            else if(across&&std::abs(y-(r.y+r.height))<=reach)vertical=8;
            // With a large custom radius the visible diagonal corner can
            // be farther than 7 DIP from both straight edges. Accept the
            // actually drawn arc, without filling its transparent cutout.
            const float radius=coverRadius_;
            if(radius>reach){
                const float left=r.x+radius,right=r.x+r.width-radius;
                const float top=r.y+radius,bottom=r.y+r.height-radius;
                const float horizontalArc=x<left?left-x:x>right?x-right:0.f;
                const float verticalArc=y<top?top-y:y>bottom?y-bottom:0.f;
                if(horizontalArc>radius*.35f&&verticalArc>radius*.35f&&
                    std::abs(std::hypot(horizontalArc,verticalArc)-radius)<=reach){
                    horizontal=x<left?1u:2u;vertical=y<top?4u:8u;
                }
            }
            return horizontal|vertical;
        }
        if(!wallMediaBounds_)return 0;
        const auto wall=*wallMediaBounds_;
        for(const auto& card:cards_){
            const auto r=VisiblePoster(card);if(r.width<=0||r.height<=0)continue;
            const bool across=x>=r.x-reach&&x<=r.x+r.width+reach;
            const bool along=y>=r.y-reach&&y<=r.y+r.height+reach;
            if(across&&card.row==wallFirstVisibleRow_&&std::abs(y-r.y)<=reach)vertical=4;
            if(across&&card.row==wallLastVisibleRow_&&std::abs(y-(r.y+r.height))<=reach)vertical=8;
            if(along&&std::abs(r.x-wall.x)<.5f&&std::abs(x-r.x)<=reach)horizontal=1;
            if(along&&std::abs((r.x+r.width)-(wall.x+wall.width))<.5f&&std::abs(x-(r.x+r.width))<=reach)horizontal=2;
        }
        return horizontal|vertical;
    }
    std::optional<WidgetRect> ResizeGuideBounds()override{return singleCover_?coverMediaBounds_:wallMediaBounds_;}
    void Draw(WidgetCanvas& c,float w,float h)override{
        if(w<30||h<30)return;
        if(singleCover_){DrawSingle(c,w,h);return;}
        const int cols=std::clamp(static_cast<int>((w-16)/92),1,8);
        constexpr float gap=7,margin=8,titleSpace=22;
        const float available=std::max(22.f,h-2*margin),cellWidth=(w-2*margin-(cols-1)*gap)/cols;
        if(shownDirty_){shown_.clear();positions_.assign(games_.size(),-1);
        for(size_t i=0;i<games_.size();++i)if(!hidden_.count(games_[i].id)){positions_[i]=static_cast<int>(shown_.size());shown_.push_back(static_cast<int>(i));}shownDirty_=false;}
        const int capacityRows=std::clamp(static_cast<int>(available/(cellWidth*1.5f+28)),1,4);
        const int neededRows=std::max(1,static_cast<int>((shown_.size()+static_cast<size_t>(cols)-1)/static_cast<size_t>(cols)));
        const int rows=std::min(capacityRows,neededRows);
        const float bodySpace=std::max(18.f,(available-(rows-1)*gap)/rows-titleSpace);
        // Reserve actual vertical headroom for Dock-style growth, rather
        // than enlarging the desktop HWND or clipping magnified posters.
        const float reserveScale=rows==1?1.32f:1.25f;
        const float maxScale=hover_settings::ItemScale(HoverScope(),reserveScale);
        // Changing hover strength does not resize the resting posters or
        // alter scroll stride / viewport; the original capacity remains.
        const float cardW=std::max(20.f,std::min(rows==1?std::max(20.f,w-2*margin):cellWidth,bodySpace/reserveScale/1.5f));
        const float cardH=std::max(18.f,std::min(cardW*1.5f,bodySpace/reserveScale));
        const int columns=std::max(1,static_cast<int>((shown_.size()+static_cast<size_t>(rows)-1)/static_cast<size_t>(rows)));
        const float stride=cardW+gap;
        if(gridRows_!=rows||gridColumns_!=columns){
            gridRows_=rows;gridColumns_=columns;rowOffset_=rowTarget_=0;rowVelocity_=0;rowStride_=0;rowScrolling_=false;
            anchorGame_=hover_=pointerRow_=-1;pointerTracked_=false;lastWheel_=0;lastWallTick_=0;motion_.clear();scales_.clear();rowAnchors_.assign(static_cast<size_t>(rows),0);rowShifts_.assign(static_cast<size_t>(rows),{});
        }
        if(rowStride_>0&&std::abs(rowStride_-stride)>.1f){
            const float ratio=stride/rowStride_;rowOffset_*=ratio;rowTarget_*=ratio;rowVelocity_*=ratio;anchorRest_*=ratio;
            for(auto& anchor:rowAnchors_)anchor*=ratio;for(auto& shift:rowShifts_){shift.value*=ratio;shift.velocity*=ratio;}
        }
        rowStride_=stride;rowCardWidth_=cardW;rowCardHeight_=cardH;rowViewport_=std::max(1.f,w-2*margin);const bool hoverStrengthChanged=wallMaxScale_!=maxScale;wallMaxScale_=maxScale;
        if(hoverStrengthChanged&&pointerTracked_)Animate();
        wallRowPitch_=bodySpace+titleSpace+gap;wallBodySpace_=bodySpace;
        const float content=static_cast<float>(columns)*stride-gap;
        rowMax_=std::max(0.f,content-rowViewport_);rowOffset_=std::clamp(rowOffset_,0.f,rowMax_);rowTarget_=std::clamp(rowTarget_,0.f,rowMax_);
        cards_.clear();wallMediaBounds_.reset();
        if(!hover_settings::Get(HoverScope()).item){scales_.clear();for(auto& shift:rowShifts_)shift={};}
        if(shown_.empty()){
            rowOffset_=rowTarget_=rowMax_=rowVelocity_=0;rowScrolling_=false;
            const float x=w*.5f-17,y=h*.5f-17;
            c.Rounded({x,y,34,34},9,0x57728a,.16f);
            c.Rounded({x+7,y+7,9,14},2,0xffffff,.24f);
            c.Rounded({x+18,y+7,9,14},2,0xffffff,.24f);
            c.Rounded({x+7,y+24,20,3},1.5f,0xffffff,.26f);
            PrepareArt();return;
        }
        // Every row is a continuous horizontal strip, with the same persistent
        // row-major order. Magnified cards consume real horizontal space;
        // spring offsets keep the selected/rest pointer anchor stable while
        // neighboring widths expand and retract.
        const float base=margin+std::max(0.f,(rowViewport_-content)*.5f)-rowOffset_;
        for(int row=0;row<rows;++row){
            const size_t first=static_cast<size_t>(row)*static_cast<size_t>(columns);
            if(first>=shown_.size())break;
            const size_t count=std::min(static_cast<size_t>(columns),shown_.size()-first);
            float x=base-rowShifts_[static_cast<size_t>(row)].value;
            // Only nearby cards need layout. Jump over the long resting
            // prefix and account exactly for the handful of spring scales.
            const size_t firstCol=std::min(count,static_cast<size_t>(std::max(0,static_cast<int>((margin-x)/stride)-4)));
            x+=static_cast<float>(firstCol)*stride;
            for(const auto& current:scales_){
                const int index=current.first;
                if(index<0||static_cast<size_t>(index)>=positions_.size())continue;
                const int pos=positions_[static_cast<size_t>(index)];
                if(pos>=0&&static_cast<size_t>(pos)>=first&&static_cast<size_t>(pos)<first+firstCol)
                    x+=(current.second.value-1.f)*cardW;
            }
            for(size_t col=firstCol;col<count;++col){
                const int index=shown_[first+col];const float scale=ScaleOf(index);
                const float width=cardW*scale,height=cardH*scale;
                const float y=margin+static_cast<float>(row)*wallRowPitch_+bodySpace-height;
                if(x>w-margin+4)break;
                if(x+width>=margin-4)cards_.push_back({index,{x,y,width,height},row,static_cast<int>(col)});
                x+=width+gap;
            }
        }
        ComputeWallMediaBounds();
        if(remapPointer_){remapPointer_=false;if(pointerTracked_){AnchorPointer(pointerX_,pointerY_);Animate();}}
        if(pointerTracked_){
            const int next=rowScrolling_&&anchorGame_>=0?anchorGame_:Hit(pointerX_,pointerY_);
            if(next!=hover_){hover_=next;Animate();}
        }
        if(!hover_settings::Get(HoverScope()).item)StaticHover();
        PrepareArt();
        if(c.PushClip({margin,0,std::max(0.f,w-2*margin),h})){
            for(const auto& card:cards_)if(card.index!=hover_)DrawCard(c,card);
            for(const auto& card:cards_)if(card.index==hover_)DrawCard(c,card);
            c.PopClip();
        }
        if(motion_.size()>64){
            std::set<int> keep;for(const auto& card:cards_)keep.insert(card.index);
            for(auto i=motion_.begin();i!=motion_.end();)if(!keep.count(i->first))i=motion_.erase(i);else ++i;
        }
    }

    std::optional<LRESULT> Event(HWND h,UINT msg,WPARAM w,LPARAM l)override{
        if(singleCover_)return CoverEvent(h,msg,w,l);
        const float ratio=96.f/std::max(96u,GetDpiForWindow(h));
        const float x=GET_X_LPARAM(l)*ratio,y=GET_Y_LPARAM(l)*ratio;
        if(msg==WM_TIMER&&w==motionTimer){const auto frameDone=motionFrames_.FinishFrame();if(motionTimerActive_&&visible_)Tick();return 0;}
        if(msg==WM_MOUSEMOVE){
            // Moving onto an idle resize band should not start a lens that
            // shifts the very edge the user is trying to grab. Retain an
            // existing hover until the pointer leaves its resize band.
            if(down_<0&&!rowScrolling_&&ResizeEdgesAt(x,y)){pointerTracked_=false;return {};}
            const bool moved=!pointerTracked_||std::hypot(x-pointerX_,y-pointerY_)>1.f;
            pointerTracked_=true;pointerX_=x;pointerY_=y;
            if(moved&&down_<0){
                if(rowScrolling_)anchorGame_=-1;
                AnchorPointer(x,y);Animate();
            }
            const int i=rowScrolling_&&anchorGame_>=0?anchorGame_:Hit(x,y);
            if(i!=hover_){hover_=i;Animate();Paint();}
            if(down_>=0&&GetCapture()==h){
                if(std::hypot(x-startX_,y-startY_)>5)drag_=true;
                if(drag_&&over_!=i){over_=i;Paint();}
                return 0;
            }
        }
        if(msg==WM_MOUSELEAVE){pointerTracked_=false;pointerRow_=-1;anchorGame_=-1;hover_=-1;Animate();if(!hover_settings::Get(HoverScope()).item)Paint();}
        if(msg==WM_MOUSEWHEEL||msg==WM_MOUSEHWHEEL){
            const int delta=GET_WHEEL_DELTA_WPARAM(w);
            if(delta){
                POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                if(ScreenToClient(h,&pt)){
                    const float px=static_cast<float>(pt.x)*ratio,py=static_cast<float>(pt.y)*ratio;
                    const bool moved=!pointerTracked_||std::hypot(px-pointerX_,py-pointerY_)>1.f;
                    pointerX_=px;pointerY_=py;
                    pointerTracked_=px>=8&&px<8+rowViewport_&&py>=0;
                    if(pointerTracked_&&(moved||pointerRow_<0))AnchorPointer(px,py);
                    else if(!pointerTracked_){pointerRow_=-1;anchorGame_=-1;}
                }
                const float steps=static_cast<float>(msg==WM_MOUSEHWHEEL?delta:-delta)/static_cast<float>(WHEEL_DELTA);
                Wheel(steps);return 0;
            }
        }
        if(msg==WM_LBUTTONDOWN){
            const int i=Hit(x,y);
            if(i>=0){
                // Stop the moving strip at its actual displayed position.
                // Freeze the current lens during drag so target hitboxes do
                // not move under a pointer-held selection.
                rowTarget_=rowOffset_;rowVelocity_=0;rowScrolling_=false;anchorGame_=-1;lastWheel_=0;
                for(auto& m:scales_)m.second.velocity=0;
                for(auto& shift:rowShifts_)shift.velocity=0;
                down_=over_=i;startX_=x;startY_=y;drag_=false;SetCapture(h);Paint();return 0;
            }
        }

        if(msg==WM_LBUTTONUP&&down_>=0){
            const int from=down_,to=Hit(x,y);const bool drag=drag_;
            down_=over_=-1;drag_=false;if(GetCapture()==h)ReleaseCapture();AnchorPointer(x,y);Animate();
            if(to>=0){if(drag&&from!=to)Reorder(from,to);else if(!drag&&from==to)Launch(from);}
            Paint();return 0;
        }
        if(msg==WM_CAPTURECHANGED&&down_>=0){down_=over_=-1;drag_=false;Animate();Paint();}
        return {};
    }
    UINT Menu(HWND owner,POINT point)override{
        const bool locked=host_.locked&&host_.locked();
        menuFolder_.clear();menuGameId_.clear();
        if(singleCover_){
            const int selected=Index(selectedId_);
            if(LocalSelected())menuFolder_=GameProgramFolder(fs::path(W(programPath_)));
            else if(selected>=0)menuFolder_=GameFolder(games_[static_cast<size_t>(selected)]);
            if(!OnlineTarget(selectedId_)&&menuFolder_.empty())return LumeWidgetMenu::ShowActions(owner,point,false,false,false,false,false,false,locked,false,0,false,L"\u65b0\u5efa\u6e38\u620f\u5c55\u793a\u5361");
            std::vector<LumeWidgetMenu::Action> options{{L"\u65b0\u5efa\u6e38\u620f\u5c55\u793a\u5361",LumeWidgetMenu::CreateCommand},{L"\u6253\u5f00\u8bbe\u7f6e",11}};
            if(!menuFolder_.empty())options.push_back({L"\u6253\u5f00\u6240\u5728\u6587\u4ef6\u5939",GameOpenFolder});
            if(OnlineTarget(selectedId_)){menuGameId_=selectedId_;options.push_back({coverBitmap_?L"\u8054\u7f51\u66f4\u6362\u5c01\u9762":L"\u8054\u7f51\u67e5\u627e\u5c01\u9762",wallOnlineId});}
            options.push_back({locked?L"\u89e3\u9501\u4f4d\u7f6e":L"\u9501\u5b9a\u4f4d\u7f6e",12});options.push_back({L"\u5173\u95ed\u7ec4\u4ef6",1});
            return LumeWidgetMenu::ShowItems(owner,point,options,true);
        }
        POINT cp=point;ScreenToClient(owner,&cp);
        const float ratio=96.f/std::max(96u,GetDpiForWindow(owner));
        const int i=Hit(cp.x*ratio,cp.y*ratio);
        if(i<0)return LumeWidgetMenu::ShowActions(owner,point,false,false,false,false,false,false,locked);
        menuGameId_=games_[static_cast<size_t>(i)].id;
        std::vector<LumeWidgetMenu::Action> actions;
        const auto& game=games_[static_cast<size_t>(i)];
        menuFolder_=GameFolder(game);
        if(!menuFolder_.empty())actions.push_back({L"\u6253\u5f00\u6240\u5728\u6587\u4ef6\u5939",GameOpenFolder});
        const auto custom=WallCustomPath(game);
        // Only when both possible sources are absent or have completed a
        // failed decode. A pending cache request does not mean missing art.
        if((custom.empty()||artCache_.KnownMissing(custom))&&
           (game.cover.empty()||artCache_.KnownMissing(game.cover.native()))&&(game.fallback.empty()||artCache_.KnownMissing(game.fallback.native())))actions.push_back({L"\u9009\u62e9\u672c\u5730\u5c01\u9762",wallPickId});
        if(wallCovers_.count(menuGameId_))actions.push_back({L"\u6062\u590d\u81ea\u52a8\u5c01\u9762",wallResetId});
        const bool missing=(custom.empty()||artCache_.KnownMissing(custom))&&(game.cover.empty()||artCache_.KnownMissing(game.cover.native()))&&(game.fallback.empty()||artCache_.KnownMissing(game.fallback.native()));
        actions.push_back({missing?L"\u8054\u7f51\u67e5\u627e\u5c01\u9762":L"\u8054\u7f51\u66f4\u6362\u5c01\u9762",wallOnlineId});
        actions.push_back({L"\u4ec5\u4ece\u6e38\u620f\u5899\u9690\u85cf",hideId});
        if(!game.program.empty())actions.push_back({L"\u4ece\u6e38\u620f\u5899\u79fb\u9664",wallRemoveId});
        actions.push_back({L"",0});
        actions.push_back({L"\u6253\u5f00\u8bbe\u7f6e",11});
        actions.push_back({locked?L"\u89e3\u9501\u4f4d\u7f6e":L"\u9501\u5b9a\u4f4d\u7f6e",12});
        actions.push_back({L"\u5173\u95ed\u7ec4\u4ef6",1});
        return LumeWidgetMenu::ShowItems(owner,point,actions,true);
    }
    void Command(UINT cmd)override{
        const auto id=menuGameId_;menuGameId_.clear();
        const auto folder=std::move(menuFolder_);menuFolder_.clear();
        if(cmd==GameOpenFolder){if(!folder.empty())canvas_location::Open(hwnd_,folder,host_.revealFolder);return;}
        if(cmd==wallOnlineId&&OnlineTarget(id)){BeginOnlineSearch(id,OnlineTitle(id),"all",singleCover_&&coverHit_.height>0&&coverHit_.width>coverHit_.height*1.08f);if(host_.requestSettings)host_.requestSettings();return;}
        if(singleCover_||id.empty()||Index(id)<0)return;
        if(cmd==wallPickId)ChooseWallCover(id,hwnd_);
        else if(cmd==wallResetId)ResetWallCover(id);
        else if(cmd==hideId)Hide(Index(id),true);else if(cmd==wallRemoveId)RemoveProgram(id);
    }
    void Configure(HWND owner)override{
        (void)owner;
        if(!loaded_&&!scan_.valid())Begin();
        if(host_.requestSettings)host_.requestSettings();
    }
    Json Settings()const override{
        Json list=Json::array();
        if(singleCover_){
            for(const auto& game:games_){
                const auto i=aliases_.find(game.id);
                list.push_back({{"id",game.id},{"name",U(game.name)},{"alias",i==aliases_.end()?std::string{}:i->second},
                    {"hasCover",HasGameArt(game)}});
            }
            Json candidates=Json::array();
            for(const auto& name:folderCandidateNames_)candidates.push_back(name);
            const int selected=Index(selectedId_);const auto i=aliases_.find(selectedId_);
            const bool ready=coverBitmap_&&coverBitmapId_==selectedId_;
            Json result={{"folder",folders_.empty()?std::string{}:folders_.front()},{"folders",folders_},{"games",std::move(list)},
                    {"automatic",automatic_},{"detected",detected_},{"loading",scan_.valid()},{"error",error_},
                    {"selectedId",selectedId_},{"programPath",programPath_},{"selectedAvailable",LocalSelected()?!program_.exe.empty():selected>=0},{"selectedAlias",i==aliases_.end()?std::string{}:i->second},
                    {"selectedTitle",LocalSelected()?U(ProgramLabel()):selected>=0?U(GameLabel(games_[static_cast<size_t>(selected)])):std::string{}},
                    {"coverReady",ready},{"coverLoading",coverFuture_.valid()},{"coverSource",ready?coverSource_:std::string{}},
                    {"customCover",customCover_},{"customCoverReady",ready&&(coverSource_=="custom"||coverSource_=="online")},{"folderCandidates",std::move(candidates)},{"importSkipped",importSkipped_}};
            AppendOnlineState(result);return result;
        }
        size_t hiddenCount=0;
        for(const auto& game:games_){
            const bool hidden=hidden_.count(game.id)!=0;hiddenCount+=hidden?1u:0u;
            const auto custom=wallCovers_.find(game.id);const bool ready=wallCoverAvailable_.count(game.id)!=0;
            Json row={{"id",game.id},{"name",U(GameLabel(game))},{"hidden",hidden},
                {"hasCover",ready||!game.cover.empty()},{"customCover",custom==wallCovers_.end()?"":"selected"},
                {"customCoverReady",ready},{"coverSource",ready?(onlineCoverIds_.count(game.id)?"online":"custom"):(!game.cover.empty()?(game.program.empty()?"steam":(!game.installedPortrait.empty()||!game.installedLandscape.empty())?"installed":"steam"):"")}};
            // Steam rows retain their exact existing schema and never reveal
            // cache art or installed paths. Only an explicitly imported local
            // launch reference can expose its own program path and alias.
            if(!game.program.empty()){row["programPath"]=U(game.program.native());const auto alias=aliases_.find(game.id);row["alias"]=alias==aliases_.end()?std::string{}:alias->second;}
            list.push_back(std::move(row));
        }
        Json result={{"folder",folders_.empty()?std::string{}:folders_.front()},{"folders",folders_},{"games",std::move(list)},
                {"visibleCount",games_.size()-hiddenCount},{"hiddenCount",hiddenCount},{"detected",detected_},
                {"loading",scan_.valid()},{"error",error_},{"automatic",automatic_},{"importAdded",importAdded_},{"importSkipped",importSkipped_}};
        AppendOnlineState(result);
        return result;
    }

    void AppendOnlineState(Json& result)const{
        if(!onlineGameId_.empty()){
            Json candidates=Json::array();for(const auto& item:onlineCandidates_){
                Json candidate={{"id",item.id},{"name",item.name}};
                const auto thumb=onlineThumbs_.find(item.id);
                if(thumb!=onlineThumbs_.end())candidate["thumb"]={{"state",thumb->second.state},{"image",thumb->second.image}};
                candidates.push_back(std::move(candidate));
            }
            result["online"]={{"gameId",onlineGameId_},{"query",onlineQuery_},{"mode",onlineMode_},{"error",onlineError_},
                {"saved",onlineSaved_},{"savedLocation",onlineSavedLocation_},{"candidates",std::move(candidates)},{"source",onlineSource_},{"orientation",onlineLandscape_?"landscape":"portrait"}};
            if(!onlineFailedId_.empty())result["online"]["fallback"]={{"candidate",onlineFailedId_},{"name",onlineTransferName_}};
            if(!onlinePreviewId_.empty())result["online"]["preview"]={{"id",onlinePreviewId_},{"image",onlinePreviewData_},{"orientation",onlinePreviewLandscape_?"landscape":"portrait"}};
        }
    }

    bool HandleSetting(const std::string& action,const Json& fields,HWND owner)override{
        if(!fields.is_object())return false;
        if((action=="addFolder"||action=="chooseFolder")&&fields.empty())return Choose(owner);
        if(action=="removeFolder"&&fields.size()==1&&fields.contains("index")&&fields["index"].is_number_integer()){
            const auto& raw=fields["index"];
            uint64_t index=0;
            if(raw.is_number_unsigned())index=raw.get<uint64_t>();
            else{const auto value=raw.get<int64_t>();if(value<0)return false;index=static_cast<uint64_t>(value);}
            if(index>=folders_.size())return false;
            return RemoveFolder(static_cast<size_t>(index));
        }
        if(action=="autoDetect"&&fields.empty()){
            auto old=folders_;const bool oldAuto=automatic_;folders_.clear();automatic_=true;
            if(!Save()){folders_=std::move(old);automatic_=oldAuto;Changed();return false;}
            if(!oldAuto||!old.empty())ClearLibrary();
            return Begin();
        }
        if(action=="refresh"&&fields.empty()){if(singleCover_){RefreshProgram();ClearCover();}return Begin(singleCover_);}
        if(singleCover_){
            if(action=="pickProgram"&&fields.empty())return ChooseProgram(owner);
            if(action=="importFolder"&&fields.empty())return ImportFolder(owner);
            if(action=="selectFolderGame"&&fields.size()==1&&fields.contains("index")&&fields["index"].is_number_unsigned()){
                const auto n=fields["index"].get<size_t>();if(n>=folderCandidates_.size())return false;
                const auto path=folderCandidates_[n];const bool ok=ChooseProgramPath(path);if(ok){folderCandidates_.clear();folderCandidateNames_.clear();Changed();}return ok;
            }
            if(action=="pickCover"&&fields.empty())return ChooseCover(owner);
            if(action=="resetCover"&&fields.empty()){
                CloseOnlineState();
                const auto previous=customCover_,priorOnline=singleOnlineSelection_;customCover_.clear();singleOnlineSelection_.clear();
                if(!Save()){customCover_=previous;singleOnlineSelection_=priorOnline;Changed();return false;}
                ClearCover();Changed();return true;
            }
            if(action=="clearGame"&&fields.empty()){
                CloseOnlineState();const auto old=selectedId_,oldProgram=programPath_,oldCover=customCover_,priorOnline=singleOnlineSelection_;selectedId_.clear();programPath_.clear();singleOnlineSelection_.clear();
                if(old=="local"||!priorOnline.empty())customCover_.clear();
                if(!Save()){selectedId_=old;programPath_=oldProgram;customCover_=oldCover;singleOnlineSelection_=priorOnline;Changed();return false;}
                RefreshProgram();ClearCover();Changed();return true;
            }
            if(action=="selectGame"&&fields.size()==1&&fields.contains("id")&&fields["id"].is_string()){
                const auto id=fields["id"].get<std::string>();if(!Id(id)||Index(id)<0)return false;
                if(id==selectedId_)return true;
                CloseOnlineState();const auto old=selectedId_,oldProgram=programPath_,oldCover=customCover_,priorOnline=singleOnlineSelection_;selectedId_=id;programPath_.clear();singleOnlineSelection_.clear();
                if(old=="local"||!priorOnline.empty())customCover_.clear();
                if(!Save()){selectedId_=old;programPath_=oldProgram;customCover_=oldCover;singleOnlineSelection_=priorOnline;Changed();return false;}
                RefreshProgram();ClearCover();Changed();return true;
            }
            if(action=="setAlias"&&fields.size()==2&&fields.contains("id")&&fields.contains("value")&&fields["id"].is_string()&&fields["value"].is_string()){
                const auto id=fields["id"].get<std::string>(),raw=fields["value"].get<std::string>();
                if((id=="local"? !LocalSelected():!Id(id)||Index(id)<0)||raw.size()>512)return false;
                auto value=W(raw);if(!raw.empty()&&value.empty())return false;
                if(value.size()>128||std::any_of(value.begin(),value.end(),[](wchar_t ch){return ch<0x20||ch==0x7f;}))return false;
                while(!value.empty()&&value.front()==L' ')value.erase(value.begin());
                while(!value.empty()&&value.back()==L' ')value.pop_back();
                const auto found=aliases_.find(id);const bool existed=found!=aliases_.end();const auto old=existed?found->second:std::string{};
                if(value.empty())aliases_.erase(id);
                else{if(!existed&&aliases_.size()>=maxGames)return false;aliases_[id]=U(value);}
                if(!Save()){if(existed)aliases_[id]=old;else aliases_.erase(id);Changed();return false;}
                Changed();return true;
            }
            if(action=="restoreAll"||action=="hide"||action=="restore"||action=="move")return false;
        }

        if(action=="searchOnlineCover"&&fields.size()>=1&&fields.size()<=4&&fields.contains("id")&&fields["id"].is_string()){
            const auto id=fields["id"].get<std::string>();if(!OnlineTarget(id))return false;
            for(auto it=fields.begin();it!=fields.end();++it)if((it.key()!="id"&&it.key()!="query"&&it.key()!="source"&&it.key()!="orientation")||!it->is_string())return false;
            const auto query=fields.value("query",OnlineTitle(id));
            const auto source=fields.value("source",std::string("all"));
            const auto orientation=fields.value("orientation",std::string("portrait"));
            if((source!="all"&&source!="steam"&&source!="gog")||(orientation!="portrait"&&orientation!="landscape"))return false;
            return BeginOnlineSearch(id,query,source,orientation=="landscape");
        }
        if(action=="setOnlineOrientation"&&fields.size()==1&&fields.contains("orientation")&&fields["orientation"].is_string()){
            const auto orientation=fields["orientation"].get<std::string>();
            if(onlineFuture_.valid()||onlineGameId_.empty()||(orientation!="portrait"&&orientation!="landscape"))return false;
            CancelThumbs(true);ClearOnlinePreview();ClearOnlineFailure();onlineLandscape_=orientation=="landscape";onlineError_.clear();Changed();return true;
        }
        if((action=="previewOnlineCover"||action=="downloadOnlineCover")&&(fields.size()==2||fields.size()==3)&&fields.contains("id")&&fields.contains("candidate")&&fields["id"].is_string()&&fields["candidate"].is_string()){
            if(fields.size()==3&&(!fields.contains("orientation")||!fields["orientation"].is_string()))return false;
            const auto orientation=fields.value("orientation",std::string(onlineLandscape_?"landscape":"portrait"));
            if((orientation!="portrait"&&orientation!="landscape")||(orientation=="landscape")!=onlineLandscape_)return false;
            const auto id=fields["id"].get<std::string>(),candidate=fields["candidate"].get<std::string>();
            return action=="previewOnlineCover"?BeginOnlinePreview(id,candidate):BeginOnlineDownload(id,candidate);
        }
        if((action=="saveOnlineDownloads"||action=="loadOnlineMoved")&&fields.size()==3&&fields.contains("id")&&fields.contains("candidate")&&fields.contains("orientation")&&fields["id"].is_string()&&fields["candidate"].is_string()&&fields["orientation"].is_string()){
            const auto orientation=fields["orientation"].get<std::string>();if(orientation!=(onlineLandscape_?"landscape":"portrait"))return false;
            return BeginOnlineTransfer(fields["id"].get<std::string>(),fields["candidate"].get<std::string>(),action=="loadOnlineMoved");
        }
        if(action=="openOnlineGameFolder"&&fields.size()==1&&fields.contains("id")&&fields["id"].is_string()){
            const auto id=fields["id"].get<std::string>();if(id!=onlineGameId_||!OnlineTarget(id))return false;
            const auto folder=OnlineFolder(id);if(!WritableGameFolder(folder))return false;
            canvas_location::Open(owner?owner:hwnd_,folder,host_.revealFolder);return true;
        }
        if(action=="loadOnlineThumbs"&&fields.size()==3&&fields.contains("id")&&fields.contains("orientation")&&fields.contains("ids")&&fields["id"].is_string()&&fields["orientation"].is_string()&&fields["ids"].is_array()){
            if(fields["orientation"]!=(onlineLandscape_?"landscape":"portrait")||fields["ids"].empty()||fields["ids"].size()>3)return false;
            std::vector<std::string> ids;const auto id=fields["id"].get<std::string>();
            for(const auto& candidate:fields["ids"]){if(!candidate.is_string())return false;auto value=candidate.get<std::string>();if(!OnlineCandidate(id,value)||std::find(ids.begin(),ids.end(),value)!=ids.end())return false;ids.push_back(std::move(value));}
            return BeginThumb(ids);
        }
        if(action=="cancelOnlineCover"&&fields.empty()){
            if(onlineCancel_)onlineCancel_->Cancel();CancelThumbs(false);ClearOnlinePreview();ClearOnlineFailure();Changed();return true;
        }
        if(action=="closeOnlineCover"&&fields.empty()){
            CloseOnlineState();Changed();return true;
        }
        if(!singleCover_&&action=="pickProgram"&&fields.empty())return AddProgram(owner);
        if(!singleCover_&&action=="importFolder"&&fields.empty())return ImportFolder(owner);
        if(!singleCover_&&action=="removeProgram"&&fields.size()==1&&fields.contains("id")&&fields["id"].is_string())return RemoveProgram(fields["id"].get<std::string>());
        if(!singleCover_&&action=="setAlias"&&fields.size()==2&&fields.contains("id")&&fields.contains("value")&&fields["id"].is_string()&&fields["value"].is_string()){
            const auto id=fields["id"].get<std::string>(),value=fields["value"].get<std::string>();const auto title=W(value);
            if(!localPrograms_.count(id)||value.size()>512||title.size()>128||(!value.empty()&&title.empty())||std::any_of(title.begin(),title.end(),[](wchar_t ch){return ch<0x20||ch==0x7f;}))return false;
            const auto old=aliases_;if(value.empty())aliases_.erase(id);else aliases_[id]=value;
            if(!Save()){aliases_=old;Changed();return false;}Changed();return true;
        }
        if(!singleCover_&&(action=="pickCover"||action=="resetCover")&&fields.size()==1&&fields.contains("id")&&fields["id"].is_string()){
            const auto id=fields["id"].get<std::string>();if(!WallId(id)||Index(id)<0)return false;
            return action=="pickCover"?ChooseWallCover(id,owner):ResetWallCover(id);
        }
        if(action=="restoreAll"&&fields.empty()){
            auto old=hidden_;hidden_.clear();
            if(!Save()){hidden_=std::move(old);Changed();return false;}
            ResetInteraction();Changed();return true;
        }
        if((action=="hide"||action=="restore")&&fields.size()==1&&fields.contains("id")&&fields["id"].is_string()){
            const auto id=fields["id"].get<std::string>();
            if(!WallId(id))return false;
            return Hide(Index(id),action=="hide");
        }
        if(action=="move"&&fields.size()==2&&fields.contains("from")&&fields.contains("to")&&fields["from"].is_string()&&fields["to"].is_string()){
            const auto from=fields["from"].get<std::string>(),to=fields["to"].get<std::string>();
            if(!WallId(from)||!WallId(to))return false;
            return Reorder(Index(from),Index(to));
        }
        return false;
    }

private:
    struct Card{int index;WidgetRect r;int row=0,column=0;};
    int Index(const std::string& id)const{
        const auto i=std::find_if(games_.begin(),games_.end(),[&](const auto& game){return game.id==id;});
        return i==games_.end()?-1:static_cast<int>(i-games_.begin());
    }
    void Paint(){if(host_.repaint)host_.repaint();}
    void Changed(){Paint();if(host_.notify)host_.notify();}
    void ResetInteraction(){if(hwnd_&&motionTimerActive_)motionFrames_.Stop();motionTimerActive_=false;shownDirty_=true;hover_=down_=over_=-1;drag_=false;motion_.clear();scales_.clear();for(auto& shift:rowShifts_)shift={};pointerTracked_=false;pointerRow_=anchorGame_=-1;rowOffset_=rowTarget_;rowVelocity_=0;rowScrolling_=remapPointer_=false;lastTick_=0;lastWheel_=0;lastWallTick_=0;coverHovered_=false;coverMotion_=0;}
    void ClearLibrary(){games_.clear();artCache_.Stop();artWanted_.clear();artDirty_=false;cards_.clear();shown_.clear();if(singleCover_){programSteamId_.clear();ClearCover();}detected_=false;rowOffset_=rowTarget_=0;ResetInteraction();}
    bool HasFolder(const fs::path& path)const{
        return std::any_of(folders_.begin(),folders_.end(),[&](const auto& item){return Same(fs::path(W(item)),path);});
    }
    void Load(){
        std::string data;if(path_.empty()||!files_.ReadBounded(path_,512*1024,data))return;
        try{
            auto j=Json::parse(data,nullptr,false);if(!j.is_object())return;
            const auto accept=[&](const Json& value){
                if(!value.is_string()||folders_.size()>=maxFolders)return;
                auto s=value.get<std::string>();if(s.empty()||s.size()>maxFolderBytes)return;
                auto p=fs::path(W(s)).lexically_normal();if(!LocalSyntax(p))return;
                // Keep unavailable removable libraries mapped so reconnecting
                // the drive is sufficient. Canonicalize when it is accessible.
                const auto existing=Root(p);if(!existing.empty())p=existing;
                s=U(p.native());if(s.empty()||s.size()>maxFolderBytes||HasFolder(p))return;
                folders_.push_back(std::move(s));
            };
            if(j.contains("folders")&&j["folders"].is_array()){
                for(const auto& item:j["folders"])accept(item);
                automatic_=false;
            }else if(j.contains("folder"))accept(j["folder"]); // V1 migration
            if(j.contains("automatic")&&j["automatic"].is_boolean())automatic_=j["automatic"].get<bool>();
            else if(!j.contains("folders"))automatic_=folders_.empty();
            if(automatic_)folders_.clear();
            const auto load=[&](const char* key,auto add){
                if(!j.contains(key)||!j[key].is_array())return;
                size_t n=0;std::set<std::string> unique;
                for(const auto& v:j[key]){if(++n>maxStoredIds)break;if(v.is_string()){auto s=v.get<std::string>();if(WallId(s)&&unique.insert(s).second)add(s);}}
            };
            if(singleCover_){
                if(j.contains("selectedId")&&j["selectedId"].is_string()){
                    const auto id=j["selectedId"].get<std::string>();
                    if(Id(id))selectedId_=id;
                    else if(id=="local"&&j.contains("programPath")&&j["programPath"].is_string()){
                        const auto raw=j["programPath"].get<std::string>();const fs::path program(W(raw));const auto ext=Lower(program.extension().u8string());
                        if(raw.size()<=maxFolderBytes&&LocalSyntax(program)&&(ext==".exe"||ext==".lnk")){selectedId_=id;programPath_=raw;RefreshProgram();}
                    }
                }
                if(j.contains("customCover")&&j["customCover"].is_string()){
                    const auto raw=j["customCover"].get<std::string>();
                    if(raw.size()<=maxFolderBytes&&LocalSyntax(fs::path(W(raw))))customCover_=raw;
                }
                if(j.contains("onlineSelectedId")&&j["onlineSelectedId"].is_string()&&!customCover_.empty()){
                    const auto id=j["onlineSelectedId"].get<std::string>();if(!id.empty()&&id==selectedId_)singleOnlineSelection_=id;else customCover_.clear();
                }
                if(j.contains("aliases")&&j["aliases"].is_object())for(auto i=j["aliases"].begin();i!=j["aliases"].end()&&aliases_.size()<maxGames;++i){
                    if((!Id(i.key())&&i.key()!="local")||!i->is_string())continue;
                    const auto raw=i->get<std::string>();const auto value=W(raw);
                    if(!raw.empty()&&raw.size()<=512&&!value.empty()&&value.size()<=128&&!std::any_of(value.begin(),value.end(),[](wchar_t ch){return ch<0x20||ch==0x7f;}))aliases_[i.key()]=raw;
                }
            }else{
                load("order",[&](const auto& id){order_.push_back(id);});load("hidden",[&](const auto& id){hidden_.insert(id);});
                if(j.contains("localPrograms")&&j["localPrograms"].is_object())
                    for(auto i=j["localPrograms"].begin();i!=j["localPrograms"].end()&&localPrograms_.size()<maxLocalPrograms;++i){
                        if(Id(i.key())||!WallId(i.key())||!i->is_string())continue;
                        const auto raw=i->get<std::string>();const auto p=fs::path(W(raw));const auto ext=Lower(p.extension().u8string());
                        if(!raw.empty()&&raw.size()<=maxFolderBytes&&LocalSyntax(p)&&(ext==".exe"||ext==".lnk"))localPrograms_[i.key()]=raw;
                    }
                if(j.contains("aliases")&&j["aliases"].is_object())
                    for(auto i=j["aliases"].begin();i!=j["aliases"].end();++i){
                        if(!localPrograms_.count(i.key())||!i->is_string())continue;
                        const auto raw=i->get<std::string>();const auto title=W(raw);
                        if(!raw.empty()&&raw.size()<=512&&!title.empty()&&title.size()<=128&&!std::any_of(title.begin(),title.end(),[](wchar_t ch){return ch<0x20||ch==0x7f;}))aliases_[i.key()]=raw;
                    }
                if(j.contains("customCovers")&&j["customCovers"].is_object())
                    for(auto i=j["customCovers"].begin();i!=j["customCovers"].end()&&wallCovers_.size()<maxWallCovers;++i){
                        if(!WallId(i.key())||!i->is_string())continue;
                        const auto raw=i->get<std::string>();
                        if(!raw.empty()&&raw.size()<=maxFolderBytes&&LocalSyntax(fs::path(W(raw))))wallCovers_[i.key()]=raw;
                    }
                load("onlineCovers",[&](const std::string& id){if(wallCovers_.count(id))onlineCoverIds_.insert(id);});
            }
        }catch(const std::exception&){}
    }
    bool Save(){
        if(path_.empty()){error_.clear();return true;}
        try{
            Json j={{"version",2},{"folder",folders_.empty()?std::string{}:folders_.front()},{"folders",folders_},{"automatic",automatic_}};
            if(singleCover_){j["selectedId"]=selectedId_;if(LocalSelected())j["programPath"]=programPath_;j["customCover"]=customCover_;if(!singleOnlineSelection_.empty())j["onlineSelectedId"]=singleOnlineSelection_;j["aliases"]=aliases_;}else{j["order"]=order_;j["hidden"]=hidden_;if(!wallCovers_.empty())j["customCovers"]=wallCovers_;if(!onlineCoverIds_.empty())j["onlineCovers"]=onlineCoverIds_;if(!localPrograms_.empty())j["localPrograms"]=localPrograms_;if(!aliases_.empty())j["aliases"]=aliases_;}
            auto pending=path_+".tmp";
            const auto bytes=j.dump();if(bytes.size()<=512*1024&&files_.Write(pending,bytes)&&files_.Rename(pending,path_)){error_.clear();return true;}
            files_.Remove(pending);
        }catch(const std::exception&){}
        error_="save";return false;
    }
    bool Choose(HWND owner){
        if(!owner)owner=hwnd_;if(!owner)return false;
        if(folders_.size()>=maxFolders){error_="folder-limit";Changed();return false;}
        const auto p=Pick(owner);if(p.empty())return true;
        const auto root=Root(p);const auto value=U(root.native());
        if(root.empty()||value.empty()||value.size()>maxFolderBytes){error_="invalid-folder";Changed();return false;}
        if(HasFolder(root)){error_="duplicate-folder";Changed();return false;}
        auto old=folders_;const bool oldAuto=automatic_;
        automatic_=false;folders_.push_back(value);
        if(!Save()){folders_=std::move(old);automatic_=oldAuto;Changed();return false;}
        ClearLibrary();return Begin();
    }
    bool RemoveFolder(size_t index){
        if(index>=folders_.size())return false;
        auto old=folders_;const bool oldAuto=automatic_;automatic_=false;
        folders_.erase(folders_.begin()+static_cast<std::ptrdiff_t>(index));
        // Only the mapping is removed. Hidden and order IDs are untouched,
        // even if all folders are unmapped or an external drive is unavailable.
        if(!Save()){folders_=std::move(old);automatic_=oldAuto;Changed();return false;}
        ClearLibrary();return Begin();
    }

    static LRESULT CALLBACK ScanWnd(HWND h,UINT m,WPARAM w,LPARAM l){
        if(m==WM_NCCREATE){
            const auto* create=reinterpret_cast<const CREATESTRUCTW*>(l);
            SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        if(m==onlineReadyMessage){auto* self=reinterpret_cast<Steam*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(self)self->FinishOnline();return 0;}
        if(m==thumbReadyMessage){auto* self=reinterpret_cast<Steam*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(self)self->FinishThumb();return 0;}
        if(m==artReadyMessage){auto* self=reinterpret_cast<Steam*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(self){self->artDirty_=false;if(self->hwnd_&&self->visible_)self->Paint();}return 0;}
        if(m==WM_TIMER&&w==coverTimer){auto* self=reinterpret_cast<Steam*>(GetWindowLongPtrW(h,GWLP_USERDATA));if(self)self->FinishCover();return 0;}
        if(m==WM_TIMER&&w==pollTimer){
            auto* self=reinterpret_cast<Steam*>(GetWindowLongPtrW(h,GWLP_USERDATA));
            if(self)self->Finish();
            return 0;
        }
        return DefWindowProcW(h,m,w,l);
    }
    bool EnsureScanWindow(){
        if(scanWindow_)return true;
        WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"AyuCanvasSteamScanMessages";c.lpfnWndProc=ScanWnd;
        if(!RegisterClassW(&c)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        scanWindow_=CreateWindowExW(0,c.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,c.hInstance,this);
        return scanWindow_!=nullptr;
    }
    bool Begin(bool force=false){
        if(scan_.valid()){rescan_=true;rescanForce_=rescanForce_||force;error_.clear();Changed();return true;}
        if(!EnsureScanWindow()){error_="scan-window";Changed();return false;}
        if(!SetTimer(scanWindow_,pollTimer,100,nullptr)){error_="scan-timer";Changed();return false;}
        const auto selected=folders_;const bool automatic=automatic_,large=singleCover_;loaded_=false;error_.clear();
        try{scan_=std::async(std::launch::async,[selected,automatic,large,force]{try{return large?CoverCatalog(selected,automatic,force):Scan(selected,automatic);}catch(const std::exception&){return ScanResult{};}});}
        catch(const std::exception&){KillTimer(scanWindow_,pollTimer);loaded_=true;error_="scan";Changed();return false;}
        Changed();return true;
    }
    void Finish(){
        if(!scan_.valid()){if(scanWindow_)KillTimer(scanWindow_,pollTimer);return;}
        if(scan_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        auto result=scan_.get();if(scanWindow_)KillTimer(scanWindow_,pollTimer);
        if(rescan_){rescan_=false;const bool force=rescanForce_;rescanForce_=false;Begin(force);return;}
        loaded_=true;detected_=result.detected;games_=std::move(result.games);
        if(singleCover_){RefreshProgramSteam();ClearCover();error_.clear();Changed();return;}
        MergePrograms();
        std::map<std::string,size_t> rank;for(size_t i=0;i<order_.size();++i)rank.emplace(order_[i],i);
        const auto index=[&](const Game& g){auto i=rank.find(g.id);return i==rank.end()?maxStoredIds+1:i->second;};
        std::stable_sort(games_.begin(),games_.end(),[&](const auto& a,const auto& b){return index(a)<index(b);});
        RefreshWallCoverAvailability();
        artCache_.Stop();artWanted_.clear();artDirty_=false;rowOffset_=rowTarget_=0;ResetInteraction();error_.clear();Changed();
    }
    struct ArtChoice{fs::path path;std::string source;};
    bool HasGameArt(const Game& game)const{return !game.cover.empty()||!game.landscape.empty()||!game.installedPortrait.empty()||!game.installedLandscape.empty();}
    std::wstring GameLabel(const Game& game)const{
        const auto alias=aliases_.find(game.id);return alias==aliases_.end()?game.name:W(alias->second);
    }
    bool LocalSelected()const{return selectedId_=="local"&&!programPath_.empty();}
    std::wstring ProgramLabel()const{
        const auto alias=aliases_.find("local");if(alias!=aliases_.end())return W(alias->second);
        const auto source=program_.launch.empty()?fs::path(W(programPath_)):program_.launch;
        auto title=programTitle_.empty()?source.stem().native():programTitle_;if(title.size()>300)title.resize(300);return title;
    }
    void RefreshProgramSteam(){
        const auto* matched=ProgramSteamMatch(program_,games_);programSteamId_=matched?matched->id:std::string{};
        programSteamPortrait_.clear();programSteamLandscape_.clear();
        if(!program_.exe.empty()&&!matched){programSteamPortrait_=ExplicitProgramSteamCover(program_,folders_,false);programSteamLandscape_=ExplicitProgramSteamCover(program_,folders_,true);}
    }
    void RefreshProgram(){
        program_={};programPortrait_.clear();programLandscape_.clear();programSteamId_.clear();programSteamPortrait_.clear();programSteamLandscape_.clear();programTitle_.clear();
        if(!LocalSelected())return;
        program_=ResolveProgram(fs::path(W(programPath_)));if(program_.exe.empty())return;
        programTitle_=ProgramTitle(program_);programPortrait_=ProgramCover(program_,false);programLandscape_=ProgramCover(program_,true);RefreshProgramSteam();
    }
    void MergePrograms(){
        games_.erase(std::remove_if(games_.begin(),games_.end(),[](const auto& g){return !g.program.empty();}),games_.end());
        std::vector<Game> added;
        for(const auto& entry:localPrograms_){
            if(games_.size()+added.size()>=maxGames)break;
            const auto path=fs::path(W(entry.second));const auto program=ResolveProgram(path);
            Game game{};game.id=entry.first;game.program=path;game.name=program.exe.empty()?path.stem().native():ProgramTitle(program);
            if(game.name.size()>300)game.name.resize(300);
            if(game.name.empty())game.name=L"Local game";
            game.installedPortrait=ProgramCover(program,false);game.installedLandscape=ProgramCover(program,true);
            game.cover=!game.installedPortrait.empty()?game.installedPortrait:game.installedLandscape;
            if(const auto* match=ProgramSteamMatch(program,games_))game.fallback=!match->cover.empty()?match->cover:match->landscape;
            else if(!program.exe.empty()){game.fallback=ExplicitProgramSteamCover(program,folders_,false);if(game.fallback.empty())game.fallback=ExplicitProgramSteamCover(program,folders_,true);}
            if(game.cover.empty()){game.cover=game.fallback;game.fallback.clear();}
            added.push_back(std::move(game));
        }
        games_.insert(games_.end(),std::make_move_iterator(added.begin()),std::make_move_iterator(added.end()));
    }
    void RebuildWallPrograms(){
        MergePrograms();std::map<std::string,size_t> rank;
        for(size_t i=0;i<order_.size();++i)rank.emplace(order_[i],i);
        const auto index=[&](const Game& g){auto i=rank.find(g.id);return i==rank.end()?maxStoredIds+1:i->second;};
        std::stable_sort(games_.begin(),games_.end(),[&](const auto& a,const auto& b){return index(a)<index(b);});
        RefreshWallCoverAvailability();artCache_.Stop();artWanted_.clear();artDirty_=false;
        ResetInteraction();Changed();
    }
    bool InsertProgram(const fs::path& chosen){
        if(localPrograms_.size()>=maxLocalPrograms)return false;
        const auto program=ResolveProgram(chosen);const auto value=U(program.launch.native());
        if(program.exe.empty()||value.empty()||value.size()>maxFolderBytes)return false;
        for(const auto& item:localPrograms_){
            const auto path=fs::path(W(item.second));const auto previous=ResolveProgram(path);
            if(Same(path,program.launch)||(!previous.exe.empty()&&Same(previous.exe,program.exe)))return false;
        }
        for(unsigned n=1;n<=maxLocalPrograms+1;++n){
            const auto id="local-"+std::to_string(n);
            if(!localPrograms_.count(id)){localPrograms_[id]=value;order_.push_back(id);return true;}
        }
        return false;
    }
    bool AddProgram(HWND owner){
        if(!owner)owner=hwnd_;if(!owner&&!programPickOverride_)return false;
        const auto path=programPickOverride_?fs::path(programPickOverride_(owner)):PickProgram(owner);
        if(path.empty())return true;
        const auto old=localPrograms_;const auto order=order_;
        if(!InsertProgram(path)){error_="invalid-or-duplicate-program";Changed();return false;}
        if(!Save()){localPrograms_=old;order_=order;Changed();return false;}
        RebuildWallPrograms();return true;
    }
    bool ImportFolder(HWND owner){
        if(!owner)owner=hwnd_;if(!owner&&!folderPickOverride_)return false;
        const auto path=folderPickOverride_?fs::path(folderPickOverride_(owner)):Pick(owner,true);
        if(path.empty())return true;
        const auto result=ImportPrograms(path);
        if(singleCover_){
            folderCandidates_=result.programs;folderCandidateNames_.clear();importSkipped_=result.skipped;
            for(const auto& candidatePath:folderCandidates_){
                const auto program=ResolveProgram(candidatePath);auto name=program.exe.empty()?candidatePath.stem().native():ProgramTitle(program);
                if(name.size()>300)name.resize(300);folderCandidateNames_.push_back(U(name.empty()?L"Local game":name));
            }
            if(folderCandidates_.size()==1){const auto game=folderCandidates_.front();folderCandidates_.clear();folderCandidateNames_.clear();const bool ok=ChooseProgramPath(game);if(ok&&result.incomplete){error_="import-limit";Changed();}return ok;}
            error_=result.incomplete?"import-limit":folderCandidates_.empty()?"no-game-found":"";Changed();return true;
        }
        const auto old=localPrograms_;const auto order=order_;importAdded_=0;importSkipped_=result.skipped;
        for(const auto& program:result.programs){if(InsertProgram(program))++importAdded_;else ++importSkipped_;}
        if(!importAdded_){error_=result.incomplete?"import-limit":result.programs.empty()?"no-game-found":"";Changed();return true;}
        if(!Save()){localPrograms_=old;order_=order;importAdded_=0;Changed();return false;}
        if(result.incomplete)error_="import-limit";RebuildWallPrograms();return true;
    }
    bool RemoveProgram(const std::string& id){
        if(!localPrograms_.count(id))return false;
        const auto programs=localPrograms_,covers=wallCovers_,aliases=aliases_;const auto order=order_;const auto hidden=hidden_,online=onlineCoverIds_;
        localPrograms_.erase(id);wallCovers_.erase(id);onlineCoverIds_.erase(id);aliases_.erase(id);hidden_.erase(id);
        order_.erase(std::remove(order_.begin(),order_.end(),id),order_.end());
        if(!Save()){localPrograms_=programs;wallCovers_=covers;aliases_=aliases;order_=order;hidden_=hidden;onlineCoverIds_=online;Changed();return false;}
        RebuildWallPrograms();return true;
    }
    bool ChooseProgram(HWND owner){
        if(!owner)owner=hwnd_;if(!owner&&!programPickOverride_)return false;
        const auto path=programPickOverride_?fs::path(programPickOverride_(owner)):PickProgram(owner);
        if(path.empty())return true;
        return ChooseProgramPath(path);
    }
    bool ChooseProgramPath(const fs::path& path){
        auto program=ResolveProgram(path);const auto value=U(program.launch.native());
        if(program.exe.empty()||value.empty()||value.size()>maxFolderBytes){error_="invalid-program";Changed();return false;}
        if(LocalSelected()&&Same(fs::path(W(programPath_)),program.launch)){RefreshProgram();ClearCover();Changed();return true;}
        CloseOnlineState();const auto old=selectedId_,oldPath=programPath_,oldCover=customCover_,priorOnline=singleOnlineSelection_;
        const auto prior=aliases_.find("local");const auto oldAlias=prior==aliases_.end()?std::string{}:prior->second;
        selectedId_="local";programPath_=value;customCover_.clear();singleOnlineSelection_.clear();aliases_.erase("local");
        if(!Save()){
            selectedId_=old;programPath_=oldPath;customCover_=oldCover;singleOnlineSelection_=priorOnline;
            if(!oldAlias.empty())aliases_["local"]=oldAlias;
            Changed();return false;
        }
        RefreshProgram();ClearCover();Changed();return true;
    }
    void LaunchProgram(){
        if(!LocalSelected())return;
        const auto program=ResolveProgram(fs::path(W(programPath_)));
        if(program.exe.empty()){error_="invalid-program";RefreshProgram();Changed();return;}
        if(launchOverride_){launchOverride_(U(program.launch.native()));return;}
        const auto working=program.exe.parent_path();
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_,L"open",program.launch.c_str(),nullptr,working.c_str(),SW_SHOWNORMAL))<=32){
            error_="launch-program";Changed();
        }
    }
    void ClearCover(){
        coverBitmap_.reset();coverBitmapId_.clear();coverSource_.clear();coverLoadedPath_.clear();
        coverDesired_={};coverDesiredId_.clear();failedCoverPaths_.clear();customCheck_=0;customUsable_=false;
    }
    void RefreshWallCoverAvailability(){
        wallCoverAvailable_.clear();
        for(const auto& game:games_){
            const auto i=wallCovers_.find(game.id);
            if(i!=wallCovers_.end()&&!ValidImage(fs::path(W(i->second))).empty())wallCoverAvailable_.insert(game.id);
        }
    }
    std::wstring WallCustomPath(const Game& game)const{
        if(!wallCoverAvailable_.count(game.id))return {};
        const auto i=wallCovers_.find(game.id);return i==wallCovers_.end()?std::wstring{}:W(i->second);
    }
    struct OnlineResult{online_game_cover::SearchResult search;fs::path path,folder;std::string error,gameId,previewId,previewBytes,previewData;bool download=false,preview=false,downloads=false;std::string candidate,failedBytes;};
    struct Thumbnail{std::string state,image;};
    struct ThumbResult{unsigned epoch=0;std::string id,image;};
    void CancelThumbs(bool clear){
        ++thumbEpoch_;if(thumbCancel_)thumbCancel_->Cancel();
        if(clear)onlineThumbs_.clear();
        else for(auto it=onlineThumbs_.begin();it!=onlineThumbs_.end();){if(it->second.state=="loading")it=onlineThumbs_.erase(it);else ++it;}
    }
    bool BeginThumb(const std::vector<std::string>& ids){
        if(thumbFuture_.valid()||onlineFuture_.valid()||onlineGameId_.empty()||onlineThumbs_.size()>=24)return false;
        for(const auto& id:ids){
            if(onlineThumbs_.count(id))continue;
            const auto candidate=std::find_if(onlineCandidates_.begin(),onlineCandidates_.end(),[&](const auto& item){return item.id==id;});
            if(candidate==onlineCandidates_.end()||!EnsureScanWindow())return false;
            const auto epoch=thumbEpoch_;const auto copy=*candidate;const auto fixture=onlineTransport_;const auto receiver=scanWindow_;const bool landscape=onlineLandscape_;
            thumbCancel_=std::make_shared<online_game_cover::CancelSignal>();const auto cancel=thumbCancel_;
            onlineThumbs_[id]={"loading",{}};
            try{thumbFuture_=std::async(std::launch::async,[epoch,copy,fixture,receiver,landscape,cancel]{
                ThumbResult result;result.epoch=epoch;result.id=copy.id;
                const auto image=online_game_cover::DownloadCandidate(copy,*cancel,fixture,landscape);
                if(!cancel->Cancelled()&&!image.bytes.empty())result.image=online_game_cover::ThumbnailData(image.bytes,landscape);
                PostMessageW(receiver,thumbReadyMessage,0,0);return result;
            });}catch(...){thumbCancel_.reset();onlineThumbs_[id]={"unavailable",{}};}
            Changed();return true; // one active request, next visible item on completion
        }
        return true;
    }
    void FinishThumb(){
        if(!thumbFuture_.valid())return;
        ThumbResult result;try{result=thumbFuture_.get();}catch(...){CancelThumbs(false);thumbCancel_.reset();Changed();return;}
        const bool cancelled=thumbCancel_&&thumbCancel_->Cancelled();thumbCancel_.reset();
        if(!cancelled&&result.epoch==thumbEpoch_&&onlineThumbs_.count(result.id)){
            onlineThumbs_[result.id]={result.image.empty()?"unavailable":"ready",std::move(result.image)};
        }
        if(!onlineGameId_.empty())Changed();
    }
    void ClearOnlinePreview(){
        onlinePreviewId_.clear();std::string{}.swap(onlinePreviewBytes_);std::string{}.swap(onlinePreviewData_);
    }
    void ClearOnlineFailure(){onlineFailedId_.clear();std::string{}.swap(onlineFailedBytes_);onlineTransferName_.clear();onlineFailedFolder_.clear();}
    void CloseOnlineState(){
        if(onlineCancel_)onlineCancel_->Cancel();CancelThumbs(true);ClearOnlinePreview();ClearOnlineFailure();onlineGameId_.clear();onlineCandidates_.clear();onlineQuery_.clear();onlineSaved_=false;onlineSavedLocation_.clear();onlineError_.clear();
    }
    bool OnlineTarget(const std::string& id)const{
        if(id.empty())return false;
        if(!singleCover_)return WallId(id)&&Index(id)>=0;
        return id==selectedId_&&(id=="local"?LocalSelected():Id(id)&&Index(id)>=0);
    }
    fs::path OnlineFolder(const std::string& id)const{
        if(!OnlineTarget(id))return {};
        if(singleCover_&&id=="local")return GameProgramFolder(fs::path(W(programPath_)));
        return GameFolder(games_[static_cast<size_t>(Index(id))]);
    }
    std::string OnlineTitle(const std::string& id)const{
        if(!OnlineTarget(id))return {};
        return singleCover_&&id=="local"?U(ProgramLabel()):U(GameLabel(games_[static_cast<size_t>(Index(id))]));
    }
    bool OnlineCandidate(const std::string& id,const std::string& appId)const{
        return id==onlineGameId_&&OnlineTarget(id)&&online_game_cover::ValidCandidateId(appId)&&
            std::any_of(onlineCandidates_.begin(),onlineCandidates_.end(),[&](const auto& candidate){return candidate.id==appId;});
    }
    bool BeginOnlineSearch(const std::string& id,const std::string& query,const std::string& source="all",bool landscape=false){
        if(onlineFuture_.valid()||!OnlineTarget(id))return false;
        CancelThumbs(true);ClearOnlinePreview();ClearOnlineFailure();onlineSource_=source;onlineLandscape_=landscape;onlineGameId_=id;onlineQuery_=query.size()<=512?query:std::string{};onlineCandidates_.clear();onlineSaved_=false;onlineSavedLocation_.clear();onlineError_.clear();
        if(!online_game_cover::ValidQuery(query)){onlineError_="invalid-search";Changed();return true;}
        if(!EnsureScanWindow()){onlineError_="search-unavailable";Changed();return false;}
        onlineCancel_=std::make_shared<online_game_cover::CancelSignal>();const auto cancel=onlineCancel_;const auto fixture=onlineTransport_;const auto receiver=scanWindow_;
        onlineMode_="searching";
        try{onlineFuture_=std::async(std::launch::async,[id,query,cancel,fixture,receiver,source]{
            OnlineResult result;result.gameId=id;result.search=online_game_cover::Search(query,*cancel,fixture,source);
            PostMessageW(receiver,onlineReadyMessage,0,0);return result;
        });}catch(...){onlineMode_="idle";onlineError_="search-unavailable";onlineCancel_.reset();}
        Changed();return true;
    }
    bool BeginOnlinePreview(const std::string& id,const std::string& appId){
        if(onlineFuture_.valid()||!OnlineCandidate(id,appId))return false;
        if(onlinePreviewId_==appId&&onlinePreviewLandscape_==onlineLandscape_&&!onlinePreviewData_.empty())return true;
        const auto candidate=*std::find_if(onlineCandidates_.begin(),onlineCandidates_.end(),[&](const auto& c){return c.id==appId;});
        const bool landscape=onlineLandscape_;
        CancelThumbs(false);ClearOnlinePreview();ClearOnlineFailure();onlinePreviewId_=appId;onlinePreviewLandscape_=landscape;onlineSaved_=false;onlineSavedLocation_.clear();onlineError_.clear();
        if(!EnsureScanWindow()){onlineError_="preview-unavailable";Changed();return false;}
        onlineCancel_=std::make_shared<online_game_cover::CancelSignal>();const auto cancel=onlineCancel_;const auto fixture=onlineTransport_;const auto receiver=scanWindow_;
        onlineMode_="previewing";
        try{onlineFuture_=std::async(std::launch::async,[id,appId,cancel,fixture,receiver,candidate,landscape]{
            OnlineResult result;result.gameId=id;result.preview=true;result.previewId=appId;
            auto data=online_game_cover::DownloadCandidate(candidate,*cancel,fixture,landscape);result.error=data.error;
            if(result.error.empty()&&!cancel->Cancelled()){
                result.previewData=online_game_cover::PreviewData(data.bytes,landscape);
                if(result.previewData.empty())result.error="preview-unavailable";
                else result.previewBytes=std::move(data.bytes);
            }
            PostMessageW(receiver,onlineReadyMessage,0,0);return result;
        });}catch(...){onlineMode_="idle";onlineError_="preview-unavailable";onlineCancel_.reset();}
        Changed();return true;
    }
    bool BeginOnlineDownload(const std::string& id,const std::string& appId){
        if(onlineFuture_.valid()||!OnlineCandidate(id,appId))return false;
        const auto candidate=*std::find_if(onlineCandidates_.begin(),onlineCandidates_.end(),[&](const auto& c){return c.id==appId;});
        const bool landscape=onlineLandscape_;
        const auto folder=OnlineFolder(id);
        onlineSaved_=false;onlineSavedLocation_.clear();onlineError_.clear();
        if(!WritableGameFolder(folder)){onlineError_="game-folder-unavailable";Changed();return true;}
        if(!singleCover_&&!wallCovers_.count(id)&&wallCovers_.size()>=maxWallCovers){onlineError_="cover-limit";Changed();return false;}
        if(!EnsureScanWindow()){onlineError_="download-unavailable";Changed();return false;}
        onlineCancel_=std::make_shared<online_game_cover::CancelSignal>();const auto cancel=onlineCancel_;const auto receiver=scanWindow_;const auto fixture=onlineTransport_;
        const bool forceFailure=failGameWriteForTest_;
        onlineMode_="downloading";
        // A preview is never written to disk. Explicit confirmation consumes
        // the exact validated original bytes for that same candidate.
        std::string seen;if(onlinePreviewId_==appId&&onlinePreviewLandscape_==landscape)seen=std::move(onlinePreviewBytes_);
        CancelThumbs(false);ClearOnlinePreview();ClearOnlineFailure();
        try{onlineFuture_=std::async(std::launch::async,[id,appId,folder,cancel,receiver,landscape,fixture,candidate,forceFailure,seen=std::move(seen)]()mutable{
            OnlineResult result;result.gameId=id;result.folder=folder;result.download=true;result.candidate=appId;
            if(seen.empty()){
                auto data=online_game_cover::DownloadCandidate(candidate,*cancel,fixture,landscape);result.error=data.error;seen=std::move(data.bytes);
            }
            if(result.error.empty()&&!cancel->Cancelled()){
                if(!forceFailure)result.path=PersistOnlinePoster(folder,appId,seen,*cancel,landscape);
                if(result.path.empty()){
                    result.error=cancel->Cancelled()?"cancelled":"save-image";
                    if(!cancel->Cancelled())result.failedBytes=std::move(seen);
                }
            }else if(cancel->Cancelled())result.error="cancelled";
            PostMessageW(receiver,onlineReadyMessage,0,0);return result;
        });}catch(...){onlineMode_="idle";onlineError_="download-unavailable";onlineCancel_.reset();}
        Changed();return true;
    }
    bool OnlineFailureTarget(const std::string& id,const std::string& candidate)const{
        return OnlineCandidate(id,candidate)&&candidate==onlineFailedId_&&!onlineFailedBytes_.empty()&&onlineFailedLandscape_==onlineLandscape_&&Same(OnlineFolder(id),onlineFailedFolder_);
    }
    bool BeginOnlineTransfer(const std::string& id,const std::string& candidate,bool loadMoved){
        if(onlineFuture_.valid()||!OnlineFailureTarget(id,candidate)||(loadMoved&&onlineTransferName_.empty()))return false;
        const auto gameFolder=onlineFailedFolder_,downloads=OnlineDownloadsDirectory(downloadsForTest_);
        if(!WritableGameFolder(gameFolder)||(!loadMoved&&!WritableGameFolder(downloads))){onlineError_=loadMoved?"game-folder-unavailable":"downloads-unavailable";Changed();return true;}
        if(!EnsureScanWindow())return false;
        onlineCancel_=std::make_shared<online_game_cover::CancelSignal>();const auto cancel=onlineCancel_;const auto receiver=scanWindow_;
        const auto bytes=onlineFailedBytes_,name=onlineTransferName_;const bool landscape=onlineLandscape_;
        CancelThumbs(false);onlineError_.clear();onlineMode_="downloading";
        try{onlineFuture_=std::async(std::launch::async,[id,candidate,gameFolder,downloads,bytes,name,landscape,loadMoved,cancel,receiver]{
            OnlineResult result;result.gameId=id;result.folder=gameFolder;result.candidate=candidate;result.download=true;result.downloads=!loadMoved;
            if(loadMoved){
                const auto target=gameFolder/W(name);std::error_code error;
                const auto canonical=fs::canonical(target,error);
                if(!error&&Same(canonical,target)&&Same(canonical.parent_path(),gameFolder)&&File(canonical)&&Read(canonical,4*1024*1024)==bytes)result.path=canonical;
                else result.error="moved-cover-missing";
            }else result.path=PersistOnlinePoster(downloads,candidate,bytes,*cancel,landscape,true);
            if(cancel->Cancelled())result.error="cancelled";
            else if(result.path.empty()&&result.error.empty())result.error="save-downloads";
            PostMessageW(receiver,onlineReadyMessage,0,0);return result;
        });}catch(...){onlineCancel_.reset();onlineMode_="idle";onlineError_="save-downloads";}
        Changed();return true;
    }
    void FinishOnline(){
        if(!onlineFuture_.valid())return;
        OnlineResult result;try{result=onlineFuture_.get();}catch(...){onlineError_="download-unavailable";onlineMode_="idle";onlineCancel_.reset();Changed();return;}
        onlineMode_="idle";const bool cancelled=onlineCancel_&&onlineCancel_->Cancelled();onlineCancel_.reset();
        if(cancelled){ClearOnlinePreview();if(!onlineGameId_.empty())onlineError_="cancelled";Changed();return;}
        if(result.gameId!=onlineGameId_||!OnlineTarget(result.gameId)){onlineError_="game-changed";Changed();return;}
        if(result.preview){
            if(result.previewId!=onlinePreviewId_){Changed();return;}
            onlineError_=result.error;
            if(onlineError_.empty()){onlinePreviewBytes_=std::move(result.previewBytes);onlinePreviewData_=std::move(result.previewData);}
            Changed();return;
        }
        if(!result.download){
            onlineCandidates_=std::move(result.search.candidates);onlineError_=std::move(result.search.error);Changed();return;
        }
        onlineError_=result.error;
        if(!onlineError_.empty()){
            if(!result.failedBytes.empty()&&Same(OnlineFolder(result.gameId),result.folder)){
                onlineFailedId_=result.candidate;onlineFailedBytes_=std::move(result.failedBytes);onlineFailedFolder_=result.folder;onlineFailedLandscape_=onlineLandscape_;
            }
            Changed();return;
        }
        const auto currentFolder=OnlineFolder(result.gameId);
        if(result.downloads){
            const auto downloads=OnlineDownloadsDirectory(downloadsForTest_);
            if(!Same(currentFolder,result.folder)||!File(result.path)||downloads.empty()||!Same(result.path.parent_path(),downloads)){
                onlineError_="game-changed";Changed();return;
            }
            onlineTransferName_=U(result.path.filename().native());onlineSavedLocation_="downloads";Changed();
            RevealDownloadedPoster(hwnd_,result.path,host_.revealFolder);return;
        }
        const auto value=U(result.path.native());
        const auto expected=currentFolder;
        if(value.empty()||!Same(currentFolder,result.folder)||expected.empty()||!File(result.path)||!Same(result.path.parent_path(),expected)){
            onlineError_="game-changed";Changed();return;
        }
        onlineSavedLocation_="game";
        if(singleCover_){
            const auto prior=customCover_,priorOnline=singleOnlineSelection_;customCover_=value;singleOnlineSelection_=selectedId_;
            if(!Save()){customCover_=prior;singleOnlineSelection_=priorOnline;onlineError_="save-settings";Changed();return;}
            ClearCover();onlineSaved_=true;ClearOnlineFailure();Changed();return;
        }
        const auto previous=wallCovers_.find(result.gameId);const auto old=previous==wallCovers_.end()?std::string{}:previous->second;
        const bool wasOnline=onlineCoverIds_.count(result.gameId)!=0;
        wallCovers_[result.gameId]=value;onlineCoverIds_.insert(result.gameId);
        if(!Save()){
            if(old.empty())wallCovers_.erase(result.gameId);else wallCovers_[result.gameId]=old;
            if(!wasOnline)onlineCoverIds_.erase(result.gameId);onlineError_="save-settings";Changed();return;
        }
        wallCoverAvailable_.insert(result.gameId);onlineSaved_=true;ClearOnlineFailure();artCache_.Stop();artWanted_.clear();artDirty_=false;Changed();
    }
    bool ChooseWallCover(const std::string& id,HWND owner){
        if(!WallId(id)||Index(id)<0)return false;
        if(!owner)owner=hwnd_;if(!owner&&!pickOverride_)return false;
        if(!wallCovers_.count(id)&&wallCovers_.size()>=maxWallCovers){error_="cover-limit";Changed();return false;}
        const fs::path chosen=pickOverride_?fs::path(pickOverride_(owner)):PickImage(owner);
        if(chosen.empty())return true;
        const auto path=ValidImage(chosen);const auto value=U(path.native());
        if(path.empty()||value.empty()||value.size()>maxFolderBytes||!LargeArt(path)){error_="invalid-cover";Changed();return false;}
        if(Index(id)<0)return false; // a refresh may run during native picker
        const auto previous=wallCovers_.find(id);const auto old=previous==wallCovers_.end()?std::string{}:previous->second;
        const bool wasOnline=onlineCoverIds_.erase(id)!=0;
        wallCovers_[id]=value;
        if(!Save()){if(old.empty())wallCovers_.erase(id);else wallCovers_[id]=old;if(wasOnline)onlineCoverIds_.insert(id);Changed();return false;}
        wallCoverAvailable_.insert(id);
        // Keep source files intact. Refresh the bounded wall thumbnail cache
        // since the selected file may have replaced its prior contents.
        artCache_.Stop();artWanted_.clear();artDirty_=false;Changed();return true;
    }
    bool ResetWallCover(const std::string& id){
        if(!WallId(id)||Index(id)<0)return false;
        const auto i=wallCovers_.find(id);if(i==wallCovers_.end())return true;
        const auto old=i->second;wallCovers_.erase(i);const bool wasOnline=onlineCoverIds_.erase(id)!=0;
        if(!Save()){wallCovers_[id]=old;if(wasOnline)onlineCoverIds_.insert(id);Changed();return false;}
        wallCoverAvailable_.erase(id);artWanted_.clear();Changed();return true;
    }
    bool ChooseCover(HWND owner){
        if(!owner)owner=hwnd_;if(!owner&&!pickOverride_)return false;
        const fs::path chosen=pickOverride_?fs::path(pickOverride_(owner)):PickImage(owner);
        if(chosen.empty())return true;
        const auto path=ValidImage(chosen);const auto value=U(path.native());
        if(path.empty()||value.empty()||value.size()>maxFolderBytes){error_="invalid-cover";Changed();return false;}
        // A user explicitly selected this bounded local image. Validate by
        // decoding before committing the file reference, not just by suffix.
        const auto bitmap=LargeArt(path);
        if(!bitmap){error_="invalid-cover";Changed();return false;}
        const auto old=customCover_,priorOnline=singleOnlineSelection_;customCover_=value;singleOnlineSelection_.clear();CloseOnlineState();
        if(!Save()){customCover_=old;singleOnlineSelection_=priorOnline;Changed();return false;}
        ClearCover();customUsable_=true;customCheck_=GetTickCount64();
        coverBitmap_=bitmap;coverBitmapId_=selectedId_;coverLoadedPath_=path;coverSource_="custom";
        coverDesired_={path,"custom"};coverDesiredId_=selectedId_;Changed();return true;
    }
    ArtChoice DesiredArt(bool horizontal){
        std::vector<ArtChoice> choices;
        const auto add=[&](const fs::path& path,const char* source){
            if(path.empty()||std::any_of(failedCoverPaths_.begin(),failedCoverPaths_.end(),[&](const auto& p){return Same(p,path);})||
               std::any_of(choices.begin(),choices.end(),[&](const auto& p){return Same(p.path,path);}))return;
            choices.push_back({path,source});
        };
        if(!customCover_.empty()){
            const auto now=GetTickCount64();
            if(!customCheck_||now-customCheck_>=2000){
                customCheck_=now;const auto canonical=ValidImage(fs::path(W(customCover_)));const bool old=customUsable_;
                customUsable_=!canonical.empty();
                if(!customUsable_&&(coverSource_=="custom"||coverSource_=="online")){coverBitmap_.reset();coverSource_.clear();coverLoadedPath_.clear();}
                if(customUsable_&&!old)failedCoverPaths_.erase(std::remove_if(failedCoverPaths_.begin(),failedCoverPaths_.end(),[&](const auto& p){return Same(p,canonical);}),failedCoverPaths_.end());
            }
            if(customUsable_)add(fs::path(W(customCover_)),singleOnlineSelection_==selectedId_&&!singleOnlineSelection_.empty()?"online":"custom");
        }
        if(LocalSelected()){
            const int matchIndex=programSteamId_.empty()?-1:Index(programSteamId_);const auto* matched=matchIndex>=0?&games_[static_cast<size_t>(matchIndex)]:nullptr;
            if(horizontal){add(programLandscape_,"installed");add(programPortrait_,"installed");if(matched){add(matched->landscape,"steam");add(matched->cover,"steam");}else{add(programSteamLandscape_,"steam");add(programSteamPortrait_,"steam");}}
            else{add(programPortrait_,"installed");add(programLandscape_,"installed");if(matched){add(matched->cover,"steam");add(matched->landscape,"steam");}else{add(programSteamPortrait_,"steam");add(programSteamLandscape_,"steam");}}
        }
        const auto i=Index(selectedId_);
        if(i>=0){
            const auto& g=games_[static_cast<size_t>(i)];
            // First use a matching known cover in the actual installation,
            // then Steam's matching locally cached official image. Other
            // available proportions are cropped, never distorted.
            if(horizontal){add(g.installedLandscape,"installed");add(g.landscape,"steam");add(g.installedPortrait,"installed");add(g.cover,"steam");}
            else{add(g.installedPortrait,"installed");add(g.cover,"steam");add(g.installedLandscape,"installed");add(g.landscape,"steam");}
        }
        return choices.empty()?ArtChoice{}:choices.front();
    }
    void RequestCover(const ArtChoice& desired){
        coverDesired_=desired;coverDesiredId_=selectedId_;
        if(coverBitmap_&&coverBitmapId_!=selectedId_){coverBitmap_.reset();coverSource_.clear();coverLoadedPath_.clear();}
        if(desired.path.empty()){
            coverBitmap_.reset();coverSource_.clear();coverLoadedPath_.clear();return;
        }
        if(coverBitmap_&&Same(coverLoadedPath_,desired.path))return;
        if(!hwnd_||!visible_||coverFuture_.valid())return;
        if(!EnsureScanWindow()||!SetTimer(scanWindow_,coverTimer,80,nullptr)){failedCoverPaths_.push_back(desired.path);error_="cover-load";return;}
        coverInFlight_=desired;coverInFlightId_=selectedId_;
        try{
            coverFuture_=std::async(std::launch::async,[path=desired.path]{try{return LargeArt(path);}catch(...){return std::shared_ptr<const WidgetBitmap>{};}});
        }catch(...){KillTimer(scanWindow_,coverTimer);failedCoverPaths_.push_back(desired.path);error_="cover-load";}
    }
    void FinishCover(){
        if(!coverFuture_.valid()){if(scanWindow_)KillTimer(scanWindow_,coverTimer);return;}
        if(coverFuture_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        auto bitmap=coverFuture_.get();if(scanWindow_)KillTimer(scanWindow_,coverTimer);
        if(hwnd_&&visible_&&coverDesiredId_==coverInFlightId_&&Same(coverDesired_.path,coverInFlight_.path)){
            if(bitmap){
                coverBitmap_=std::move(bitmap);coverBitmapId_=coverInFlightId_;coverLoadedPath_=coverInFlight_.path;coverSource_=coverInFlight_.source;
            }else{
                failedCoverPaths_.push_back(coverInFlight_.path);
                if(Same(coverLoadedPath_,coverInFlight_.path)){coverBitmap_.reset();coverLoadedPath_.clear();coverSource_.clear();}
            }
        }
        Changed();
    }
    void DrawSingle(WidgetCanvas& c,float w,float h){
        // Artwork itself is borderless and fills the material body. The
        // separate 28 DIP transparent title gutter never resizes the image
        // or native HWND, and carries no title in the idle state.
        constexpr float titleSpace=28;
        const WidgetRect body{0,0,std::max(1.f,w),std::max(1.f,h-titleSpace)};
        coverMediaBounds_=body;
        const float natural=platform::windows::widget_corner::PanelRadius(platform::windows::glass_scope::None,body.width,body.height);
        const float requested=host_.cornerRadius?host_.cornerRadius(body.width,body.height):natural;
        const float radius=coverRadius_=std::clamp(std::isfinite(requested)?requested:natural,0.f,std::min(body.width,body.height)*.5f);
        const bool horizontal=body.width>body.height*1.08f;
        RequestCover(DesiredArt(horizontal));
        if(!hover_settings::Get(HoverScope()).item)coverMotion_=coverHovered_?1.f:0.f;
        const bool ready=coverBitmap_&&coverBitmapId_==selectedId_;
        const int index=Index(selectedId_);const float q=coverMotion_;
        coverHit_=ready||(LocalSelected()&&!program_.exe.empty())?body:WidgetRect{};
        if(ready){
            const float scale=std::max(body.width/static_cast<float>(coverBitmap_->width),body.height/static_cast<float>(coverBitmap_->height))*(1.f+hover_settings::ItemAmount(HoverScope(),.025f*q));
            const float imageW=static_cast<float>(coverBitmap_->width)*scale,imageH=static_cast<float>(coverBitmap_->height)*scale;
            if(c.PushRoundedClip(body,radius)){
                c.ImageFrame(coverBitmap_,{body.x+(body.width-imageW)*.5f,body.y+(body.height-imageH)*.5f,imageW,imageH},1,true);
                c.PopClip();
            }
            if((LocalSelected()||index>=0)&&q>.01f&&c.PushClip({0,body.height,w,std::min(titleSpace,std::max(0.f,h-body.height))})){
                const float y=body.height+2*q;
                const auto name=LocalSelected()?ProgramLabel():GameLabel(games_[static_cast<size_t>(index)]);
                const float size=std::clamp(body.width*.043f,12.f,18.f);
                c.Text(name,{7,y+1,w-12,24},size,0x101820,q*.82f,true,WidgetTextAlign::Center);
                c.Text(name,{6,y,w-12,24},size,0xffffff,q,true,WidgetTextAlign::Center);
                c.PopClip();
            }
        }else{
            // Only an actionable empty/missing state, not fabricated art.
            const std::wstring text=coverFuture_.valid()?L"\u8bfb\u53d6\u672c\u5730\u5c01\u9762\u2026":
                LocalSelected()?(program_.exe.empty()?L"\u542f\u52a8\u7a0b\u5e8f\u4e0d\u53ef\u7528\uff0c\u53f3\u952e\u91cd\u9009":L"\u672a\u53d1\u73b0\u5c01\u9762\uff0c\u53f3\u952e\u8bbe\u7f6e\u81ea\u5b9a\u4e49\u5c01\u9762"):
                index>=0?L"\u672a\u53d1\u73b0\u672c\u5730\u5c01\u9762\uff0c\u8bf7\u6253\u5f00 Steam \u6e38\u620f\u5e93\u5237\u65b0":L"\u53f3\u952e\u8bbe\u7f6e\u9009\u62e9\u6e38\u620f\u6216\u6dfb\u52a0\u5c01\u9762";
            c.WrappedText(text,{8,body.height*.42f,std::max(2.f,w-16),44},12,0xffffff,.74f,WidgetTextWeight::Normal,WidgetTextAlign::Center,true);
        }
    }

    std::optional<LRESULT> CoverEvent(HWND h,UINT msg,WPARAM w,LPARAM l){
        const UINT dpi=GetDpiForWindow(h);const float scale=96.f/static_cast<float>(dpi?dpi:96);
        const float x=GET_X_LPARAM(l)*scale,y=GET_Y_LPARAM(l)*scale;
        if(msg==WM_TIMER&&w==motionTimer){
            const auto frameDone=motionFrames_.FinishFrame();if(!motionTimerActive_||!visible_)return 0;
            if(!hover_settings::Get(HoverScope()).item){StaticHover();motionFrames_.Stop();motionTimerActive_=false;lastTick_=0;Paint();return 0;}
            const auto now=VisualAnimationMilliseconds();const float ms=static_cast<float>(lastTick_?std::clamp(now-lastTick_,.5,50.):16.);
            lastTick_=now;const float target=coverHovered_?1.f:0.f;coverMotion_+=(target-coverMotion_)*(1.f-std::exp(-ms/50.f*hover_settings::Rate(HoverScope())));
            if(std::abs(target-coverMotion_)<.015f){coverMotion_=target;if(hwnd_)motionFrames_.Stop();motionTimerActive_=false;lastTick_=0;}
            Paint();return 0;
        }
        if(msg==WM_MOUSEMOVE){const bool next=Inside(coverHit_,x,y);if(next!=coverHovered_){coverHovered_=next;Animate();if(!hover_settings::Get(HoverScope()).item)Paint();}return {};}
        if(msg==WM_MOUSELEAVE){if(coverHovered_){coverHovered_=false;Animate();if(!hover_settings::Get(HoverScope()).item)Paint();}return {};}
        if((msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP)&&Inside(coverHit_,x,y))return 0;
        if(msg==WM_LBUTTONDBLCLK&&Inside(coverHit_,x,y)){
            const auto i=Index(selectedId_);
            if(LocalSelected())LaunchProgram();
            else if(i>=0&&coverBitmap_&&coverBitmapId_==selectedId_)Launch(i);
            return 0;
        }
        return {};
    }

    float ScaleOf(int index)const{
        const auto found=scales_.find(index);
        return found==scales_.end()?1.f:std::clamp(found->second.value,1.f,wallMaxScale_);
    }
    int Hit(float x,float y)const{
        if(x<8||x>=8+rowViewport_)return -1;
        for(const auto& card:cards_){
            auto r=card.r;if(card.index==hover_){r.x-=2;r.y-=2;r.width+=4;r.height+=25;}
            if(Inside(r,x,y))return card.index;
        }
        return -1;
    }
    void AnchorPointer(float x,float y){
        pointerRow_=-1;
        if(rowStride_<=0||wallRowPitch_<=0||x<8||x>=8+rowViewport_||y<8)return;
        const int row=static_cast<int>((y-8)/wallRowPitch_);
        if(row<0||row>=gridRows_)return;
        // Map the pointer in the current animated card back to its rest
        // coordinate, just as DockWindow::RestOf does on its icon strip.
        const Card* nearest=nullptr;float distance=0;
        for(const auto& card:cards_)if(card.row==row){
            const float d=std::abs(x-(card.r.x+card.r.width*.5f));
            if(!nearest||d<distance){nearest=&card;distance=d;}
        }
        if(!nearest||distance>nearest->r.width*.5f+12||y>8+static_cast<float>(row)*wallRowPitch_+wallBodySpace_+22)return;
        const float fraction=std::clamp((x-nearest->r.x)/std::max(1.f,nearest->r.width),0.f,1.f);
        anchorRest_=static_cast<float>(nearest->column)*rowStride_+fraction*rowCardWidth_;
        pointerRow_=row;rowAnchors_[static_cast<size_t>(row)]=anchorRest_;
    }
    float ShiftTarget(int row)const{
        if(row<0||row>=gridRows_||rowStride_<=0)return 0;
        const float rest=rowAnchors_[static_cast<size_t>(row)];
        const int column=std::clamp(static_cast<int>(rest/rowStride_),0,gridColumns_-1);
        const float fraction=std::clamp((rest-static_cast<float>(column)*rowStride_)/std::max(1.f,rowCardWidth_),0.f,1.f);
        const size_t first=static_cast<size_t>(row)*static_cast<size_t>(gridColumns_);
        float shift=0;
        for(const auto& current:scales_){
            const int index=current.first;
            if(index<0||static_cast<size_t>(index)>=positions_.size())continue;
            const int pos=positions_[static_cast<size_t>(index)];
            if(pos<0||static_cast<size_t>(pos)<first||static_cast<size_t>(pos)>=first+static_cast<size_t>(gridColumns_))continue;
            const int col=pos%gridColumns_;if(col>column)continue;
            shift+=(current.second.value-1.f)*rowCardWidth_*(col==column?fraction:1.f);
        }
        if(pointerTracked_&&pointerRow_==row&&!rowScrolling_){
            const size_t pos=first+static_cast<size_t>(column);
            if(pos<shown_.size()){
                const float width=rowCardWidth_*ScaleOf(shown_[pos]);
                // Current target shift aligns pointer's fractional coordinate.
                // An edge hover must instead leave room for the complete card
                // and title (including the small lift) within the viewport.
                const float content=static_cast<float>(gridColumns_)*rowStride_-(rowStride_-rowCardWidth_);
                const float base=8.f+std::max(0.f,(rowViewport_-content)*.5f)-rowOffset_;
                const float left=base+static_cast<float>(column)*rowStride_-
                    (ScaleOf(shown_[pos])-1.f)*rowCardWidth_*fraction;
                const float lower=8.f+3.f,upper=8.f+rowViewport_-3.f;
                if(width<=upper-lower){
                    if(left<lower)shift-=lower-left;
                    else if(left+width>upper)shift+=left+width-upper;
                }
            }
        }
        return shift;
    }
    void PrepareArt(){
        if(!hwnd_||!visible_||!scanWindow_)return;
        std::vector<std::wstring> paths;
        const auto add=[&](int index){
            if(index<0||static_cast<size_t>(index)>=games_.size()||paths.size()>=maxArtPaths)return;
            const auto& game=games_[static_cast<size_t>(index)];
            const auto custom=WallCustomPath(game);
            if(!custom.empty()&&std::find(paths.begin(),paths.end(),custom)==paths.end())paths.push_back(custom);
            if(paths.size()>=maxArtPaths)return;
            const auto& file=game.cover;
            if(!file.empty()&&std::find(paths.begin(),paths.end(),file.native())==paths.end())paths.push_back(file.native());
            const auto& fallback=game.fallback;
            if(paths.size()<maxArtPaths&&!fallback.empty()&&std::find(paths.begin(),paths.end(),fallback.native())==paths.end())paths.push_back(fallback.native());
        };
        for(const auto& card:cards_)add(card.index);
        if(rowStride_>0){
            const auto around=[&](float offset){
                const int first=std::max(0,static_cast<int>(std::floor(offset/rowStride_))-3);
                const int end=std::min(gridColumns_,std::max(first,static_cast<int>(std::ceil((offset+rowViewport_)/rowStride_))+4));
                for(int col=first;col<end&&paths.size()<maxArtPaths;++col)for(int row=0;row<gridRows_;++row){
                    const size_t pos=static_cast<size_t>(row)*static_cast<size_t>(gridColumns_)+static_cast<size_t>(col);
                    if(pos<shown_.size())add(shown_[pos]);
                }
            };
            around(rowOffset_);around(rowTarget_);
        }
        std::sort(paths.begin(),paths.end());if(paths==artWanted_)return;
        const HWND receiver=scanWindow_;
        if(artCache_.SetPaths(paths,[this,receiver]{
            if(!artDirty_.exchange(true)&&!PostMessageW(receiver,artReadyMessage,0,0))artDirty_=false;
        },256))artWanted_=std::move(paths);
    }
    void Wheel(float steps){
        if(rowMax_<=0||rowStride_<=0||shown_.empty()||down_>=0||!std::isfinite(steps)||steps==0)return;
        // Move by signed rest-space distance, never recenter against the
        // viewport. This keeps wheel increments reversible, even after idle.
        const float oldTarget=rowTarget_;
        rowTarget_=std::clamp(oldTarget+steps*rowStride_,0.f,rowMax_);
        const float advance=rowTarget_-oldTarget;
        rowScrolling_=std::abs(rowTarget_-rowOffset_)>.35f||std::abs(rowVelocity_)>.1f;
        if(pointerTracked_&&pointerRow_>=0){
            const size_t first=static_cast<size_t>(pointerRow_)*static_cast<size_t>(gridColumns_);
            if(first<shown_.size()){
                const size_t count=std::min(static_cast<size_t>(gridColumns_),shown_.size()-first);
                // Advance the logical hover by the same distance as the
                // viewport, preserving its fractional position under the
                // physical pointer. The Dock springs absorb width changes.
                const float last=static_cast<float>(count-1)*rowStride_+rowCardWidth_;
                anchorRest_=std::clamp(anchorRest_+advance,0.f,last);
                const int col=std::clamp(static_cast<int>(std::lround((anchorRest_-rowCardWidth_*.5f)/rowStride_)),0,static_cast<int>(count)-1);
                anchorGame_=shown_[first+static_cast<size_t>(col)];
                rowAnchors_[static_cast<size_t>(pointerRow_)]=anchorRest_;
            }
        }
        Animate();
        Paint();
    }
    void StaticHover(){
        if(singleCover_)coverMotion_=coverHovered_?1.f:0.f;
        else{scales_.clear();for(auto& shift:rowShifts_)shift={};for(const auto& card:cards_)motion_[card.index]=card.index==hover_?1.f:0.f;}
    }
    void Animate(){
        if(!hover_settings::Get(HoverScope()).item){
            StaticHover();
            if(singleCover_||!rowScrolling_){if(hwnd_&&motionTimerActive_)motionFrames_.Stop();motionTimerActive_=false;lastTick_=0;lastWallTick_=0;return;}
        }
        if(hwnd_&&visible_){
            if(!lastTick_)lastTick_=VisualAnimationMilliseconds();
            if(lastWallTick_<=0)lastWallTick_=AnimationSeconds();
            // Resetting a Win32 timer on every pointer/wheel message delays
            // its next callback indefinitely during high-rate input.
            if(!motionTimerActive_)motionTimerActive_=motionFrames_.Start(hwnd_,motionTimer,16);
        }
    }
    void Tick(){
        const double now=AnimationSeconds();
        const float dt=std::clamp(static_cast<float>(lastWallTick_>0?now-lastWallTick_:.016),.0005f,.10f);
        lastWallTick_=now;bool active=false;
        if(rowScrolling_){
            DockSpring slide{rowOffset_,rowVelocity_};
            rowScrolling_=slide.Step(rowTarget_,dt,SlideOmega,SlideZeta,.35f,false);
            rowOffset_=std::clamp(slide.value,0.f,rowMax_);rowVelocity_=slide.velocity;
            if(rowOffset_!=slide.value){rowVelocity_=0;if(rowOffset_==rowTarget_)rowScrolling_=false;}
            if(!rowScrolling_){rowOffset_=rowTarget_;rowVelocity_=0;anchorGame_=-1;}
            active|=rowScrolling_;
        }
        const bool itemMotion=hover_settings::Get(HoverScope()).item!=0;
        if(!itemMotion)StaticHover();
        if(down_<0&&itemMotion){
            if(pointerTracked_&&pointerRow_>=0&&rowStride_>0){
                const int center=static_cast<int>(anchorRest_/rowStride_);
                for(int col=std::max(0,center-3);col<std::min(gridColumns_,center+4);++col){
                    const size_t pos=static_cast<size_t>(pointerRow_)*static_cast<size_t>(gridColumns_)+static_cast<size_t>(col);
                    if(pos<shown_.size())scales_.try_emplace(shown_[pos],DockSpring{1,0});
                }
            }
            for(auto i=scales_.begin();i!=scales_.end();){
                float target=1.f;const int index=i->first;
                if(pointerTracked_&&pointerRow_>=0&&index>=0&&static_cast<size_t>(index)<positions_.size()&&positions_[static_cast<size_t>(index)]>=0&&rowStride_>0){
                    const int pos=positions_[static_cast<size_t>(index)];
                    if(pos/gridColumns_==pointerRow_){
                        const float distance=std::abs(anchorRest_-(static_cast<float>(pos%gridColumns_)*rowStride_+rowCardWidth_*.5f));
                        const float t=distance/(rowStride_*2.8f); // Dock's actual two-neighbor reach
                        if(t<1){const float falloff=(1-t*t)*(1-t*t);target=1+(wallMaxScale_-1)*falloff;}
                    }
                }
                const bool moving=i->second.Step(target,dt*hover_settings::Rate(HoverScope()),MagnifyOmega,MagnifyZeta,.0005f,false);
                active|=moving;
                if(!moving&&target==1.f)i=scales_.erase(i);else ++i;
            }
            for(int row=0;row<gridRows_;++row)active|=rowShifts_[static_cast<size_t>(row)].Step(ShiftTarget(row),rowScrolling_?dt:dt*hover_settings::Rate(HoverScope()),SlideOmega,SlideZeta,.05f,false);
        }
        const float mix=1.f-std::exp(-dt*20.f*hover_settings::Rate(HoverScope()));
        if(itemMotion)for(const auto& card:cards_){
            auto& q=motion_[card.index];const float target=card.index==hover_?1.f:0.f;q+=(target-q)*mix;
            if(std::abs(q-target)<.015f)q=target;else active=true;
        }
        if(!active&&hwnd_){motionFrames_.Stop();motionTimerActive_=false;lastWallTick_=0;lastTick_=0;}
        Paint();
    }

    WidgetRect PresentedPoster(const Card& card)const{
        const auto i=motion_.find(card.index);const float lift=i==motion_.end()?0.f:hover_settings::ItemAmount(HoverScope(),i->second*2.f);
        return {card.r.x-lift,card.r.y-lift,card.r.width+lift*2,card.r.height+lift*2};
    }
    WidgetRect VisiblePoster(const Card& card)const{
        const auto r=PresentedPoster(card);const float left=std::max(r.x,8.f),right=std::min(r.x+r.width,8.f+rowViewport_);
        return {left,r.y,std::max(0.f,right-left),r.height};
    }
    void ComputeWallMediaBounds(){
        wallMediaBounds_.reset();wallFirstVisibleRow_=gridRows_;wallLastVisibleRow_=-1;
        for(const auto& card:cards_){
            const auto r=VisiblePoster(card);if(r.width<=0||r.height<=0)continue;
            wallFirstVisibleRow_=std::min(wallFirstVisibleRow_,card.row);wallLastVisibleRow_=std::max(wallLastVisibleRow_,card.row);
            if(!wallMediaBounds_){wallMediaBounds_=r;continue;}
            auto& b=*wallMediaBounds_;const float left=std::min(b.x,r.x),top=std::min(b.y,r.y);
            b={left,top,std::max(b.x+b.width,r.x+r.width)-left,std::max(b.y+b.height,r.y+r.height)-top};
        }
    }
    void DrawCard(WidgetCanvas& c,const Card& card){
        const auto& game=games_[card.index];const float motion=motion_[card.index];
        const auto r=PresentedPoster(card);
        const float reveal=motion*18;WidgetRect full{r.x,r.y,r.width,r.height+reveal};
        c.Rounded({full.x+1,full.y+3+motion*2,full.width,full.height},8,0x09131b,.30f+motion*.18f);
        c.Rounded(full,7,0x172535,.88f);
        const auto custom=WallCustomPath(game);
        auto image=custom.empty()?std::shared_ptr<const WidgetBitmap>{}:artCache_.Find(custom);
        if(!image&&!game.cover.empty())image=artCache_.Find(game.cover.native());
        if(!image&&!game.fallback.empty())image=artCache_.Find(game.fallback.native());
        // The small prepared-bitmap cache supports 128 posters; ImageFrame
        // is limited to three (intended for large live media frames).
        if(image)c.ImageBitmap(image,r,1,0);
        else{
            c.Rounded(r,7,0x284265,.92f);
            // No permanently exposed name on the desktop, including missing
            // cached artwork. Hover reveals the same title as a real cover.
            const float side=std::min(r.width,r.height)*.35f;
            const WidgetRect glyph{r.x+(r.width-side)/2,r.y+(r.height-side)/2,side,side};
            c.Rounded(glyph,side*.18f,0x8ca3c0,.24f);
            c.Line(glyph.x+side*.28f,glyph.y+side*.5f,glyph.x+side*.72f,glyph.y+side*.5f,0xffffff,.42f,1.4f);
            c.Line(glyph.x+side*.5f,glyph.y+side*.28f,glyph.x+side*.5f,glyph.y+side*.72f,0xffffff,.42f,1.4f);
        }
        if(reveal>1&&c.PushClip({r.x+1,r.y+r.height-1,r.width-2,reveal+1})){
            c.Rounded({r.x+1,r.y+r.height-5,r.width-2,23},5,0x122b3d,.96f);
            c.Text(GameLabel(game),{r.x+3,r.y+r.height+1,r.width-6,17},10,0xffffff,motion,false,WidgetTextAlign::Center);
            c.PopClip();
        }
        if(motion>.01f){
            c.Line(r.x+7,r.y+1,r.x+r.width-7,r.y+1,0xffffff,.29f*motion,.9f);
            // Outline follows the currently drawn poster, never the title gutter.
            Rim(c,{r.x+1,r.y+1,r.width-2,r.height-2},std::max(.45f,motion));
        }else if(card.index==down_||card.index==over_){
            Rim(c,{r.x+1,r.y+1,r.width-2,r.height-2},.65f);
        }
        if(drag_&&card.index==over_&&card.index!=down_)c.Rounded(full,7,0x71d8f0,.14f);
    }
    bool Hide(int i,bool hide){
        if(i<0||static_cast<size_t>(i)>=games_.size())return false;
        const auto id=games_[i].id;const bool old=hidden_.count(id)!=0;
        if(old==hide)return true;
        if(hide&&hidden_.size()>=maxStoredIds){error_="hidden-limit";Changed();return false;}
        if(hide)hidden_.insert(id);else hidden_.erase(id);
        if(!Save()){if(old)hidden_.insert(id);else hidden_.erase(id);Changed();return false;}
        ResetInteraction();Changed();return true;
    }
    bool Reorder(int from,int to){
        if(from<0||to<0||static_cast<size_t>(from)>=games_.size()||static_cast<size_t>(to)>=games_.size())return false;
        if(from==to)return true;
        auto old=order_;
        if(from<to)std::rotate(games_.begin()+from,games_.begin()+from+1,games_.begin()+to+1);
        else std::rotate(games_.begin()+to,games_.begin()+from,games_.begin()+from+1);
        const auto undo=[&]{
            if(from<to)std::rotate(games_.begin()+from,games_.begin()+to,games_.begin()+to+1);
            else std::rotate(games_.begin()+to,games_.begin()+to+1,games_.begin()+from+1);
            order_=old;
        };
        // Replace slots for currently discovered IDs without discarding slots
        // for previously known games from missing or removed folders. Append
        // newly discovered games not covered by old slots.
        std::set<std::string> current;
        for(const auto& game:games_)current.insert(game.id);
        order_.clear();size_t next=0;
        for(const auto& id:old){
            if(current.count(id)){if(next<games_.size())order_.push_back(games_[next++].id);}
            else order_.push_back(id);
        }
        while(next<games_.size())order_.push_back(games_[next++].id);
        if(order_.size()>maxStoredIds){undo();error_="order-limit";Changed();return false;}
        if(!Save()){undo();Changed();return false;}
        ResetInteraction();Changed();return true;
    }

    void Launch(int i){
        if(i<0||static_cast<size_t>(i)>=games_.size())return;
        const auto& game=games_[i];const auto& id=game.id;if(hidden_.count(id))return;
        if(!game.program.empty()){
            const auto program=ResolveProgram(game.program);
            if(program.exe.empty()){error_="invalid-program";Changed();return;}
            if(launchOverride_){launchOverride_(U(program.launch.native()));return;}
            const auto working=program.exe.parent_path();
            if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_,L"open",program.launch.c_str(),nullptr,working.c_str(),SW_SHOWNORMAL))<=32){error_="launch-program";Changed();}
            return;
        }
        if(!Id(id))return;
        if(launchOverride_){launchOverride_(id);return;}
        const auto uri=L"steam://rungameid/"+W(id);
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_,L"open",uri.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(hwnd_,L"\u65e0\u6cd5\u901a\u8fc7 Steam \u542f\u52a8\u8be5\u6e38\u620f\u3002",L"\u6e38\u620f\u5899",MB_ICONWARNING);
    }
    fs::path menuFolder_;
    std::string path_,error_,menuGameId_;std::vector<std::string> folders_;bool automatic_=true,singleCover_=false;
    LocalSettingsFileStore files_;std::vector<std::string> order_;std::set<std::string> hidden_;
    std::vector<Game> games_;std::future<ScanResult> scan_;
    OrganizerIconCache artCache_{Art,true,maxArtPaths,false,16u*1024u*1024u};std::atomic_bool artDirty_{false};std::vector<std::wstring> artWanted_;std::map<int,float> motion_;std::vector<Card> cards_;std::optional<WidgetRect> wallMediaBounds_;int wallFirstVisibleRow_=0,wallLastVisibleRow_=-1;std::vector<int> shown_,positions_;std::map<int,DockSpring> scales_;std::vector<DockSpring> rowShifts_;std::vector<float> rowAnchors_;
    HWND hwnd_=nullptr,scanWindow_=nullptr;
    bool loaded_=false,detected_=false,rescan_=false,rescanForce_=false,visible_=true,drag_=false;
    int hover_=-1,down_=-1,over_=-1,anchorGame_=-1,pointerRow_=-1,gridRows_=0,gridColumns_=0;float startX_=0,startY_=0;
    bool rowScrolling_=false,pointerTracked_=false,remapPointer_=false,shownDirty_=true,motionTimerActive_=false;
    float rowOffset_=0,rowTarget_=0,rowVelocity_=0,rowMax_=0,rowStride_=0,rowViewport_=0,rowCardWidth_=0,rowCardHeight_=0,pointerX_=0,pointerY_=0,anchorRest_=0,wallMaxScale_=1.32f,wallRowPitch_=0,wallBodySpace_=0;
    VisualFrameTimer motionFrames_;
    ULONGLONG lastWheel_=0;double lastTick_=0,lastWallTick_=0;
    std::string selectedId_,customCover_,programPath_,programSteamId_,singleOnlineSelection_;ProgramInfo program_;std::wstring programTitle_;fs::path programPortrait_,programLandscape_,programSteamPortrait_,programSteamLandscape_;std::map<std::string,std::string> aliases_,wallCovers_,localPrograms_;unsigned importAdded_=0,importSkipped_=0;std::vector<fs::path> folderCandidates_;std::vector<std::string> folderCandidateNames_;std::set<std::string> wallCoverAvailable_,onlineCoverIds_;
    std::function<void(const std::string&)> launchOverride_;std::function<std::wstring(HWND)> pickOverride_,programPickOverride_,folderPickOverride_;
    online_game_cover::Transport onlineTransport_;bool failGameWriteForTest_=false;std::wstring downloadsForTest_;std::future<OnlineResult> onlineFuture_;std::future<ThumbResult> thumbFuture_;std::shared_ptr<online_game_cover::CancelSignal> thumbCancel_;unsigned thumbEpoch_=0;std::map<std::string,Thumbnail> onlineThumbs_;
    std::shared_ptr<online_game_cover::CancelSignal> onlineCancel_;
    std::string onlineFailedId_,onlineFailedBytes_,onlineTransferName_;fs::path onlineFailedFolder_;bool onlineFailedLandscape_=false;
    std::string onlineGameId_,onlineQuery_,onlineMode_="idle",onlineError_,onlinePreviewId_,onlinePreviewBytes_,onlinePreviewData_,onlineSource_="all",onlineSavedLocation_;bool onlineSaved_=false,onlineLandscape_=false,onlinePreviewLandscape_=false;
    std::vector<online_game_cover::Candidate> onlineCandidates_;
    std::future<std::shared_ptr<const WidgetBitmap>> coverFuture_;std::shared_ptr<const WidgetBitmap> coverBitmap_;
    ArtChoice coverDesired_,coverInFlight_;std::string coverDesiredId_,coverInFlightId_,coverBitmapId_,coverSource_;
    fs::path coverLoadedPath_;std::vector<fs::path> failedCoverPaths_;
    ULONGLONG customCheck_=0;bool customUsable_=false,coverHovered_=false;float coverMotion_=0;
    WidgetRect coverHit_{};
    std::optional<WidgetRect> coverMediaBounds_;
    float coverRadius_=0.f;
};
}
std::unique_ptr<CanvasFeature> MakeSteamCanvasFeature(const std::string& path){return std::make_unique<Steam>(path);}
std::unique_ptr<CanvasFeature> MakeSteamCanvasFeatureForTest(const std::string& path,std::function<std::wstring(HWND)> picker,std::function<std::wstring(HWND)> programPicker,std::function<std::wstring(HWND)> folderPicker,std::function<void(const std::string&)> launch,online_game_cover::Transport onlineFixture,bool failGameWriteForTest,std::wstring downloadsForTest){return std::make_unique<Steam>(path,false,std::move(launch),std::move(picker),std::move(programPicker),std::move(folderPicker),std::move(onlineFixture),failGameWriteForTest,std::move(downloadsForTest));}
std::unique_ptr<CanvasFeature> MakeGameCoverCanvasFeature(const std::string& path){return std::make_unique<Steam>(path,true);}
std::unique_ptr<CanvasFeature> MakeGameCoverCanvasFeatureForTest(const std::string& path,std::function<void(const std::string&)> launch,std::function<std::wstring(HWND)> picker,std::function<std::wstring(HWND)> programPicker,std::function<std::wstring(HWND)> folderPicker,online_game_cover::Transport onlineFixture,bool failGameWriteForTest,std::wstring downloadsForTest){return std::make_unique<Steam>(path,true,std::move(launch),std::move(picker),std::move(programPicker),std::move(folderPicker),std::move(onlineFixture),failGameWriteForTest,std::move(downloadsForTest));}
}
