#include "apps/shell/legacy_visual_renderer.h"
#include <algorithm>
#include <vector>
#include <filesystem>
#include "platform/windows/widget_ui/widget_layer_order.h"
#include "platform/windows/local_settings_file_store.h"
#include "vendor/nlohmann/json.hpp"
namespace lume::shell::canvas_renderer {
namespace layers=platform::windows::widget_layers;
namespace {
constexpr wchar_t MirrorClass[]=L"AyuLegacyVisualMirror";
LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATEANDEAT;
    if(m==WM_NCHITTEST)return HTTRANSPARENT;
    return DefWindowProcW(h,m,w,l);
}
DWORD Pid(HWND h){DWORD p=0;GetWindowThreadProcessId(h,&p);return p;}
bool Above(HWND a,HWND b){for(HWND w=GetWindow(a,GW_HWNDNEXT);w;w=GetWindow(w,GW_HWNDNEXT))if(w==b)return true;return false;}
bool Register(){
    WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=Proc;c.lpszClassName=MirrorClass;
    return RegisterClassW(&c)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}
}
struct LegacyVisualRenderer::Surface {
    Handle mapping;MirrorFrame* frame=nullptr;HWND owner=nullptr,child=nullptr;UINT_PTR token=0;
    unsigned capacity=0,role=0;LONG rendered=0,width=0,height=0;
    HDC dc=nullptr;HBITMAP dib=nullptr;HGDIOBJ prev=nullptr;void* pixels=nullptr;
    layers::HitAlpha alpha;
    std::vector<uint8_t> desiredClip,publishedClip;
    RECT desiredRect{},publishedRect{};
    bool PublishClip(){
        const auto sequence=AtomicRead(&frame->clipGeneration);
        const bool rejected=sequence&&sequence==AtomicRead(&frame->clipReject);
        if(!rejected&&sequence!=AtomicRead(&frame->clipAck))return false;
        if(!rejected&&desiredClip.empty()&&publishedClip.empty())return true;
        if(!rejected&&desiredClip==publishedClip&&EqualRect(&desiredRect,&publishedRect))return true;
        if(desiredClip.size()>(capacity+7u)/8u)return false;
        if(!desiredClip.empty())std::memcpy(ClipPixels(frame),desiredClip.data(),desiredClip.size());
        frame->clipX=desiredRect.left;frame->clipY=desiredRect.top;
        frame->clipWidth=desiredRect.right-desiredRect.left;frame->clipHeight=desiredRect.bottom-desiredRect.top;
        frame->clipBytes=static_cast<DWORD>(desiredClip.size());
        publishedClip=desiredClip;publishedRect=desiredRect;
        InterlockedExchange(&frame->clipGeneration,sequence==LONG_MAX?1:sequence+1);
        return false;
    }
    ~Surface(){Suspend();if(frame){InterlockedExchange(&frame->ready,0);InterlockedExchange(&frame->visible,0);UnmapViewOfFile(frame);}}
    bool Valid(DWORD pid)const{
        return frame&&AtomicRead(&frame->closed)==0&&IsWindow(owner)&&Pid(owner)==pid&&Role(owner)==role&&
            GetPropW(owner,MirrorOwnerProp)==reinterpret_cast<HANDLE>(token)&&frame->ownerPid==pid&&
            frame->owner==reinterpret_cast<UINT_PTR>(owner)&&frame->token==token;
    }
    void DropDib(){if(dc){if(prev)SelectObject(dc,prev);DeleteDC(dc);}if(dib)DeleteObject(dib);dc=nullptr;dib=nullptr;prev=nullptr;pixels=nullptr;width=height=0;}
    void Suspend(){if(frame){InterlockedExchange(&frame->ready,0);InterlockedExchange(&frame->visible,0);}
        if(child&&Pid(child)==GetCurrentProcessId())DestroyWindow(child);child=nullptr;rendered=0;DropDib();}
    bool Attach(HWND host){
        if(child&&IsWindow(child)&&GetParent(child)==host)return true;
        Suspend();
        if(!host||!Register())return false;
        child=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,MirrorClass,L"",WS_CHILD|WS_CLIPSIBLINGS,0,0,1,1,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!child||GetParent(child)!=host||GetDpiForWindow(child)!=GetDpiForWindow(host)){Suspend();return false;}
        SetPropW(child,L"AyuDesktopLegacyMirrorOwner",owner);InterlockedExchange(&frame->ready,1);return true;
    }
    bool Dib(LONG w,LONG h){
        if(dc&&w==width&&h==height)return true;DropDib();
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        dc=CreateCompatibleDC(nullptr);
        const bool local=LatestFrameRole(role);
        dib=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&pixels,local?nullptr:mapping.h,local?0:static_cast<DWORD>(sizeof(MirrorFrame)));
        if(!dc||!dib||!pixels){DropDib();return false;}
        prev=SelectObject(dc,dib);width=w;height=h;return true;
    }
    bool Tick(HWND host){
        if(!Attach(host))return false;
        LONG generation=AtomicRead(&frame->generation);
        bool uploaded=false;if(generation!=0&&generation!=rendered){
            const bool latest=LatestFrameRole(role);
            struct CopyGuard{volatile LONG* lock=nullptr;~CopyGuard(){Release();}void Release(){if(lock){InterlockedExchange(lock,0);lock=nullptr;}}} guard;
            if(latest){
                if(InterlockedCompareExchange(&frame->frameCopyLock,1,0)!=0)return true;
                guard.lock=&frame->frameCopyLock;generation=AtomicRead(&frame->generation);
            }
            const LONG w=frame->width,h=frame->height,x=frame->x,y=frame->y;
            const DWORD opacity=frame->opacity;
            RECT bounds{};GetClientRect(host,&bounds);POINT at{x,y};
            if(w<=0||h<=0||static_cast<std::uint64_t>(w)*h>capacity||opacity>255||
               !ScreenToClient(host,&at)||at.x>=bounds.right||at.y>=bounds.bottom||at.x+w<=bounds.left||at.y+h<=bounds.top||
               !Dib(w,h))return false;
            if(latest){
                std::memcpy(pixels,FramePixels(frame),static_cast<size_t>(w)*h*sizeof(uint32_t));
                // Release before Windows composition, so the parent may
                // publish fresh art even while UpdateLayeredWindow is busy.
                guard.Release();
            }
            RECT current{};
            if(!GetWindowRect(child,&current)||current.left!=x||current.top!=y||current.right!=x+w||current.bottom!=y+h)
                if(!SetWindowPos(child,nullptr,at.x,at.y,w,h,SWP_NOACTIVATE|SWP_NOZORDER))return false;
            POINT source{};SIZE size{w,h};BLENDFUNCTION blend{AC_SRC_OVER,0,static_cast<BYTE>(opacity),AC_SRC_ALPHA};
            if(!UpdateLayeredWindow(child,nullptr,nullptr,&size,dc,&source,0,&blend,ULW_ALPHA))return false;
            if(layers::AdjustableLegacy(owner,role)){
                layers::CaptureAlpha(alpha,w,h,static_cast<const uint32_t*>(pixels),static_cast<BYTE>(opacity));
            }
            rendered=generation;uploaded=true;InterlockedExchange(&frame->ack,generation);
        }
        const bool visible=rendered!=0&&IsWindowVisible(owner)&&!IsIconic(owner)&&!GetPropW(owner,L"LumeLayerSuppressed");
        if(visible&&!IsWindowVisible(child))SetWindowPos(child,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        if(!visible&&IsWindowVisible(child))ShowWindow(child,SW_HIDE);
        InterlockedExchange(&frame->visible,visible&&IsWindowVisible(child)?1:0);
        // Legacy root can move without a repaint. Follow its accepted screen
        // placement only if frame geometry still matches.
        RECT ownerRect{},childRect{};
        if(visible&&!uploaded&&GetWindowRect(owner,&ownerRect)&&GetWindowRect(child,&childRect)&&ownerRect.right-ownerRect.left==width&&ownerRect.bottom-ownerRect.top==height&&
            (ownerRect.left!=childRect.left||ownerRect.top!=childRect.top)){
            POINT desired{ownerRect.left,ownerRect.top};RECT client{};GetClientRect(host,&client);
            if(ScreenToClient(host,&desired)&&desired.x>=client.left&&desired.y>=client.top&&desired.x+width<=client.right&&desired.y+height<=client.bottom)
                SetWindowPos(child,nullptr,desired.x,desired.y,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
        }
        return true;
    }
};
LegacyVisualRenderer::LegacyVisualRenderer(DWORD pid):ownerPid_(pid){}
LegacyVisualRenderer::~LegacyVisualRenderer(){Stop();}
bool LegacyVisualRenderer::Add(HWND owner,UINT_PTR token,HANDLE mapping,unsigned capacity){
    Handle incoming(mapping);
    if(!incoming||!capacity||capacity>MirrorMaxPixels||Pid(owner)!=ownerPid_||!Role(owner)||
       !token||GetPropW(owner,MirrorOwnerProp)!=reinterpret_cast<HANDLE>(token))return false;
    auto surface=std::make_unique<Surface>();surface->mapping=std::move(incoming);
    surface->frame=static_cast<MirrorFrame*>(MapViewOfFile(surface->mapping.h,FILE_MAP_ALL_ACCESS,0,0,MirrorBytes(capacity)));
    surface->owner=owner;surface->token=token;surface->capacity=capacity;surface->role=Role(owner);
    if(!surface->frame||surface->frame->magic!=MirrorMagic||surface->frame->capacity!=capacity||!surface->Valid(ownerPid_))return false;
    surfaces_[owner]=std::move(surface);return true;
}
void LegacyVisualRenderer::SetOrderProfile(const std::string& profile){
    order_.clear();orderPath_=(std::filesystem::u8path(profile).parent_path()/L"widget-layer-order.json").u8string();
    std::string data;platform::windows::LocalSettingsFileStore files;
    if(!files.ReadBounded(orderPath_,16384,data))return;
    try{
        const auto j=nlohmann::json::parse(data);
        if(!j.is_object()||j.value("version",0)!=1||!j.contains("order")||!j["order"].is_array()||j["order"].size()>512)return;
        for(const auto& item:j["order"]){
            if(!item.is_number_unsigned()){order_.clear();return;}
            const auto scope=item.get<uint64_t>();
            if(scope>UINT32_MAX||!layers::ValidScope(static_cast<uint32_t>(scope))||
                std::find(order_.begin(),order_.end(),scope)!=order_.end()){order_.clear();return;}
            order_.push_back(static_cast<uint32_t>(scope));
        }
    }catch(...){order_.clear();}
}
bool LegacyVisualRenderer::CanAdjust(HWND owner)const{
    return !orderPath_.empty()&&visible_.size()>1&&eligible_.count(owner)&&IsWindow(owner)&&IsWindowVisible(owner);
}
bool LegacyVisualRenderer::Reorder(HWND owner,UINT command){
    if(!CanAdjust(owner))return false;
    auto next=order_.empty()?visible_:order_;
    for(auto scope:visible_)if(std::find(next.begin(),next.end(),scope)==next.end())next.push_back(scope);
    if(!layers::Reorder(next,visible_,eligible_.at(owner),command))return true;
    platform::windows::LocalSettingsFileStore files;
    const auto temporary=orderPath_+".tmp";const auto data=nlohmann::json{{"version",1},{"order",next}}.dump();
    if(!files.Write(temporary,data)||!files.Rename(temporary,orderPath_))return false;
    order_=std::move(next);layoutSignature_.clear();return true;
}
bool LegacyVisualRenderer::ReorderLegacy(HWND owner,UINT_PTR token,UINT command){
    auto i=surfaces_.find(owner);
    if(i==surfaces_.end()||!layers::AdjustableLegacy(owner,i->second->role)||i->second->token!=token||!i->second->Valid(ownerPid_)||
        !GetPropW(owner,L"AyuDesktopLegacyMaskActive"))return false;
    return Reorder(owner,command);
}
void LegacyVisualRenderer::Tick(HWND host){
    if(!host){Suspend();return;}
    std::vector<Surface*> shown;
    for(auto it=surfaces_.begin();it!=surfaces_.end();){
        auto& s=*it->second;
        if(!s.Valid(ownerPid_)){it=surfaces_.erase(it);continue;}
        if(!s.Tick(host)){if(s.frame)InterlockedExchange(&s.frame->closed,1);it=surfaces_.erase(it);continue;}
        if(s.child&&IsWindowVisible(s.child))shown.push_back(&s);
        ++it;
    }
    // Preserve the original role order for protected components. Ordinary
    // components may be moved only among verified direct renderer children.
    std::stable_sort(shown.begin(),shown.end(),[](Surface* a,Surface* b){
        if(a->role!=b->role)return a->role<b->role;
        if(Above(a->owner,b->owner))return false;
        return Above(b->owner,a->owner);
    });
    struct Item{HWND visual=nullptr,owner=nullptr;uint32_t scope=0;Surface* legacy=nullptr;
        const layers::HitAlpha* alpha=nullptr;RECT rect{};};
    std::vector<Item> ordinary;std::vector<HWND> protectedVisuals;
    eligible_.clear();visible_.clear();
    // New children are initially in the native bottom-to-top order. Never
    // include Explorer, an arbitrary child HWND or a popup in the layer list.
    for(HWND child=GetWindow(host,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
        auto m=layers::mounted.find(child);const auto scope=layers::Scope(child);
        if(m==layers::mounted.end()||!scope||Pid(child)!=GetCurrentProcessId()||GetParent(child)!=host||!IsWindowVisible(child))continue;
        RECT r{};if(!GetWindowRect(child,&r)||r.right-r.left!=m->second.width||r.bottom-r.top!=m->second.height)continue;
        ordinary.push_back({child,child,scope,nullptr,&m->second,r});
    }
    std::reverse(ordinary.begin(),ordinary.end());
    for(auto* surface:shown){
        const auto scope=layers::Scope(surface->owner);RECT r{},input{};
        if(layers::AdjustableLegacy(surface->owner,surface->role)&&scope&&GetPropW(surface->owner,L"AyuDesktopLegacyMaskActive")&&
            GetWindowRect(surface->child,&r)&&GetWindowRect(surface->owner,&input)&&EqualRect(&r,&input)&&
            surface->alpha.width==r.right-r.left&&surface->alpha.height==r.bottom-r.top){
            ordinary.push_back({surface->child,surface->owner,scope,surface,&surface->alpha,r});
        }else protectedVisuals.push_back(surface->child);
    }
    // A stale/duplicate scope is fail-closed, not a license to reorder a
    // different window. No foreign HWND is eligible for any command.
    std::map<uint32_t,unsigned> counts;for(auto& item:ordinary)++counts[item.scope];
    ordinary.erase(std::remove_if(ordinary.begin(),ordinary.end(),[&](const Item& item){
        if(counts[item.scope]==1)return false;
        if(item.legacy)protectedVisuals.push_back(item.visual);
        return true;
    }),ordinary.end());
    protectedVisuals.clear();
    for(auto* surface:shown)if(std::none_of(ordinary.begin(),ordinary.end(),[&](const Item& item){return item.legacy==surface;}))
        protectedVisuals.push_back(surface->child);
    for(auto& item:ordinary)eligible_[item.owner]=item.scope;
    if(!order_.empty()){
        for(const auto& item:ordinary)if(std::find(order_.begin(),order_.end(),item.scope)==order_.end())order_.push_back(item.scope);
        std::stable_sort(ordinary.begin(),ordinary.end(),[&](const Item& a,const Item& b){
            return std::find(order_.begin(),order_.end(),a.scope)<std::find(order_.begin(),order_.end(),b.scope);
        });
    }
    for(const auto& item:ordinary)visible_.push_back(item.scope);
    // With no explicit adjustment retain the previous normal behavior:
    // mirrored old widgets and protected Dock/shelf all sit above new ones.
    std::vector<HWND> desired;
    if(order_.empty()){
        for(auto* surface:shown)desired.push_back(surface->child);
    }else{
        for(const auto& item:ordinary)desired.push_back(item.visual);
        desired.insert(desired.end(),protectedVisuals.begin(),protectedVisuals.end());
        // Recompute exact old input-mask exclusions only when order, position
        // or the actual alpha coverage of some widget changes. Static scenes
        // perform no per-pixel work or repeated UpdateLayeredWindow.
        std::vector<uint64_t> signature;
        for(const auto& item:ordinary){
            signature.insert(signature.end(),{reinterpret_cast<UINT_PTR>(item.visual),item.alpha->generation,
                static_cast<uint32_t>(item.rect.left),static_cast<uint32_t>(item.rect.top),
                static_cast<uint32_t>(item.rect.right),static_cast<uint32_t>(item.rect.bottom)});
        }
        if(signature!=layoutSignature_){
            layoutSignature_=std::move(signature);
            for(auto* surface:shown){surface->desiredClip.clear();surface->desiredRect={};}
            for(size_t i=0;i<ordinary.size();++i){
                const auto& item=ordinary[i];auto* surface=item.legacy;if(!surface)continue;
                const LONG w=item.rect.right-item.rect.left,h=item.rect.bottom-item.rect.top;
                surface->desiredRect=item.rect;
                if(w<=0||h<=0||static_cast<size_t>(w)*h>surface->capacity)continue;
                for(size_t j=i+1;j<ordinary.size();++j){
                    const auto& upper=ordinary[j];RECT intersection{};
                    if(!IntersectRect(&intersection,&item.rect,&upper.rect))continue;
                    if(surface->desiredClip.empty())surface->desiredClip.resize((static_cast<size_t>(w)*h+7)/8);
                    for(LONG y=intersection.top;y<intersection.bottom;++y)for(LONG x=intersection.left;x<intersection.right;++x)
                        if(upper.alpha->At(x-upper.rect.left,y-upper.rect.top)){
                            const auto offset=static_cast<size_t>(y-item.rect.top)*w+(x-item.rect.left);
                            surface->desiredClip[offset/8]|=static_cast<uint8_t>(1u<<(offset%8));
                        }
                }
                if(std::all_of(surface->desiredClip.begin(),surface->desiredClip.end(),[](uint8_t b){return b==0;}))surface->desiredClip.clear();
            }
        }
        // Before moving mirrors below a new component, wait for the parent
        // process to apply and acknowledge matching hit masks. No activation,
        // z-order or clipping changes are made to the Explorer host.
        bool clipped=true;
        for(auto* surface:shown)if(layers::AdjustableLegacy(surface->owner,surface->role)&&GetPropW(surface->owner,L"AyuDesktopLegacyMaskActive"))
            if(!surface->PublishClip())clipped=false;
        if(!clipped)return;
    }
    bool ordered=true;HWND prior=nullptr;
    for(auto i=desired.rbegin();i!=desired.rend();++i){
        if(!prior){
            for(HWND w=GetWindow(host,GW_CHILD);w&&w!=*i;w=GetWindow(w,GW_HWNDNEXT))
                if(Pid(w)==GetCurrentProcessId()&&IsWindowVisible(w)){ordered=false;break;}
        }else if(!Above(prior,*i))ordered=false;
        prior=*i;
    }
    if(!ordered)for(auto child:desired)if(Pid(child)==GetCurrentProcessId()&&GetParent(child)==host)
        SetWindowPos(child,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
}
void LegacyVisualRenderer::Suspend(){eligible_.clear();visible_.clear();layoutSignature_.clear();for(auto& entry:surfaces_)entry.second->Suspend();}
void LegacyVisualRenderer::Stop(){surfaces_.clear();}
}