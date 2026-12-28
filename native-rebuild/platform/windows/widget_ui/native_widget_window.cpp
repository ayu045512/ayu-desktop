#include "platform/windows/edition.h"
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/widget_ui/native_widget_window.h"
#include "platform/windows/widget_ui/widget_layer_order.h"
#include "platform/windows/widget_ui/widget_corner.h"
#include "platform/windows/widget_ui/preview_dismiss_watch.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/widget_ui/widget_snap_controller.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/widget_ui/hover_card_motion.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/widget_ui/widget_placement.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <windowsx.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
namespace lume::platform::windows {
namespace {
constexpr wchar_t ClassName[]=L"LumeNativeDesktopWidget";
// Deliberately outside the desktop class prefix: it is a surface, not a widget.
constexpr wchar_t DisplayClassName[]=L"LumeWidgetDisplaySurface";
constexpr UINT_PTR SnapTimer=0x6a41,RemoteSnapTimer=0x6a42,IdleRasterTimer=0x6a45;
static_assert(IdleRasterTimer!=hover_card::Timer,"raster trim and hover must have distinct timers");
constexpr ULONGLONG IdleRasterAfterMs=6000;
void DesktopLevel(HWND window){desktop_level::Place(window,true);}
}
struct NativeWidgetWindow::State {
    State(HINSTANCE instance,std::wstring title,widget::Limits limits,WidgetWindowPorts ports):
        instance(instance),title(std::move(title)),limits(limits),ports(std::move(ports)),prefs(widget::Defaults(limits)){}
    ~State(){Stop();}
    bool Mounted()const{return mountedParent!=nullptr;}
    bool MountValid()const{
        return Mounted()&&ports.desktopChildParent&&ports.desktopChildParent()==mountedParent&&IsWindow(mountedParent)&&
          (!window||(IsWindow(window)&&GetParent(window)==mountedParent));
    }
    bool ContentVisible()const{return !stopping&&(Mounted()?(MountValid()&&window&&IsWindowVisible(window)):window_layer::ContentVisible(window));}
    bool PlaceMounted(RECT screen){
        if(!MountValid()||!window)return false;
        POINT at{screen.left,screen.top};RECT client{};
        if(!ScreenToClient(mountedParent,&at)||!GetClientRect(mountedParent,&client))return false;
        const int w=screen.right-screen.left,h=screen.bottom-screen.top;
        if(w<=0||h<=0||w>client.right||h>client.bottom)return false;
        at.x=std::clamp(at.x,0L,client.right-w);at.y=std::clamp(at.y,0L,client.bottom-h);
        return SetWindowPos(window,nullptr,at.x,at.y,w,h,SWP_NOACTIVATE|SWP_NOZORDER)!=FALSE;
    }
    bool HoverPresentationAllowed()const{
        // A future native-capture glass surface is separately positioned by its
        // backend, so never scale just its content. Current glass modes are
        // composited into this very bitmap. Bare/split widgets are safe too.
        return ports.wholeCardHover&&(!ports.glass||prefs.transparent||prefs.solid||UseAcrylic()||display);
    }
    void ResetHoverPresentation(){
        if(hoverMotion.Reset(window))hoverRedrawPending=true;
        selectionHot=false;selectionNonClient=false;visualResizeHover=false;
    }
    void RequestHoverRedraw(){
        if(hoverRedrawPending&&window)PostMessageW(window,hover_card::RedrawMessage(),0,0);
    }
    void PublishVisibility(bool force=false){
        const bool next=ContentVisible();
        if(!force&&visibilityKnown&&contentVisible==next)return;
        contentVisible=next;visibilityKnown=true;
        if(!next)ResetHoverPresentation();else RequestHoverRedraw();
        if(ports.contentVisibilityChanged)ports.contentVisibilityChanged(next);
    }
    widget::Preferences Bounds()const{
        auto p=prefs;RECT r{};
        if(window&&GetWindowRect(window,&r)){p.placed=true;p.x=r.left;p.y=r.top;p.width=MulDiv(r.right-r.left,96,static_cast<int>(dpi));p.height=MulDiv(r.bottom-r.top,96,static_cast<int>(dpi));}
        return p;
    }
    void Action(WidgetAction action){
        // Only a completed user move/resize replaces the preferred placement.
        // Display-mode changes refit the HWND without publishing a save action.
        if(action==WidgetAction::Bounds)prefs=Bounds();
        const auto callback=ports.action;const auto bounds=prefs;if(callback)callback(action,bounds);
    }
    std::optional<RECT> PlacementFor(widget::Preferences p)const{
        if(!window)return {};
        POINT point{p.x,p.y};MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
        const auto selected=p.placed?MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST):MonitorFromWindow(window,MONITOR_DEFAULTTOPRIMARY);
        if(!(ports.monitorInfo?ports.monitorInfo(selected,monitor):GetMonitorInfoW(selected,&monitor)!=FALSE))return {};
        if(!p.placed&&limits.fitToScreen){
            const double fit=widget_placement::MonitorFitScale(selected);
            p.width=window::FitLength(p.width,fit,limits.minWidth);p.height=window::FitLength(p.height,fit,limits.minHeight);
        }
        const int width=MulDiv(p.width,static_cast<int>(dpi),96),height=MulDiv(p.height,static_cast<int>(dpi),96);
        if(!p.placed){const auto at=widget_placement::FirstPosition(window,selected,monitor.rcWork,{width,height},dpi);p.x=at.x;p.y=at.y;}
        // A size saved on a larger display shrinks to this work area.
        const auto fitted=window::FitInside({p.x,p.y,width,height},widget_placement::ToRect(monitor.rcWork),
            MulDiv(limits.minWidth,static_cast<int>(dpi),96),MulDiv(limits.minHeight,static_cast<int>(dpi),96));
        return widget_placement::ToRECT(fitted);
    }
    bool Place(){
        const auto rect=PlacementFor(prefs);
        if(!rect||(Mounted()?!PlaceMounted(*rect):!SetWindowPos(window,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOACTIVATE|SWP_NOZORDER)))return false;
        // A first placement becomes the user's baseline. Previously placed
        // windows retain their original geometry even on a smaller monitor.
        if(!prefs.placed)prefs=Bounds();
        return true;
    }
    // Taskbar resized, moved or set to auto-hide: keep the widget in the new work area.
    void WorkAreaChanged(){
        if(!window||configuring||stopping)return;
        RECT before{};GetWindowRect(window,&before);
        configuring=true;Place();configuring=false;
        RECT after{};GetWindowRect(window,&after);
        if(!EqualRect(&before,&after)){hitDirty=true;Paint();}
    }
    bool Configure(const widget::Preferences& next){
        placementFailed=false;
        if(!widget::Valid(next,limits))return false;
        const auto before=prefs;prefs=next;
        if(!window)return true;
        if(prefs.locked){moveAnchored=false;ClearSnapGuides();}
        hoverMotion.ConfigureScope(window,HoverPresentationAllowed(),ports.glassScope);
        // A new configuration may lay the widget out differently.
        hitDirty=true;
        // The organizer is animated inside a layered surface. Moving/resizing
        // the HWND separately exposes an old bitmap at the new origin until
        // the next upload. Submit the new frame and rectangle atomically.
        const auto apply=[&]{
            if(ports.shelf&&!display&&IsWindowVisible(window)){
                const auto rect=PlacementFor(prefs);
                return rect&&Paint(&*rect);
            }
            return Place()&&Paint();
        };
        configuring=true;const bool ok=apply();configuring=false;
        if(!ok){prefs=before;hoverMotion.ConfigureScope(window,HoverPresentationAllowed(),ports.glassScope);configuring=true;apply();configuring=false;}
        return ok;
    }
    bool Start(){
        placementFailed=false;
        if(window)return true;
        WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;wc.lpfnWndProc=Procedure;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=ClassName;wc.style=CS_DBLCLKS;
        if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        configuring=true;
        if(ports.desktopChildParent){
            mountedParent=ports.desktopChildParent();
            if(!mountedParent||!ports.passiveMouse||ports.shelf||ports.bottom||ports.hitShape||ports.canDropFiles||
               !ports.menu||!IsWindowVisible(mountedParent)||GetAncestor(mountedParent,GA_ROOT)!=mountedParent||
               !AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),GetWindowDpiAwarenessContext(mountedParent))){
                mountedParent=nullptr;configuring=false;return false;
            }
        }
        window=CreateWindowExW(WS_EX_LAYERED|WS_EX_TOOLWINDOW|((ports.bottom||ports.shelf||ports.passiveMouse)?WS_EX_NOACTIVATE:0),ClassName,title.c_str(),Mounted()?(WS_CHILD|WS_CLIPSIBLINGS):WS_POPUP,
            Mounted()?0:prefs.x,Mounted()?0:prefs.y,1,1,mountedParent,nullptr,instance,this);
        if(!window){mountedParent=nullptr;configuring=false;return false;}
        if(Mounted()){
            if(!MountValid()||GetDpiForWindow(window)!=GetDpiForWindow(mountedParent)||
                !AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(window),GetWindowDpiAwarenessContext(mountedParent))){
                configuring=false;Stop();return false;
            }
        }else if(!window_layer::Register(window,window_layer::Kind::Desktop)){configuring=false;Stop();return false;}
        if(!Mounted()&&(ports.shelf||ports.keepShowDesktopIntent))window_layer::KeepShowDesktopIntent(window);
        if(ports.canDropFiles){
            DragAcceptFiles(window,TRUE);
            SetPropW(window,lume::window_ids::FileDropProp,reinterpret_cast<HANDLE>(1));
        }
        SetPropW(window,lume::window_ids::DesktopWidgetProp,reinterpret_cast<HANDLE>(1));dpi=GetDpiForWindow(window);if(!dpi)dpi=96;
        if(ports.bottom)SetPropW(window,lume::window_ids::DesktopBottomProp,reinterpret_cast<HANDLE>(1));
        if(ports.shelf)SetPropW(window,lume::window_ids::DesktopShelfProp,reinterpret_cast<HANDLE>(1));
        if(!Mounted()&&!ports.bottom&&!ports.hitShape)SetPropW(window,L"AyuLegacyVisualEligible",reinterpret_cast<HANDLE>(1));
        if(!ports.bottom&&!ports.hitShape&&(!ports.shelf||ports.adjustableOrganizer)){
            widget_layers::SetScope(window,ports.glassScope);
            widget_layers::SetOrganizerRoot(window,!Mounted()&&ports.shelf&&ports.adjustableOrganizer);
        }
        SetPropW(window,widget_snap::Capability,reinterpret_cast<HANDLE>(1));snap.Bind(window);
        if(ports.hitShape&&!CreateDisplay()){configuring=false;Stop();return false;}
        canvas=std::make_unique<WidgetCanvas>();hitDirty=true;hoverMotion.ConfigureScope(window,HoverPresentationAllowed(),ports.glassScope);hoverMotion.Reset(window);
        const bool ok=Place()&&Paint();configuring=false;
        if(!ok){Stop();return false;}
        if(Mounted()){
            if(!MountValid()||!SetWindowPos(window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW)){
                placementFailed=true;Stop();return false;
            }
        }else DesktopLevel(window);
        // Placement already falls back to a show without a z-order request; a
        // still hidden window means the desktop layer refused it outright.
        if(!IsWindowVisible(window)&&!window_layer::Suppressed(window)){placementFailed=true;Stop();return false;}
        PublishVisibility(true);
        return true;
    }
    void Stop(){
        stopping=true;ResetHoverPresentation();PublishVisibility();moveAnchored=false;interacting=false;ClearSnapGuides();material.Detach();
        if(window){auto old=window;KillTimer(old,IdleRasterTimer);RemovePropW(old,L"AyuIdleRasterTrimmed");window=nullptr;if(GetCapture()==old)ReleaseCapture();DestroyWindow(old);}
        idleRasterArmed=false;lastRasterPaint=0;
        if(display){RemovePropW(display,lume::window_ids::DesktopCompanionOwnerProp);DestroyWindow(display);display=nullptr;}
        surface.Release();displaySurface.Release();canvas.reset();bitmap={};hitBitmap={};presentedScale=1.f;presentedCenterX=presentedCenterY=0;hover=false;pressed=false;selectionHot=false;hoverRedrawPending=false;bodyDragPending=false;childGesture=0;mountedParent=nullptr;stopping=false;
    }
    // The click-through window that shows a hitShape widget's frames. It is
    // not owned (an owned window would stay above the widget): the desktop
    // layer keeps it directly below, and it never takes or passes on input.
    bool CreateDisplay(){
        WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=DisplayClassName;
        if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
        // Not WS_EX_NOACTIVATE: glass above samples a transparent window only
        // when it is not also no-activate, so the Dock still refracts the bars.
        display=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW,DisplayClassName,title.c_str(),WS_POPUP,
            prefs.x,prefs.y,1,1,nullptr,nullptr,instance,nullptr);
        if(!display)return false;
        window_layer::Register(display,window_layer::Kind::Desktop,window);
        SetPropW(display,lume::window_ids::DesktopCompanionOwnerProp,window);
        return true;
    }
    // Follows the widget's position and visibility, directly below it.
    void SyncDisplay(){
        if(!display||!window)return;
        if(!IsWindowVisible(window)){if(IsWindowVisible(display))ShowWindow(display,SW_HIDE);return;}
        RECT r{};GetWindowRect(window,&r);
        UINT flags=SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
        if(GetWindow(window,GW_HWNDNEXT)==display)flags|=SWP_NOZORDER;
        if(!IsWindowVisible(display)){if(!displaySurface.Width())return;flags|=SWP_SHOWWINDOW;}
        SetWindowPos(display,window,r.left,r.top,0,0,flags);
    }
    void ClearSnapGuides(){
        snap.Clear();remoteEdges=0;remoteSource=nullptr;
        if(window){KillTimer(window,SnapTimer);KillTimer(window,RemoteSnapTimer);}
    }
    float Width()const{RECT r{};GetClientRect(window,&r);return static_cast<float>(r.right)*96/dpi;}
    float Height()const{RECT r{};GetClientRect(window,&r);return static_cast<float>(r.bottom)*96/dpi;}
    float CornerRadius(float width,float height)const{
        if(ports.cornerRadius)return std::clamp(ports.cornerRadius(width,height),0.f,std::min(width,height)/2);
        return widget_corner::PanelRadius(ports.glassScope,width,height);
    }
    bool CloseAt(float x,float y)const{return ports.showCloseButton&&x>=Width()-26&&x<Width()-6&&y>=4&&y<24;}
    bool UseAcrylic() const { return !prefs.transparent && !prefs.solid && (prefs.acrylic || (edition::DrawnGlass(prefs.frosted) && ports.glass && !ports.bottom)); }
    // A layered child keeps its last submitted pixels in Windows even when
    // our WIC target, bitmap readback and staging DIB are released. Old
    // legacy input roots retain their staging DIB for immediate raw fallback.
    void RasterPainted(){
        if(!window||(!Mounted()&&!GetPropW(window,L"AyuDesktopLegacyMaskActive")))return;
        RemovePropW(window,L"AyuIdleRasterTrimmed");lastRasterPaint=GetTickCount64();
        if(!idleRasterArmed)idleRasterArmed=SetTimer(window,IdleRasterTimer,1000,nullptr)!=0;
    }
    void TrimIdleRaster(){
        if(!idleRasterArmed||!window||stopping||configuring||interacting||menu||bodyDragPending||GetCapture()==window||
           hoverMotion.Active()||GetTickCount64()-lastRasterPaint<IdleRasterAfterMs)return;
        KillTimer(window,IdleRasterTimer);idleRasterArmed=false;
        if(!Mounted()&&!GetPropW(window,L"AyuDesktopLegacyMaskActive"))return;
        if(Mounted())surface.Release();
        canvas.reset();bitmap={};
        SetPropW(window,L"AyuIdleRasterTrimmed",reinterpret_cast<HANDLE>(1));
    }
    bool Paint(const RECT* placement=nullptr){
        if(!window||stopping)return false;
        if(!canvas)canvas=std::make_unique<WidgetCanvas>();
        hoverMotion.SyncScope(window,HoverPresentationAllowed(),ports.glassScope);
        const auto w=placement?static_cast<float>(placement->right-placement->left)*96/dpi:Width();
        const auto h=placement?static_cast<float>(placement->bottom-placement->top)*96/dpi:Height();
        const POINT at=placement?POINT{placement->left,placement->top}:POINT{};
        if(!canvas->Begin(w,h,dpi))return false;
        // Where a layered window takes the mouse is decided here, by alpha:
        // a widget catches clicks on its visible body and nowhere else.
        // A tiny transparent hit surface permits dragging between foreground
        // glyphs in a layered HWND; it is not a black/white fallback material.
        // It covers the glass body only: a strip reserved below the glass is
        // clear, so the desktop icons or Dock under it keep their clicks.
        const float radius=CornerRadius(w,h);
        const float body=ports.materialBottomInset?std::max(1.f,h-static_cast<float>(ports.materialBottomInset(w,h))):h;
        const auto reveal=ports.revealBounds?ports.revealBounds(w,h):std::nullopt;
        const auto pane=reveal.value_or(WidgetRect{0,0,w,body});
        // The shelf reveal starts from the exact rendered folded strip.
        // Reuse its hover presentation and center of the growing pane;
        // snapping to 1.0 around the expanded HWND displaced its title glyphs.
        const bool shelfReveal=ports.shelf&&reveal.has_value();
        const float presentation=interacting||menu||(reveal&&!shelfReveal)?1.f:hoverMotion.Scale();
        // Keep the old invisible hit body at its full original size. Material
        // and every visible child/outline grow together inside the same HWND.
        const bool fixedHit=presentation<1.f&&!ports.bottom&&!display;
        if(fixedHit)canvas->Rounded(pane,radius,0xffffff,1.f/255);
        // Keep exact last successfully submitted visual transform for
        // sparse-media edge hit testing. The actual HWND stays fixed.
        const float centerX=shelfReveal?pane.x+pane.width*.5f:w*.5f,centerY=shelfReveal?pane.y+pane.height*.5f:h*.5f;
        canvas->Presentation(presentation,centerX,centerY);
        edition::Pane(window,prefs.acrylic,prefs.frosted);
        if(!UseAcrylic()) ForgetAcrylicWindow(window);
        if(UseAcrylic()) PaintAcrylic(*canvas,window,ports.glassScope,pane,radius,placement?&at:nullptr);
        else if(prefs.solid){canvas->Rounded(reveal.value_or(WidgetRect{0,0,w,h}),radius,static_cast<std::uint32_t>(prefs.panelColor),1);}
        // A bottom widget (the spectrum) has no hit surface at all: only what it
        // draws catches the mouse, and clicks elsewhere reach the Dock or icons.
        // With a hitShape its frames go to the display window instead.
        else if(!ports.bottom&&!display){
            const float alpha=!prefs.transparent&&!ports.glass&&ports.hoverPane&&(hover||pressed)?.08f:1.f/255;
            if(!fixedHit||alpha>1.f/255)canvas->Rounded(pane,radius,0xffffff,alpha);
        }
        const bool clipped=reveal&&canvas->PushClip(pane);
        if(clipped)canvas->Offset(pane.x,pane.y);
        if(ports.draw)ports.draw(*canvas,w,h);
        if(clipped){canvas->Offset(0,0);canvas->PopClip();}
        if(ports.showCloseButton&&(hover||pressed)){
            const WidgetRect close{w-26,4,20,20};
            if(closeHover||pressed)canvas->Rounded(close,4,0xffffff,pressed?.15f:.12f);
            canvas->Line(w-20,10,w-12,18,0xffffff,.9f,1.2f);
            canvas->Line(w-12,10,w-20,18,0xffffff,.9f,1.2f);
        }
        const auto outline=selection_outline::Get();
        if(ports.selectionOutline&&outline.mode!=selection_outline::Mode::Off&&!ports.bottom&&(selectionHot||pressed||interacting)&&pane.width>4&&pane.height>4){
            const auto b=outline.mode==selection_outline::Mode::Solid?outline.colorA:outline.colorB;
            canvas->Outline({pane.x+1,pane.y+1,pane.width-2,pane.height-2},std::max(1.f,radius-1),outline.colorA,b,.94f,1.65f);
        }
        canvas->Offset(0,0);canvas->Scale(1);canvas->Presentation(1,0,0);
        const unsigned edges=snap.Edges()|remoteEdges;
        widget_snap::SetEdges(window,edges);
        const float inset=radius;
        const auto visual=ports.resizeGuideBounds?ports.resizeGuideBounds():std::nullopt;
        if(visual&&visual->width>2&&visual->height>2){
            const auto px=[&](float x){return std::clamp(centerX+(x-centerX)*presentation,1.f,w-1);};
            const auto py=[&](float y){return std::clamp(centerY+(y-centerY)*presentation,1.f,h-1);};
            const float left=px(visual->x),right=px(visual->x+visual->width);
            const float top=py(visual->y),bottom=py(visual->y+visual->height);
            if(edges&widget_snap::Left)canvas->Line(left,top,left,bottom,0x0a84ff,.9f,2);
            if(edges&widget_snap::Right)canvas->Line(right,top,right,bottom,0x0a84ff,.9f,2);
            if(edges&widget_snap::Top)canvas->Line(left,top,right,top,0x0a84ff,.9f,2);
            if(edges&widget_snap::Bottom)canvas->Line(left,bottom,right,bottom,0x0a84ff,.9f,2);
        }else{
            if(edges&widget_snap::Left)canvas->Line(1,inset,1,h-inset,0x0a84ff,.9f,2);
            if(edges&widget_snap::Right)canvas->Line(w-1,inset,w-1,h-inset,0x0a84ff,.9f,2);
            if(edges&widget_snap::Top)canvas->Line(inset,1,w-inset,1,0x0a84ff,.9f,2);
            if(edges&widget_snap::Bottom)canvas->Line(inset,h-1,w-inset,h-1,0x0a84ff,.9f,2);
        }
        if(placement&&ports.shelf){
            const auto nextPixels=static_cast<std::size_t>(placement->right-placement->left)*(placement->bottom-placement->top);
            // The DIB and WIC surfaces already follow the compact HWND. Release
            // the full-panel readback allocation as well after a large shrink.
            if(nextPixels&&nextPixels<bitmap.pixels.capacity()/4)std::vector<std::uint32_t>{}.swap(bitmap.pixels);
        }
        if(!canvas->Finish(bitmap))return false;
        if(display){const bool ok=PaintSplit(w,h);if(ok&&ContentVisible())hoverRedrawPending=false;return ok;}
        const bool ok=surface.Present(window,bitmap,placement?&at:nullptr);
        if(ok){presentedScale=presentation;presentedCenterX=centerX;presentedCenterY=centerY;if(Mounted())widget_layers::RecordMounted(window,static_cast<LONG>(bitmap.width),static_cast<LONG>(bitmap.height),bitmap.pixels.data());if(ContentVisible())hoverRedrawPending=false;UpdateMaterial();RasterPainted();}
        return ok;
    }
    // A hitShape widget: the frame shows through the click-through display
    // window; the widget window itself carries only the fixed hit region,
    // redrawn when the layout changes rather than with every frame.
    bool PaintSplit(float w,float h){
        RECT r{};GetWindowRect(window,&r);const POINT at{r.left,r.top};
        if(!displaySurface.Present(display,bitmap,&at))return false;
        if(hitDirty){
            if(!canvas->Begin(w,h,dpi))return false;
            for(const auto& rect:ports.hitShape(w,h))canvas->Rounded(rect,0,0xffffff,1.f/255);
            if(!canvas->Finish(hitBitmap)||!surface.Present(window,hitBitmap))return false;
            hitDirty=false;
        }
        SyncDisplay();
        return true;
    }
    void UpdateMaterial(){
        if(!window||stopping)return;
        if(UseAcrylic()||prefs.solid||prefs.transparent||!ports.glass){if(material.State()!=WidgetMaterialState::Detached)material.Detach();return;}
        LumeMaterialParameters p{};p.size=sizeof(p);p.owner=window;p.frosted=prefs.frosted?1u:0u;
        p.opticalProfile=prefs.frosted?1u:6u;p.lightForeground=1;p.studioScope=ports.glassScope;
        p.cornerRadius=CornerRadius(Width(),Height());
        if(ports.revealBounds)if(const auto pane=ports.revealBounds(Width(),Height())){
            p.lensOverride=1;p.lensX=pane->x;p.lensY=pane->y;p.lensWidth=pane->width;p.lensHeight=pane->height;
        }
        if(ports.materialBottomInset)
            p.bottomInset=std::min(ports.materialBottomInset(Width(),Height()),
                                  static_cast<unsigned>(std::max(0.f,Height()-1.f)));
        BOOL animate=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);p.reducedMotion=!animate;
        POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window,&cursor);
        const bool inside=cursor.x>=0&&cursor.y>=0&&cursor.x<Width()*dpi/96&&cursor.y<Height()*dpi/96;
        p.contactX=std::clamp(static_cast<float>(cursor.x)*96/dpi/std::max(1.f,Width())*2-1,-1.f,1.f);
        p.contactY=std::clamp(static_cast<float>(cursor.y)*96/dpi/std::max(1.f,Height())*2-1,-1.f,1.f);
        p.pressed=pressed;
        // Away from the pane the highlight rests at the material's top-left key.
        if(!inside&&!p.pressed){p.contactX=-.62f;p.contactY=-.85f;}
        if(ports.panels){
            const auto panels=ports.panels(Width(),Height());
            p.panelCount=static_cast<std::uint32_t>(std::min<std::size_t>(panels.size(),8));
            std::copy_n(panels.begin(),p.panelCount,p.panels);
        }
        if(material.State()==WidgetMaterialState::Detached)material.Attach(p);else material.Update(p);
    }
    bool HasVisualResize()const{return ports.resizeEdgesAt&&ports.resizeGuideBounds&&ports.resizeGuideBounds().has_value();}
    LPARAM VisualClientPoint(LPARAM input)const{
        if(!HasVisualResize()||presentedScale>=1.f)return input;
        const float scale=std::max(.01f,presentedScale);
        const float x=GET_X_LPARAM(input)*96.f/dpi,y=GET_Y_LPARAM(input)*96.f/dpi;
        const auto px=static_cast<int>(std::lround((presentedCenterX+(x-presentedCenterX)/scale)*dpi/96.f));
        const auto py=static_cast<int>(std::lround((presentedCenterY+(y-presentedCenterY)/scale)*dpi/96.f));
        return MAKELPARAM(px,py);
    }
    unsigned ResizeEdges(float x,float y)const{
        if(prefs.locked)return 0;
        if(HasVisualResize()){
            const float scale=std::max(.01f,presentedScale);
            return ports.resizeEdgesAt(presentedCenterX+(x-presentedCenterX)/scale,presentedCenterY+(y-presentedCenterY)/scale)&15u;
        }
        return (x<8?1u:0u)|(x>=Width()-8?2u:0u)|(y<8?4u:0u)|(y>=Height()-8?8u:0u);
    }
    static LRESULT ResizeHit(unsigned edge){
        switch(edge){case 1:return HTLEFT;case 2:return HTRIGHT;case 4:return HTTOP;case 8:return HTBOTTOM;
            case 5:return HTTOPLEFT;case 6:return HTTOPRIGHT;case 9:return HTBOTTOMLEFT;case 10:return HTBOTTOMRIGHT;default:return HTCLIENT;}
    }
    static LPCWSTR ResizeCursor(unsigned edge){
        switch(edge){case 5:case 10:return IDC_SIZENWSE;case 6:case 9:return IDC_SIZENESW;
            case 1:case 2:return IDC_SIZEWE;case 4:case 8:return IDC_SIZENS;default:return IDC_ARROW;}
    }
    void BeginManualGesture(HWND hwnd,LPARAM l,unsigned gesture){
        childGesture=gesture;childStart={GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(hwnd,&childStart);
        GetWindowRect(hwnd,&childOrigin);interacting=true;resizing=gesture!=16;widget_snap::BeginInteraction(hwnd);SetCapture(hwnd);
        if(GetCapture()!=hwnd){childGesture=0;interacting=false;ClearSnapGuides();}
    }
    LRESULT Hit(LPARAM pos)const{
        POINT pt{GET_X_LPARAM(pos),GET_Y_LPARAM(pos)};ScreenToClient(window,&pt);
        const float x=static_cast<float>(pt.x)*96/dpi,y=static_cast<float>(pt.y)*96/dpi;
        if(CloseAt(x,y))return HTCLIENT;
        // Media edges deliberately take priority over poster click/drag
        // actions. Other widgets retain their established hit precedence.
        if(HasVisualResize())return ResizeHit(ResizeEdges(x,y));
        if(ports.interactiveAt&&ports.interactiveAt(x,y))return HTCLIENT;
        return ResizeHit(ResizeEdges(x,y));
    }
    void Menu(POINT point){
        if(menu)return;
        Gdiplus::GdiplusStartupInput input;ULONG_PTR token=0;
        if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return;
        menu=true;
        const auto result=ports.menu?ports.menu(window,point,Bounds()):
            LumeWidgetMenu::ShowActions(window,point,ports.canRefresh,false,false,false,prefs.frosted,ports.glass,prefs.locked,
                false,0,false,ports.createLabel.empty()?nullptr:ports.createLabel.c_str(),prefs.transparent,ports.supportsNoMaterial,ports.glass,prefs.acrylic);
        menu=false;
        Gdiplus::GdiplusShutdown(token);
        if(stopping||!window)return;
        switch(result){
            case 2:Action(WidgetAction::Refresh);break;
            case LumeWidgetMenu::CreateCommand:Action(WidgetAction::Create);break;
            case 1:Action(WidgetAction::Close);break;case 8:Action(WidgetAction::Liquid);break;case 9:Action(WidgetAction::Frosted);break;
            case 10:Action(WidgetAction::Reset);break;case 11:Action(WidgetAction::Settings);break;case 12:Action(WidgetAction::Lock);break;
            case 7:Action(WidgetAction::Transparent);break;
            case LumeWidgetMenu::AcrylicCommand:Action(WidgetAction::Acrylic);break;
            default:if(result&&ports.menu&&ports.command){const auto callback=ports.command;callback(result,Bounds());}break;
        }
    }
    static LRESULT CALLBACK Procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l){
        auto* s=reinterpret_cast<State*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){s=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);s->window=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(s));}
        if(!s)return DefWindowProcW(hwnd,message,w,l);
        if(message==WM_TIMER&&w==IdleRasterTimer){s->TrimIdleRaster();return 0;}
        if(message==WM_TIMER&&w==hover_card::Timer){
            const auto frameDone=s->hoverMotion.FinishFrame();
            if(!s->ContentVisible()){s->ResetHoverPresentation();return 0;}
            if(s->hoverMotion.Step(hwnd))s->Paint();
            return 0;
        }
        if(message==hover_card::RedrawMessage()){
            if(s->hoverRedrawPending&&s->ContentVisible())s->Paint();
            return 0;
        }
        if(message==WM_SETTINGCHANGE&&s->hoverMotion.ConfigureScope(hwnd,s->HoverPresentationAllowed(),s->ports.glassScope)&&s->ContentVisible())s->Paint();
        // Internal guide timers are consumed before a module's WM_TIMER port.
        if(message==WM_TIMER&&(w==SnapTimer||w==RemoteSnapTimer)) {
            KillTimer(hwnd,w);
            const auto edges=s->snap.Edges()|s->remoteEdges;
            if(w==SnapTimer)s->snap.Clear();else {s->remoteEdges=0;s->remoteSource=nullptr;}
            if(edges!=(s->snap.Edges()|s->remoteEdges))s->Paint();
            return 0;
        }
        if(message==widget_snap::CancelMessage) {
            const auto edges=s->snap.Edges()|s->remoteEdges;
            s->ClearSnapGuides();
            if(edges)s->Paint();
            return 0;
        }
        if(message==widget_snap::Message) {
            const auto source=reinterpret_cast<HWND>(l);const unsigned edges=static_cast<unsigned>(w)&15u;
            if(!edges&&s->remoteSource!=source)return 0;
            const bool changed=s->remoteEdges!=edges;
            s->remoteSource=edges?source:nullptr;s->remoteEdges=edges;KillTimer(hwnd,RemoteSnapTimer);
            if(w&widget_snap::Linger)SetTimer(hwnd,RemoteSnapTimer,260,nullptr);
            if(changed)s->Paint();
            return 0;
        }
        if(message==WM_WINDOWPOSCHANGING&&!s->Mounted())desktop_level::Changing(l);  // stays at desktop level when activated
        // A bottom widget (the spectrum) never activates: activation, including
        // the drag move loop, would lift it over the Dock and take its clicks.
        if(message==WM_MOUSEACTIVATE&&(s->ports.bottom||s->Mounted()))return MA_NOACTIVATE;
        if(message==WM_MOUSEACTIVATE){
            if(s->ports.shelf&&s->ports.event){
                if(const auto result=s->ports.event(hwnd,message,w,l))return *result;
            }
            desktop_level::Select(hwnd);
            if(s->ports.passiveMouse)return MA_NOACTIVATE;
        }
        // Anything that still lifts it (activation, a move) puts it back at once.
        // A raise on activation can arrive with SWP_NOZORDER (Changing() set it)
        // yet still lift the window, so check every change and activation.
        if((message==WM_WINDOWPOSCHANGED||message==WM_ACTIVATE||message==WM_EXITSIZEMOVE)&&s->ports.bottom&&!s->stopping&&!desktop_level::IsPlacing(hwnd)&&
           IsWindowVisible(hwnd))
            PostMessageW(hwnd,desktop_level::Message(),0,0);
        // Explicit shelf focus (files/search/editing) can still let Explorer
        // put the window below its desktop. Correct only a proven bad order;
        // Place supplies the existing no-activation and guarded retry path.
        if(s->ports.shelf&&!s->stopping&&!s->configuring&&!desktop_level::IsPlacing(hwnd)&&
           (message==WM_WINDOWPOSCHANGED||(message==WM_ACTIVATE&&LOWORD(w)!=WA_INACTIVE))){
            const auto host=desktop_level::OrdinaryVerifiedDesktopHost(hwnd,false,false,GetForegroundWindow());
            if(host&&desktop_level::Above(host,hwnd))desktop_level::Place(hwnd,false);
        }
        if(message==WM_WINDOWPOSCHANGED&&!s->stopping){s->SyncDisplay();if(!s->configuring)s->PublishVisibility();}
        if(message==window_layer::ContentVisibilityMessage()) {s->PublishVisibility();return 0;}
        if(message==WM_NCDESTROY){ForgetAcrylicWindow(hwnd);desktop_level::Forget(hwnd);}
        if(message==edition::Refresh){if(!s->stopping&&IsWindowVisible(hwnd))s->Paint();return 0;}
        if(message==LumeAcrylicChangedMessage){
            if(!s->stopping&&s->UseAcrylic()&&IsWindowVisible(hwnd))s->Paint();
            return 0;
        }
        if(message==WM_SETTINGCHANGE&&w==SPI_SETDESKWALLPAPER&&s->UseAcrylic())InvalidateAcrylicWallpaper();
        if(message==widget_corner::Message()){if(!s->stopping&&IsWindowVisible(hwnd))s->Paint();return 0;}
        if(message==desktop_level::Message()){
            if(!s->Mounted()&&!s->stopping&&IsWindowVisible(hwnd))desktop_level::Place(hwnd,false);
            return 0;
        }
        if(message==WM_SETTINGCHANGE&&w==SPI_SETWORKAREA)s->WorkAreaChanged();
        // Observe local enter/leave before business events, without consuming
        // them. The independent global outline follows the same live hover.
        const unsigned pressedVisualEdge=message==WM_LBUTTONDOWN&&s->HasVisualResize()?
            s->ResizeEdges(GET_X_LPARAM(l)*96.f/s->dpi,GET_Y_LPARAM(l)*96.f/s->dpi):0u;
        const auto visualPress=message==WM_LBUTTONDOWN?s->VisualClientPoint(l):l;
        const bool visualEdgeMove=s->HasVisualResize()&&
            ((message==WM_MOUSEMOVE&&s->ResizeEdges(GET_X_LPARAM(l)*96.f/s->dpi,GET_Y_LPARAM(l)*96.f/s->dpi))||
            (message==WM_NCMOUSEMOVE&&w>=HTLEFT&&w<=HTBOTTOMRIGHT));
        if(!s->stopping&&s->ContentVisible()){
            if(message==WM_MOUSEMOVE||message==WM_NCMOUSEMOVE){
                const bool nonClient=message==WM_NCMOUSEMOVE;
                if(!s->selectionHot||s->selectionNonClient!=nonClient||s->visualResizeHover!=visualEdgeMove){
                    const bool needsPaint=!s->selectionHot&&s->ports.selectionOutline&&selection_outline::Get().mode!=selection_outline::Mode::Off&&!s->ports.bottom;
                    s->selectionHot=true;s->selectionNonClient=nonClient;
                    TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE|(nonClient?TME_NONCLIENT:0u),hwnd,0};
                    TrackMouseEvent(&track);
                    s->visualResizeHover=visualEdgeMove;
                    bool immediate=false;
                    if(visualEdgeMove)s->hoverMotion.Hold(hwnd);
                    else immediate=s->hoverMotion.Aim(hwnd,true);
                    if(needsPaint||immediate)s->Paint();
                }
            }else if(message==WM_MOUSELEAVE||message==WM_NCMOUSELEAVE){
                if(s->selectionHot&&s->selectionNonClient==(message==WM_NCMOUSELEAVE)){
                    s->selectionHot=false;s->visualResizeHover=false;
                    const bool immediate=s->hoverMotion.Aim(hwnd,false);
                    if(immediate||(s->ports.selectionOutline&&selection_outline::Get().mode!=selection_outline::Mode::Off))s->Paint();
                }
            }else if(message==WM_LBUTTONDOWN||message==WM_LBUTTONDBLCLK||message==WM_CONTEXTMENU||
                message==WM_ENTERSIZEMOVE){
                // The feature sees its original scale and exact hit geometry
                // before any click, drag, context menu, or system resize.
                if(s->hoverMotion.Aim(hwnd,true,true))s->Paint();
            }else if(message==WM_EXITSIZEMOVE||message==WM_CAPTURECHANGED||message==WM_LBUTTONUP){
                if(s->hoverMotion.Aim(hwnd,s->selectionHot))s->Paint();
            }
        }else if(s->selectionHot||s->hoverMotion.Active())s->ResetHoverPresentation();
        // Mounted media widgets receive only client mouse messages even
        // over their resize bands. Claim a visual edge before a click-to-open
        // feature can capture the press, keeping the original native resize
        // geometry and saving only when the gesture finishes.
        if(!s->stopping&&!s->childGesture&&!s->prefs.locked&&message==WM_LBUTTONDOWN&&s->HasVisualResize()){
            const unsigned edge=pressedVisualEdge;
            if(edge){
                if(s->ports.event)s->ports.event(hwnd,WM_MOUSELEAVE,0,0);
                s->BeginManualGesture(hwnd,l,edge);return 0;
            }
        }
        // Features with click-to-open bodies share the press with a deferred native move.
        // Never let a click-only handler swallow a real drag; keep double-click behavior.
        if(!s->stopping&&!s->prefs.locked&&message==WM_LBUTTONDOWN&&s->ports.dragBodyAt&&
           s->ports.dragBodyAt(GET_X_LPARAM(visualPress)*96.f/s->dpi,GET_Y_LPARAM(visualPress)*96.f/s->dpi)){
            s->bodyDragPending=true;s->bodyPressLogical=visualPress;s->bodyPressRaw=l;s->childStart={GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(hwnd,&s->childStart);
            GetWindowRect(hwnd,&s->childOrigin);
            if(s->ports.event)s->ports.event(hwnd,message,w,visualPress);
            return 0;
        }
        if(s->bodyDragPending&&message==WM_MOUSEMOVE&&!(w&MK_LBUTTON)){
            s->bodyDragPending=false;
            if(s->ports.event)s->ports.event(hwnd,WM_CAPTURECHANGED,0,0);
        }
        if(s->bodyDragPending&&message==WM_MOUSELEAVE&&GetCapture()!=hwnd)s->bodyDragPending=false;
        if(s->bodyDragPending&&message==WM_MOUSEMOVE){
            POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(hwnd,&pt);
            if(std::abs(pt.x-s->childStart.x)>=GetSystemMetrics(SM_CXDRAG)||std::abs(pt.y-s->childStart.y)>=GetSystemMetrics(SM_CYDRAG)){
                s->bodyDragPending=false;
                if(GetCapture()!=hwnd)SetCapture(hwnd);
                s->childGesture=16;s->interacting=true;s->resizing=false;
                if(s->ports.event)s->ports.event(hwnd,WM_CAPTURECHANGED,0,0);
                widget_snap::BeginInteraction(hwnd);
            }
        }
        if(s->bodyDragPending&&message==WM_LBUTTONUP){
            s->bodyDragPending=false;
            const auto release=MAKELPARAM(GET_X_LPARAM(s->bodyPressLogical)+GET_X_LPARAM(l)-GET_X_LPARAM(s->bodyPressRaw),
                GET_Y_LPARAM(s->bodyPressLogical)+GET_Y_LPARAM(l)-GET_Y_LPARAM(s->bodyPressRaw));
            if(s->ports.event)s->ports.event(hwnd,message,w,release);
            return 0;
        }
        if(message==WM_CAPTURECHANGED||message==WM_CANCELMODE)s->bodyDragPending=false;
        if(!s->stopping&&!s->childGesture&&s->ports.event){
            // Shell drag-image queries are registered messages, outside the
            // ordinary input-message switch below. Let the source supply its icon.
            static const UINT dragImageMessage=RegisterWindowMessageW(L"ShellGetDragImage");
            if((dragImageMessage&&message==dragImageMessage)||message==CanvasPreviewDismissMessage())
                if(const auto result=s->ports.event(hwnd,message,w,l))return *result;
            switch(message){
                case WM_TIMER:case WM_TIMECHANGE:case WM_SETTINGCHANGE:case WM_POWERBROADCAST:
                case WM_MOUSEWHEEL:case WM_MOUSEHWHEEL:case WM_KEYDOWN:case WM_SYSKEYDOWN:
                case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:case WM_SETFOCUS:case WM_KILLFOCUS:
                case WM_MOUSEMOVE:case WM_MOUSEHOVER:case WM_MOUSELEAVE:case WM_LBUTTONUP:case WM_CAPTURECHANGED:case WM_SETCURSOR:
                case WM_DROPFILES:case WM_COMMAND:case WM_CONTEXTMENU:case WM_GETMINMAXINFO:case WM_CTLCOLOREDIT:
                    if(const auto result=s->ports.event(hwnd,message,w,message==WM_MOUSEMOVE?s->VisualClientPoint(l):message==WM_LBUTTONDOWN?visualPress:l))return *result;
                    break;
            }
        }
        if(s->Mounted()||s->childGesture){
            // Child resize/move cannot use a top-level system sizing loop.
            // Interactive feature input was already dispatched above.
            if(s->Mounted()&&message==WM_NCHITTEST)return HTCLIENT;
            if(message==WM_SETCURSOR&&!s->prefs.locked){
                POINT pt{};if(GetCursorPos(&pt)&&ScreenToClient(hwnd,&pt)){
                    const float x=pt.x*96.f/s->dpi,y=pt.y*96.f/s->dpi;
                    if(s->HasVisualResize()||!(s->ports.interactiveAt&&s->ports.interactiveAt(x,y))){
                        const unsigned edge=s->childGesture&&s->childGesture!=16?s->childGesture:s->ResizeEdges(x,y);
                        SetCursor(LoadCursorW(nullptr,ResizeCursor(edge)));return TRUE;
                    }
                }
            }
            if(message==WM_RBUTTONUP){POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(hwnd,&pt);s->Menu(pt);return 0;}
            if(message==WM_LBUTTONDOWN&&!s->prefs.locked){
                const float x=GET_X_LPARAM(l)*96.f/s->dpi,y=GET_Y_LPARAM(l)*96.f/s->dpi;
                const auto edge=s->ResizeEdges(x,y);
                s->BeginManualGesture(hwnd,l,edge?edge:16u);return 0;
            }
            if(message==WM_MOUSEMOVE&&s->childGesture){
                POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(hwnd,&pt);
                const auto dx=pt.x-s->childStart.x,dy=pt.y-s->childStart.y;RECT r=s->childOrigin;
                if(s->childGesture==16)OffsetRect(&r,dx,dy);else{
                    const long minw=MulDiv(s->limits.minWidth,s->dpi,96),maxw=MulDiv(s->limits.maxWidth,s->dpi,96);
                    const long minh=MulDiv(s->limits.minHeight,s->dpi,96),maxh=MulDiv(s->limits.maxHeight,s->dpi,96);
                    if(s->childGesture&1)r.left=std::clamp(r.left+dx,r.right-maxw,r.right-minw);
                    if(s->childGesture&2)r.right=std::clamp(r.right+dx,r.left+minw,r.left+maxw);
                    if(s->childGesture&4)r.top=std::clamp(r.top+dy,r.bottom-maxh,r.bottom-minh);
                    if(s->childGesture&8)r.bottom=std::clamp(r.bottom+dy,r.top+minh,r.top+maxh);
                }
                                if(s->childGesture==16)s->snap.Move(r);
                else{
                    const auto g=s->childGesture;
                    const WPARAM edge=g==1?WMSZ_LEFT:g==2?WMSZ_RIGHT:g==4?WMSZ_TOP:g==8?WMSZ_BOTTOM:
                        g==5?WMSZ_TOPLEFT:g==6?WMSZ_TOPRIGHT:g==9?WMSZ_BOTTOMLEFT:WMSZ_BOTTOMRIGHT;
                    s->snap.Resize(r,edge);
                }
                if(s->Mounted()?s->PlaceMounted(r):SetWindowPos(hwnd,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER))s->Paint();
                return 0;
            }
            if(message==WM_LBUTTONUP&&s->childGesture){
                s->childGesture=0;s->interacting=false;
                s->snap.Clear(!s->resizing);if(s->snap.Edges())SetTimer(hwnd,SnapTimer,260,nullptr);
                if(GetCapture()==hwnd)ReleaseCapture();
                s->Action(WidgetAction::Bounds);s->Paint();return 0;
            }
            if((message==WM_CAPTURECHANGED||message==WM_CANCELMODE)&&s->childGesture){s->childGesture=0;s->interacting=false;s->ClearSnapGuides();s->Paint();return 0;}
        }
        switch(message){
            case WM_ERASEBKGND:return 1;
            case WM_PAINT:{PAINTSTRUCT paint{};BeginPaint(hwnd,&paint);EndPaint(hwnd,&paint);return 0;}
            case WM_PRINTCLIENT:{
                if(s->bitmap.pixels.empty()&&GetPropW(hwnd,L"AyuIdleRasterTrimmed"))s->Paint();
                if(!s->bitmap.pixels.empty()){
                    const auto& frame=s->bitmap;BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                    info.bmiHeader.biWidth=static_cast<LONG>(frame.width);info.bmiHeader.biHeight=-static_cast<LONG>(frame.height);
                    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
                    SetDIBitsToDevice(reinterpret_cast<HDC>(w),0,0,frame.width,frame.height,0,0,0,frame.height,frame.pixels.data(),&info,DIB_RGB_COLORS);
                }return 0;
            }
            case WM_NCHITTEST:return s->Hit(l);
            case WM_GETMINMAXINFO:{auto* mm=reinterpret_cast<MINMAXINFO*>(l);
                mm->ptMinTrackSize={MulDiv(s->limits.minWidth,static_cast<int>(s->dpi),96),MulDiv(s->limits.minHeight,static_cast<int>(s->dpi),96)};
                mm->ptMaxTrackSize={MulDiv(s->limits.maxWidth,static_cast<int>(s->dpi),96),MulDiv(s->limits.maxHeight,static_cast<int>(s->dpi),96)};return 0;}
            case WM_MOUSEMOVE:{
                const bool over=s->CloseAt(static_cast<float>(GET_X_LPARAM(l))*96/s->dpi,static_cast<float>(GET_Y_LPARAM(l))*96/s->dpi);
                if(!s->hover){TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};TrackMouseEvent(&track);}
                const bool changed=!s->hover||s->closeHover!=over;s->hover=true;s->closeHover=over;
                if(changed)s->Paint();else s->UpdateMaterial();return 0;}
            case WM_MOUSELEAVE:s->hover=false;s->closeHover=false;s->Paint();return 0;
            case WM_LBUTTONDOWN:{
                const float x=static_cast<float>(GET_X_LPARAM(l))*96/s->dpi,y=static_cast<float>(GET_Y_LPARAM(l))*96/s->dpi;
                if(s->CloseAt(x,y)){s->pressed=true;SetCapture(hwnd);s->Paint();}
                else if(!s->prefs.locked){
                    POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                    if(ClientToScreen(hwnd,&point)){
                        ReleaseCapture();
                        SendMessageW(hwnd,WM_NCLBUTTONDOWN,HTCAPTION,MAKELPARAM(point.x,point.y));
                    }
                }
                return 0;}
            case WM_LBUTTONUP:{
                const bool close=s->pressed&&s->CloseAt(static_cast<float>(GET_X_LPARAM(l))*96/s->dpi,static_cast<float>(GET_Y_LPARAM(l))*96/s->dpi);
                s->pressed=false;if(GetCapture()==hwnd)ReleaseCapture();if(close)s->Action(WidgetAction::Close);else s->Paint();return 0;}
            case WM_CAPTURECHANGED:
                s->moveAnchored=false;
                if(s->pressed){s->pressed=false;s->Paint();}return 0;
            case WM_CANCELMODE:
                s->moveAnchored=false;s->ClearSnapGuides();s->Paint();
                break;
            case WM_CONTEXTMENU:{POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};if(pt.x==-1&&pt.y==-1)GetCursorPos(&pt);s->Menu(pt);return 0;}
            case WM_SIZE:
                s->hitDirty=true;
                if(!s->configuring)s->Paint();
                if(!s->stopping&&s->ports.event)s->ports.event(hwnd,message,w,l);
                return 0;
            case WM_MOVE:
                if(s->UseAcrylic()&&!s->stopping&&!s->configuring)s->Paint();
                if(!s->stopping&&s->ports.event)s->ports.event(hwnd,message,w,l);
                return 0;
            case WM_ENTERSIZEMOVE:
                s->interacting=true;s->resizing=false;widget_snap::BeginInteraction(hwnd);
                s->moveAnchored=GetWindowRect(hwnd,&s->moveOrigin)&&GetCursorPos(&s->moveCursor);
                return 0;
            case WM_MOVING:
                if(!s->prefs.locked){
                    auto& bounds=*reinterpret_cast<RECT*>(l);
                    POINT cursor{};
                    if(s->moveAnchored&&GetCursorPos(&cursor)){
                        // WM_MOVING can feed the snapped window position back
                        // into the next proposal. Keep raw cursor displacement
                        // relative to the fixed origin, as clock/calendar do,
                        // so slow one-pixel moves can cross the release margin.
                        const auto width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
                        bounds.left=s->moveOrigin.left+cursor.x-s->moveCursor.x;
                        bounds.top=s->moveOrigin.top+cursor.y-s->moveCursor.y;
                        bounds.right=bounds.left+width;bounds.bottom=bounds.top+height;
                    }
                    const auto edges=s->snap.Edges();s->snap.Move(bounds);
                    if(edges!=s->snap.Edges())s->Paint();
                    return TRUE;
                }
                break;
            case WM_SIZING:
                if(!s->prefs.locked){
                    const auto edges=s->snap.Edges();s->resizing=true;s->moveAnchored=false;
                    s->snap.Resize(*reinterpret_cast<RECT*>(l),w);
                    if(edges!=s->snap.Edges())s->Paint();
                }
                break;
            case WM_EXITSIZEMOVE:{
                s->moveAnchored=false;s->interacting=false;
                const auto edges=s->snap.Edges();
                s->snap.Clear(!s->resizing);if(s->snap.Edges())SetTimer(hwnd,SnapTimer,260,nullptr);
                if(edges!=s->snap.Edges())s->Paint();
                s->Action(WidgetAction::Bounds);return 0;
            }
            case WM_DPICHANGED:{
                s->dpi=HIWORD(w);s->hitDirty=true;const auto* rect=reinterpret_cast<RECT*>(l);
                if(s->Mounted())s->WorkAreaChanged();
                else if(s->interacting||s->configuring)
                    SetWindowPos(hwnd,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
                else s->WorkAreaChanged();
                if(s->moveAnchored){
                    // A monitor transition can change the accepted origin as
                    // well as the size. Continue dragging from that new frame.
                    s->moveAnchored=GetWindowRect(hwnd,&s->moveOrigin)&&GetCursorPos(&s->moveCursor);
                    s->snap.Clear();
                }
                if(!s->configuring)s->Paint();
                if(!s->stopping&&s->ports.event)s->ports.event(hwnd,message,w,l);
                return 0;}
            case WM_DISPLAYCHANGE:s->WorkAreaChanged();return 0;
            case LumeMaterialStatusChangedMessage:
                if(!s->stopping){
                    // The first layered foreground may have been submitted
                    // before DWM showed the owner. Refresh it when glass is
                    // ready so a transparent hit surface cannot linger alone.
                    s->Paint();
                    if(s->ports.materialChanged)s->ports.materialChanged();
                }
                return 0;
            case NativeWidgetWindow::UpdateMessage:if(!s->stopping&&s->ports.update)s->ports.update();return 0;
            case WM_CLOSE:s->Action(WidgetAction::Close);return 0;
            case WM_DROPFILES:DragFinish(reinterpret_cast<HDROP>(w));return 0;
            case WM_NCDESTROY:widget_layers::Remove(hwnd);s->snap.Clear();RemovePropW(hwnd,L"AyuLegacyVisualEligible");RemovePropW(hwnd,lume::window_ids::DesktopWidgetProp);RemovePropW(hwnd,lume::window_ids::DesktopBottomProp);
                RemovePropW(hwnd,lume::window_ids::DesktopShelfProp);RemovePropW(hwnd,lume::window_ids::FileDropProp);RemovePropW(hwnd,widget_snap::Capability);RemovePropW(hwnd,widget_snap::ActiveEdges);
                SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);if(s->window==hwnd)s->window=nullptr;break;
        }
        return DefWindowProcW(hwnd,message,w,l);
    }
    HINSTANCE instance;std::wstring title;widget::Limits limits;WidgetWindowPorts ports;widget::Preferences prefs;
    float presentedScale=1.f,presentedCenterX=0,presentedCenterY=0;bool visualResizeHover=false;LPARAM bodyPressLogical=0,bodyPressRaw=0;
    HWND mountedParent=nullptr;bool idleRasterArmed=false;ULONGLONG lastRasterPaint=0;bool bodyDragPending=false;unsigned childGesture=0;POINT childStart{};RECT childOrigin{}; HWND window=nullptr;unsigned dpi=96;std::unique_ptr<WidgetCanvas> canvas;WidgetBitmap bitmap;WidgetMaterialRuntime material;
    bool selectionHot=false,selectionNonClient=false,hoverRedrawPending=false;
    hover_card::Motion hoverMotion;
    WidgetSnapController snap;unsigned remoteEdges=0;HWND remoteSource=nullptr;
    RECT moveOrigin{};POINT moveCursor{};bool moveAnchored=false,interacting=false;
    LayeredSurface surface;
    // hitShape widgets only: the display window, its surface and the hit mask.
    HWND display=nullptr;LayeredSurface displaySurface;WidgetBitmap hitBitmap;bool hitDirty=true;
    bool configuring=false,stopping=false,hover=false,closeHover=false,pressed=false,menu=false,resizing=false;
    bool placementFailed=false;
    bool visibilityKnown=false,contentVisible=false;
};
NativeWidgetWindow::NativeWidgetWindow(HINSTANCE instance,std::wstring title,widget::Limits limits,WidgetWindowPorts ports):
    state_(std::make_unique<State>(instance,std::move(title),limits,std::move(ports))){}
NativeWidgetWindow::~NativeWidgetWindow()=default;
bool NativeWidgetWindow::Configure(const widget::Preferences& p){return state_->Configure(p);}
bool NativeWidgetWindow::Start(){return state_->Start();}
void NativeWidgetWindow::Stop(){state_->Stop();}
bool NativeWidgetWindow::Paint(){return state_->Paint();}
bool NativeWidgetWindow::ContentVisible()const{return state_->ContentVisible();}
void NativeWidgetWindow::SetGlassScope(uint32_t scope){
    if(state_->ports.glassScope==scope)return;
    state_->ports.glassScope=scope;
    if(state_->window&&!state_->ports.bottom&&!state_->ports.hitShape&&(!state_->ports.shelf||state_->ports.adjustableOrganizer)){
        widget_layers::SetScope(state_->window,scope);
        widget_layers::SetOrganizerRoot(state_->window,!state_->Mounted()&&state_->ports.shelf&&state_->ports.adjustableOrganizer);
    }
    if(state_->window&&!state_->stopping)state_->Paint();
}
bool NativeWidgetWindow::PlacementFailed()const{return state_->placementFailed;}
HWND NativeWidgetWindow::Handle()const{return state_->window;}
widget::Preferences NativeWidgetWindow::Bounds()const{return state_->Bounds();}
std::optional<RECT> NativeWidgetWindow::PlacementFor(const widget::Preferences& p)const{return state_->PlacementFor(p);}
widget::Preferences NativeWidgetWindow::PreferredBounds()const{return state_->prefs;}
WidgetMaterialState NativeWidgetWindow::MaterialState()const{return state_->material.State();}
}



