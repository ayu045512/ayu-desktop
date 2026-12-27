#include "platform/windows/widget_ui/desktop_level.h"
#include <cstdio>
#include "apps/shell/balanced_game_policy.h"
#include "core/ui/webview_lifecycle.h"
#include <atomic>
#include <thread>
using namespace lume::platform::windows;
namespace {
int failures=0;
void Check(bool value,const char* why){if(!value){std::fprintf(stderr,"FAIL: %s\n",why);++failures;}}
LRESULT CALLBACK Proc(HWND h,UINT m,WPARAM w,LPARAM l){return DefWindowProcW(h,m,w,l);}
HWND Make(const wchar_t* name,RECT r,DWORD ex=WS_EX_TOOLWINDOW,HWND owner=nullptr,DWORD style=WS_POPUP|WS_VISIBLE){
    WNDCLASSW c{};c.hInstance=GetModuleHandleW(nullptr);c.lpfnWndProc=Proc;c.lpszClassName=name;RegisterClassW(&c);
    return CreateWindowExW(ex,name,L"Layer policy fixture",style,r.left,r.top,r.right-r.left,r.bottom-r.top,owner,nullptr,c.hInstance,nullptr);
}
void Pump(){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
DWORD peekAttribute=0,peekBytes=0;BOOL peekValue=FALSE;bool failPeekAttribute=false;
HRESULT WINAPI PeekAttribute(HWND,DWORD attribute,LPCVOID value,DWORD bytes){
    peekAttribute=attribute;peekBytes=bytes;
    if(value&&bytes==sizeof(BOOL))peekValue=*static_cast<const BOOL*>(value);
    return failPeekAttribute?E_FAIL:S_OK;
}
void BalancedGames(){
    using namespace window_layer;
    HWND widget=Make(L"LumeBalancedGameTest",{60,60,230,200});
    Context simulated;
    simulated.foreground=widget;simulated.foreignForeground=true;
    ULONGLONG now=100;
    lume::shell::BalancedGamePolicy policy;
    contextReader=[&]{return simulated;};
    balancedPolicy=[&](const Context& s){return policy.Observe(s,now);};
    Start();Register(widget,Kind::Desktop);
    // The fullscreen bounds deliberately do not cover this other screen.
    const RECT secondDisplay{1000,0,2000,1000};
    simulated.fullscreen.push_back(secondDisplay);Refresh();
    Check(balancedIdle && !IsWindowVisible(widget),"fullscreen pauses the other desktop");
    simulated.fullscreen.clear();now+=1500;Refresh();
    Check(balancedIdle && !IsWindowVisible(widget),"short task switch keeps surfaces parked");
    now+=600;Refresh();
    Check(!balancedIdle && IsWindowVisible(widget),"return restores the desktop");
    simulated.foregroundBounds=secondDisplay;
    simulated.fullscreen.push_back(secondDisplay);
    ApplyForegroundProtection(simulated,ShellSurfaceImage(L"C:/Windows/System32/ScreenClippingHost.exe"),
        QUNS_RUNNING_D3D_FULL_SCREEN);
    Refresh();
    Check(!balancedIdle&&IsWindowVisible(widget)&&!simulated.foreignForeground&&
        IsRectEmpty(&simulated.foregroundBounds),"system snipping overlay keeps balanced-mode widgets available");
    simulated.foreignForeground=true;
    wchar_t image[MAX_PATH]{};GetModuleFileNameW(nullptr,image,MAX_PATH);
    policy.Configure(true,{std::filesystem::path(image).u8string()});Refresh();
    Check(balancedIdle,"explicit windowed game matches its foreground executable");
    policy.Configure(false,{std::filesystem::path(image).u8string()});Refresh();
    Check(!balancedIdle && IsWindowVisible(widget),"turning off balanced mode restores immediately");
    Stop();contextReader={};DestroyWindow(widget);
}
void ManagerScreenshotScenario(){
    using namespace window_layer;
    constexpr RECT screen{0,0,800,600};
    HWND manager=Make(lume::window_ids::ManagerClass,{100,80,700,520},0);
    HWND game=Make(L"AyuTestFullscreenGame",screen);
    HWND secondScreenGame=Make(L"AyuTestSecondScreenGame",{800,0,1600,600});
    HWND overlay=Make(L"Qt5152QWindowIcon",screen,WS_EX_TOPMOST|WS_EX_TOOLWINDOW);
    HWND transparent=Make(L"AyuTestTransparentOverlay",screen,WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT);
    Check(manager&&game&&secondScreenGame&&overlay&&transparent,"isolated manager and capture surfaces created");
    if(!manager||!game||!secondScreenGame||!overlay||!transparent){
        for(HWND window:{transparent,overlay,secondScreenGame,game,manager})if(window)DestroyWindow(window);
        return;
    }
    lume::shell::BalancedGamePolicy policy;
    lume::ui::WebViewLifecycle lifecycle;
    lifecycle.OnReady();
    bool covered=false;
    unsigned hiddenEvents=0,resumeEvents=0;
    ULONGLONG now=100;
    const auto observe=[&](Context state){
        policy.Observe(state,now+=40);
        const bool desired=lume::shell::ManagerGameCovered(covered,policy.InFront(),manager,state);
        if(covered!=desired){
            covered=desired;
            const auto actions=covered?lifecycle.OnHidden():lifecycle.OnVisible();
            if(covered)hiddenEvents++;else resumeEvents++;
            Check(std::any_of(actions.begin(),actions.end(),[&](const auto& action){
                return action.type==lume::ui::WebViewLifecycle::Action::Type::NotifyVisibility&&action.visible==!covered;
            }),"real WebView lifecycle receives exactly the intended coverage transition");
        }
        Check(IsWindowVisible(manager)&&!IsIconic(manager),"manager HWND always remains available");
    };
    const auto front=[&](HWND hwnd,bool fullscreen){
        Context frontState;frontState.foreground=hwnd;frontState.foreignForeground=hwnd!=manager;
        GetWindowRect(hwnd,&frontState.foregroundBounds);
        if(fullscreen)frontState.fullscreen={screen};
        return frontState;
    };
    observe(front(manager,false));
    const auto captured=[&](const wchar_t* image,const wchar_t* /*label*/){
        RECT bounds{};wchar_t cls[128]{};GetWindowRect(overlay,&bounds);
        GetClassNameW(overlay,cls,ARRAYSIZE(cls));
        auto state=front(overlay,true);
        // Production detection requires a different process; the fixture uses
        // the exact shape detector with real HWND bounds/style/class and a
        // synthetic executable identity. No real external app is launched.
        state.screenshotCapture=capture_overlay::Shape(image,bounds,screen,
            static_cast<DWORD>(GetWindowLongPtrW(overlay,GWL_STYLE)),
            static_cast<DWORD>(GetWindowLongPtrW(overlay,GWL_EXSTYLE)),cls);
        Check(state.screenshotCapture,"known screenshot app identity and real topmost popup shape recognized");
        return state;
    };
    for(const wchar_t* image:{L"Weixin.exe",L"WeChat.exe",L"QQ.exe",L"TIM.exe",L"SnippingTool.exe",
         L"ScreenClippingHost.exe",L"ScreenSketch.exe",L"QQScreenShot.exe",L"Snipaste.exe",L"PixPin.exe"}){
        const auto capture=captured(image,L"capture");
        for(unsigned iteration=0;iteration<4;++iteration){
            SendMessageW(manager,WM_ACTIVATE,WA_INACTIVE,reinterpret_cast<LPARAM>(overlay));
            observe(capture);
            SendMessageW(manager,WM_ACTIVATE,WA_ACTIVE,reinterpret_cast<LPARAM>(overlay));
            observe(front(manager,false));
            Check(!covered&&hiddenEvents==0&&resumeEvents==0,
                "screenshot focus transition must not hide, suspend, or resume a visible WebView");
        }
    }
    auto unknownOverlay=front(transparent,true);
    unknownOverlay.foregroundBounds={}; // real Context excludes layered/transparent occluders
    observe(unknownOverlay);
    Check(!covered&&hiddenEvents==0&&resumeEvents==0,"transparent capture-like overlay cannot claim manager coverage");
    observe(front(game,true));
    Check(covered&&hiddenEvents==1&&resumeEvents==0,"genuine opaque fullscreen game still pauses covered manager");
    lifecycle.OnCleanupAcknowledged(1);
    lifecycle.OnSuspendCompleted(1,true);
    for(unsigned iteration=0;iteration<4;++iteration){
        observe(captured(L"Weixin.exe",L"capture over game"));
        observe(front(game,true));
        Check(covered&&hiddenEvents==1&&resumeEvents==0,"screenshot over fullscreen game keeps existing manager suspension");
    }
    observe(front(manager,false));
    Check(!covered&&hiddenEvents==1&&resumeEvents==1,"genuine game dismissal resumes manager once");
    auto remote=front(secondScreenGame,true);remote.fullscreen={{800,0,1600,600}};
    observe(remote);
    Check(!covered&&hiddenEvents==1&&resumeEvents==1,"game on other display cannot suspend visible manager");
    observe(front(manager,false));
    for(HWND hwnd:{transparent,overlay,secondScreenGame,game,manager})DestroyWindow(hwnd);
}
void FullscreenProtectionDisabled(){
    using namespace window_layer;
    HWND widget=Make(L"LumeCaptureWidget",{30,30,230,200});
    HWND dock=Make(L"LumeCaptureDock",{30,500,770,585});
    HWND island=Make(L"LumeCaptureIsland",{290,10,510,55});
    Check(Register(widget,Kind::Desktop)&&Register(dock,Kind::Desktop)&&
          Register(island,Kind::Island,nullptr,true,true),"register desktop capture fixtures");
    Context simulated;
    contextReader=[&]{return simulated;};
    unsigned gameChecks=0;
    balancedPolicy=[&](const Context&){++gameChecks;return true;};
    Start(false);
    const auto visible=[&]{
        return IsWindowVisible(widget)&&IsWindowVisible(dock)&&IsWindowVisible(island)&&
            !Suppressed(widget)&&!Suppressed(dock)&&!Suppressed(island)&&!balancedIdle;
    };
    Check(gameChecks==1&&balancedPolicyIdle&&!balancedIdle&&visible(),
          "balanced resource policy runs while fullscreen component hiding is disabled");
    constexpr RECT screen{0,0,800,600};
    simulated.foreignForeground=true;
    simulated.fullscreen={screen};
    Refresh();Pump();
    Check(visible()&&!Protected(screen,ReadContext()),"an unrecognized fullscreen crop overlay leaves all residents visible");
    simulated.fullscreen.clear();simulated.exclusive=simulated.allDisplays=true;
    Refresh();Pump();
    Check(visible()&&gameChecks>=3&&!balancedIdle,
          "exclusive notifications keep residents visible while the balanced policy continues to run");
    simulated={};Refresh();Pump();
    Check(visible(),"dismissed overlay leaves residents visible");
    Stop();contextReader={};
    for(HWND window:{island,dock,widget})DestroyWindow(window);
}
void PopupContentOcclusion(){
    using namespace window_layer;
    Check(ForegroundCanOccludeContent(0),"opaque foreground bounds can occlude desktop content");
    Check(!ForegroundCanOccludeContent(WS_EX_LAYERED)&&!ForegroundCanOccludeContent(WS_EX_TRANSPARENT),
          "layered and transparent foregrounds do not claim full content occlusion");
    HWND widget=Make(L"LumePopupOcclusionWidget",{30,30,230,200});
    Check(Register(widget,Kind::Desktop),"register popup occlusion fixture");
    Context simulated;simulated.foreignForeground=true;simulated.foregroundBounds={0,0,800,600};
    contextReader=[&]{return simulated;};Start(false);
    Check(ContentOccluded(widget)&&!ContentVisible(widget)&&IsWindowVisible(widget)&&!Suppressed(widget)&&
          GetPropW(widget,lume::window_ids::ContentOccludedProp),
          "full-screen popup pauses covered desktop content without hiding its owner window");
    simulated.foregroundBounds={0,0,120,100};Update(simulated);
    Check(!ContentOccluded(widget)&&ContentVisible(widget)&&
          !GetPropW(widget,lume::window_ids::ContentOccludedProp),
          "uncovered desktop content resumes when the foreground no longer covers it");
    Stop();contextReader={};DestroyWindow(widget);
}
void DesktopPeekScenario(){
    using namespace window_layer;
    HWND desktop=Make(L"LumeNativeDesktopPeekRoot",{30,30,230,200});
    // Exercise the DWM contract through an injected setter: do not depend on
    // DwmGetWindowAttribute supporting an attribute documented for setting.
    Check(desktop_peek::SetExcluded(desktop,true,PeekAttribute)&&desktop_peek::Excluded(desktop),
          "successful desktop peek exclusion publishes its companion inheritance state");
    Check(peekAttribute==DWMWA_EXCLUDED_FROM_PEEK&&peekBytes==sizeof(BOOL)&&peekValue==TRUE,
          "desktop exclusion uses EXCLUDED_FROM_PEEK rather than disabling application previews");
    failPeekAttribute=true;
    Check(!desktop_peek::SetExcluded(desktop,false,PeekAttribute)&&desktop_peek::Excluded(desktop),
          "failed DWM changes never publish a false inherited state");
    failPeekAttribute=false;
    Check(desktop_peek::SetExcluded(desktop,false,PeekAttribute)&&!desktop_peek::Excluded(desktop)&&peekValue==FALSE,
          "releasing peek exclusion restores default behavior");
    HWND bar=Make(L"LumeNativeDesktopPeekBar",{30,200,230,240});
    HWND island=Make(L"LumePeekIsland",{250,30,450,90});
    HWND popup=Make(L"LumePeekTransient",{40,40,180,160},WS_EX_TOOLWINDOW,desktop);
    HWND editor=Make(L"LumePeekEditor",{50,50,190,170},WS_EX_TOOLWINDOW,desktop);
    HWND tool=Make(L"LumePeekTool",{40,40,180,160});
    HWND manager=Make(lume::window_ids::ManagerClass,{0,0,600,500},0);
    HWND glass=Make(L"LumePeekGlass",{30,30,230,200});
    HWND managerGlass=Make(L"LumePeekManagerGlass",{0,0,600,500});
    Check(Register(desktop,Kind::Desktop)&&Register(bar,Kind::Desktop,desktop)&&
          Register(island,Kind::Island,nullptr,true)&&Register(popup,Kind::Popup,desktop)&&
          Register(editor,Kind::Editor,desktop)&&Register(tool,Kind::ExplicitTool),"register desktop and transient peek fixtures");
    Check(desktop_peek::Excluded(desktop)&&desktop_peek::Excluded(bar)&&desktop_peek::Excluded(island),
          "resident Dock layers and islands remain visible during another application's peek");
    Check(!desktop_peek::Excluded(popup)&&!desktop_peek::Excluded(editor)&&!desktop_peek::Excluded(tool)&&
          !desktop_peek::Excluded(manager),"menus editors tools and manager retain normal Aero Peek behavior");
    Check(desktop_peek::SyncFromOwner(glass,bar)&&desktop_peek::Excluded(glass),
          "worker-owned desktop material inherits the desktop exclusion");
    Check(desktop_peek::SyncFromOwner(managerGlass,manager)&&!desktop_peek::Excluded(managerGlass),
          "management window material retains ordinary application preview behavior");
    Check(desktop_peek::SyncFromOwner(glass,manager)&&!desktop_peek::Excluded(glass),
          "material exclusion follows its current owner without retaining a stale desktop role");
    Context next;next.foreignForeground=true;next.fullscreen={{0,0,800,600}};
    contextReader=[&]{return next;};Start();Pump();
    Check(!IsWindowVisible(desktop)&&!IsWindowVisible(bar)&&!IsWindowVisible(island)&&desktop_peek::Excluded(desktop),
          "peek exclusion never bypasses genuine fullscreen suppression");
    Stop();contextReader={};
    for(HWND window:{managerGlass,glass,manager,tool,editor,popup,island,bar,desktop})DestroyWindow(window);
}
struct BlockedGlassFixture { HWND owner=nullptr; std::atomic<unsigned> requests{0}; };
LRESULT CALLBACK BlockedGlassProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCCREATE)
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    if(message==lume::window_ids::GlassRestackMessage){
        auto* fixture=reinterpret_cast<BlockedGlassFixture*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        RemovePropW(window,lume::window_ids::GlassRestackPendingProp);
        ++fixture->requests;
        HWND anchor=GetWindow(fixture->owner,GW_HWNDNEXT);
        if(GetPropW(anchor,lume::window_ids::DesktopCompanionOwnerProp)!=fixture->owner)anchor=fixture->owner;
        SetWindowPos(window,anchor,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
        return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
void BlockedMaterialRestackScenario(){
    HWND owner=Make(L"LumeNativeDesktopBlockedMaterialOwner",{40,40,240,200});
    HWND display=Make(L"LumeBlockedMaterialDisplay",{40,40,240,200});
    SetPropW(display,lume::window_ids::DesktopCompanionOwnerProp,owner);
    WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=BlockedGlassProc;
    type.lpszClassName=L"LumeBlockedMaterialWorker";RegisterClassW(&type);
    const HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr),release=CreateEventW(nullptr,TRUE,FALSE,nullptr),
        stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Check(ready&&release&&stop,"create blocked material test signals");
    if(!ready||!release||!stop){
        if(ready)CloseHandle(ready);if(release)CloseHandle(release);if(stop)CloseHandle(stop);
        DestroyWindow(display);DestroyWindow(owner);return;
    }
    const HDESK desktop=GetThreadDesktop(GetCurrentThreadId());
    BlockedGlassFixture fixture;fixture.owner=owner;
    std::atomic<HWND> glass{nullptr};
    std::thread worker([&]{
        if(!SetThreadDesktop(desktop)){SetEvent(ready);return;}
        const HWND surface=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"Blocked material fixture",WS_POPUP|WS_VISIBLE,
            40,40,200,160,nullptr,nullptr,type.hInstance,&fixture);
        if(surface)SetPropW(surface,lume::window_ids::GlassSurfaceOwnerProp,owner);
        glass=surface;SetEvent(ready);
        // Model a renderer busy inside a WGC RPC: it owns a visible HWND but
        // cannot dispatch window messages until its independent work returns.
        WaitForSingleObject(release,INFINITE);
        while(WaitForSingleObject(stop,0)!=WAIT_OBJECT_0){
            MsgWaitForMultipleObjectsEx(1,&stop,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);Pump();
        }
        if(surface)DestroyWindow(surface);
    });
    // CreateWindow can synchronously consult the desktop's other GUI thread.
    // The simulated stall begins after creation, once the worker signals ready.
    const auto readyDeadline=GetTickCount64()+3000;
    while(WaitForSingleObject(ready,0)==WAIT_TIMEOUT && GetTickCount64()<readyDeadline) {
        MsgWaitForMultipleObjects(1,&ready,FALSE,50,QS_SENDMESSAGE);
        MSG sent{};PeekMessageW(&sent,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
    }
    Check(glass.load()!=nullptr,"worker owns an isolated material surface");
    // The watchdog makes the unfixed synchronous implementation fail a bounded
    // timing assertion instead of hanging the whole suite indefinitely.
    std::thread watchdog([&]{WaitForSingleObject(release,700);SetEvent(release);});
    const auto started=GetTickCount64();
    for(int n=0;n<20;++n)desktop_level::KeepOwnedGlassBelow(owner);
    const auto elapsed=GetTickCount64()-started;
    Check(elapsed<250,"desktop restacks never wait for a blocked material worker");
    Check(fixture.requests==0&&GetPropW(glass.load(),lume::window_ids::GlassRestackPendingProp),
          "repeated restacks coalesce while the material worker cannot pump messages");
    SetEvent(release);
    const auto deadline=GetTickCount64()+2000;
    while(GetTickCount64()<deadline&&
          (GetWindow(owner,GW_HWNDNEXT)!=display||GetWindow(display,GW_HWNDNEXT)!=glass.load()||fixture.requests==0)){
        Pump();Sleep(2);
    }
    Check(fixture.requests==1,"one queued material request handles a burst of desktop events");
    Check(GetWindow(owner,GW_HWNDNEXT)==display&&GetWindow(display,GW_HWNDNEXT)==glass.load(),
          "resumed material restores owner display glass family order");
    SetEvent(stop);
    while(WaitForSingleObject(worker.native_handle(),0)!=WAIT_OBJECT_0){Pump();Sleep(2);}
    worker.join();watchdog.join();
    CloseHandle(stop);CloseHandle(release);CloseHandle(ready);
    DestroyWindow(display);DestroyWindow(owner);
}
void ShellTransitionScenario(){
    using namespace window_layer;
    Context next;
    contextReader=[&]{return next;};
    HWND primary=Make(L"LumeNativeDesktopShellPrimary",{30,30,230,200});
    HWND secondary=Make(L"LumeNativeDesktopShellSecondary",{1030,30,1230,200});
    Check(Register(primary,Kind::Desktop)&&Register(secondary,Kind::Desktop),"register shell transition desktop fixtures");
    unsigned hides=0;
    observer=[&](HWND,Kind,bool blocked){if(blocked)++hides;};
    Start();
    // Model the foreground facts gathered by Capture, then run its production
    // resolver and the actual HWND suppression path. Shell foregrounds can
    // have a full-monitor rectangle or no rectangle while QUNS remains stale.
    for(const auto notification:{QUNS_ACCEPTS_NOTIFICATIONS,QUNS_RUNNING_D3D_FULL_SCREEN,QUNS_PRESENTATION_MODE}){
        for(const bool covering:{false,true}){
            next={};next.foreignForeground=true;
            if(covering)next.fullscreen={{0,0,800,600},{800,0,1600,600}};
            ApplyForegroundProtection(next,true,notification);Update(next);Pump();
            Check(IsWindowVisible(primary)&&IsWindowVisible(secondary)&&!Suppressed(primary)&&!Suppressed(secondary),
                  "taskbar thumbnails and shell overlays never suppress either monitor for geometry or stale QUNS");
            Check(!next.exclusive&&!next.allDisplays&&next.fullscreen.empty(),"shell context contains no fullscreen protection");
        }
    }
    Check(hides==0,"opening and closing shell thumbnails never causes transient hide and restore");
    Check(ExplorerSurfaceClass(L"TaskListThumbnailWnd")&&ExplorerSurfaceClass(L"Shell_SecondaryTrayWnd")&&
          ExplorerSurfaceClass(L"Progman")&&!ExplorerSurfaceClass(L"CabinetWClass")&&
          !ExplorerSurfaceClass(L"ExploreWClass")&&!ExplorerSurfaceClass(L""),
          "Explorer shell UI is distinct from File Explorer application windows");
    next={};next.foreignForeground=true;next.fullscreen={{0,0,800,600}};
    ApplyForegroundProtection(next,false,QUNS_RUNNING_D3D_FULL_SCREEN);Update(next);Pump();
    Check(!IsWindowVisible(primary)&&IsWindowVisible(secondary)&&next.exclusive&&!next.allDisplays,
          "genuine fullscreen game still suppresses only its located monitor");
    // Returning to taskbar UI must remove protection even when the API still
    // reports the game; restoring widgets must not depend on that API settling.
    ApplyForegroundProtection(next,true,QUNS_RUNNING_D3D_FULL_SCREEN);Update(next);Pump();
    Check(IsWindowVisible(primary)&&IsWindowVisible(secondary),"shell foreground immediately releases stale game suppression");
    next={};next.foreignForeground=true;next.fullscreen={{0,0,800,600}};
    ApplyForegroundProtection(next,ExplorerSurfaceClass(L"CabinetWClass"),QUNS_ACCEPTS_NOTIFICATIONS);Update(next);Pump();
    Check(!IsWindowVisible(primary)&&IsWindowVisible(secondary),"fullscreen File Explorer retains monitor-local application protection");
    next={};next.foreignForeground=true;
    ApplyForegroundProtection(next,false,QUNS_ACCEPTS_NOTIFICATIONS);Update(next);Pump();
    Check(IsWindowVisible(primary)&&IsWindowVisible(secondary),"ordinary windowed application leaves the desktop available");
    ApplyForegroundProtection(next,false,QUNS_RUNNING_D3D_FULL_SCREEN);Update(next);Pump();
    Check(!IsWindowVisible(primary)&&!IsWindowVisible(secondary)&&next.allDisplays,
          "unlocated exclusive game still protects all displays");
    Stop();contextReader={};DestroyWindow(primary);DestroyWindow(secondary);
}
void MaximizedWorkAreaTransitionScenario(){
    using namespace window_layer;
    // Observed Chromium custom frame: maximized, THICKFRAME, no CAPTION/POPUP.
    constexpr DWORD observedStyle=0x15070000;
    const RECT monitor{0,0,2560,1440},workArea{0,0,2560,1380};
    Context next;contextReader=[&]{return next;};
    HWND primary=Make(L"LumeNativeDesktopMaximizedPrimary",{30,30,230,200});
    HWND bar=Make(L"LumeNativeDesktopMaximizedBar",{30,220,230,260},WS_EX_TOOLWINDOW,primary);
    HWND secondary=Make(L"LumeNativeDesktopMaximizedSecondary",{2630,30,2830,200});
    HWND island=Make(L"LumeMaximizedIsland",{30,30,230,90});
    Check(Register(primary,Kind::Desktop)&&Register(bar,Kind::Desktop,primary)&&
          Register(secondary,Kind::Desktop)&&Register(island,Kind::Island,nullptr,true),
          "register ordinary-maximize transition fixture families");
    unsigned hides=0;observer=[&](HWND,Kind,bool blocked){if(blocked)++hides;};Start();
    const auto apply=[&](const RECT& bounds,bool maximized,DWORD style,QUERY_USER_NOTIFICATION_STATE notification){
        next={};next.foreignForeground=true;
        if(ForegroundCoversMonitor(bounds,monitor,maximized,style,notification))next.fullscreen.push_back(monitor);
        ApplyForegroundProtection(next,false,notification);Update(next);Pump();
    };
    for(const auto notification:{QUNS_BUSY,QUNS_ACCEPTS_NOTIFICATIONS}){
        for(const auto& bounds:{monitor,workArea,monitor,workArea}){
            apply(bounds,true,observedStyle,notification);
            Check(next.fullscreen.empty()&&!next.exclusive&&!next.allDisplays,
                  "ordinary maximized full-monitor and work-area frames never create fullscreen protection");
            Check(IsWindowVisible(primary)&&IsWindowVisible(bar)&&IsWindowVisible(secondary)&&IsWindowVisible(island)&&
                  !Suppressed(primary)&&!Suppressed(bar)&&!Suppressed(island),
                  "temporary work-area changes keep desktop Dock-family and island windows visible");
        }
    }
    Check(hides==0,"1440-to-1380 maximized work-area transitions never transiently suppress and restore visuals");
    Check(!ForegroundCoversMonitor(monitor,monitor,true,WS_OVERLAPPEDWINDOW|WS_MAXIMIZE,QUNS_BUSY),
          "ordinary captioned maximized windows also ignore temporary monitor-sized geometry");
    Check(ForegroundCoversMonitor(monitor,monitor,false,observedStyle,QUNS_BUSY),
          "nonmaximized monitor-sized application retains geometric fullscreen protection");
    for(const auto borderlessStyle:{static_cast<DWORD>(WS_POPUP|WS_VISIBLE|WS_MAXIMIZE),observedStyle&~WS_THICKFRAME}){
        apply(monitor,true,borderlessStyle,QUNS_ACCEPTS_NOTIFICATIONS);
        Check(!IsWindowVisible(primary)&&!IsWindowVisible(bar)&&!IsWindowVisible(island)&&IsWindowVisible(secondary)&&
              next.fullscreen.size()==1&&!next.exclusive&&!next.allDisplays,
              "zoomed borderless or popup fullscreen still suppresses only its monitor");
        apply(workArea,true,borderlessStyle,QUNS_ACCEPTS_NOTIFICATIONS);
        Check(IsWindowVisible(primary)&&IsWindowVisible(bar)&&IsWindowVisible(island),
              "leaving genuine borderless fullscreen restores the desktop family");
    }
    for(const auto notification:{QUNS_RUNNING_D3D_FULL_SCREEN,QUNS_PRESENTATION_MODE}){
        apply(monitor,true,observedStyle,notification);
        Check(!IsWindowVisible(primary)&&!IsWindowVisible(bar)&&!IsWindowVisible(island)&&IsWindowVisible(secondary)&&
              next.fullscreen.size()==1&&next.exclusive&&!next.allDisplays,
              "exclusive and presentation protection retains monitor location even with maximized frame styles");
        apply(workArea,true,observedStyle,QUNS_ACCEPTS_NOTIFICATIONS);
    }
    Stop();contextReader={};for(const HWND window:{island,bar,primary,secondary})DestroyWindow(window);
}
void FullscreenInputReleaseScenario(){
    using namespace window_layer;
    Context next;
    contextReader=[&]{return next;};
    HWND desktop=Make(L"LumeInputReleaseDesktop",{30,30,230,200});
    HWND popup=Make(L"LumeInputReleasePopup",{40,40,180,160},WS_EX_TOOLWINDOW,desktop);
    HWND companion=Make(L"LumeInputReleaseCompanion",{30,30,230,200});
    HWND application=Make(L"LumeInputReleaseApplication",{0,0,800,600},0);
    Check(desktop&&popup&&companion&&application,"create isolated fullscreen input fixtures");
    SetPropW(companion,lume::window_ids::DesktopCompanionOwnerProp,desktop);
    Check(Register(desktop,Kind::Desktop)&&Register(popup,Kind::Popup,desktop)&&
          Register(companion,Kind::Desktop,desktop),"register input fixture family");
    Start();
    SetActiveWindow(application);SetFocus(application);
    Check(GetActiveWindow()==application&&GetFocus()==application,"isolated application owns focus before suppression");
    for(const HWND captured:{desktop,popup}){
        ShowWindow(desktop,SW_SHOWNOACTIVATE);ShowWindow(popup,SW_SHOWNOACTIVATE);
        ShowWindow(companion,SW_SHOWNOACTIVATE);
        SetCapture(captured);
        Check(GetCapture()==captured,"desktop or popup starts with a real thread capture");
        next.foreignForeground=true;next.fullscreen={{0,0,800,600}};next.exclusive=true;
        Update(next);Pump();
        Check(GetCapture()==nullptr,"fullscreen suppression releases an active desktop-family mouse capture");
        Check(!IsWindowVisible(desktop)&&!IsWindowVisible(popup)&&!IsWindowVisible(companion),
              "capturing owner popup and companion all leave the protected display");
        Check(GetActiveWindow()==application&&GetFocus()==application,
              "fullscreen suppression preserves application activation and focus");
        SetCapture(application);
        Check(GetCapture()==application,"isolated application can hold capture during fullscreen");
        next={};Update(next);Pump();
        Check(GetCapture()==application&&GetActiveWindow()==application&&GetFocus()==application,
              "desktop restoration never steals the application's capture focus or activation");
        Check(IsWindowVisible(desktop)&&IsWindowVisible(companion)&&!IsWindowVisible(popup),
              "restoration shows resident surfaces without reviving the dismissed popup");
        if(GetCapture()==application)ReleaseCapture();
    }
    Stop();contextReader={};
    for(HWND window:{application,companion,popup,desktop})DestroyWindow(window);
}
void Scenario(){
    using namespace window_layer;
    Context next;
    contextReader=[&]{return next;};
    HWND a=Make(L"LumeNativeDesktopPolicyA",{30,30,230,200});
    HWND b=Make(L"LumeNativeDesktopPolicyB",{1030,30,1230,200});
    HWND cross=Make(L"LumeNativeDesktopPolicyCross",{700,30,1100,200});
    HWND popup=Make(L"LumePolicyPopup",{40,40,180,160},WS_EX_TOOLWINDOW|WS_EX_TOPMOST,a);
    HWND editor=Make(L"LumePolicyEditor",{50,50,190,170},WS_EX_TOOLWINDOW|WS_EX_TOPMOST,a);
    HWND companion=Make(L"LumePolicyDisplay",{30,30,230,200});
    SetPropW(companion,lume::window_ids::DesktopCompanionOwnerProp,a);
    Check(a&&b&&cross&&popup&&editor&&companion,"create isolated window families");
    Check(Register(a,Kind::Desktop)&&Register(b,Kind::Desktop)&&Register(cross,Kind::Desktop)&&
          Register(popup,Kind::Popup,a)&&Register(editor,Kind::Editor,a)&&Register(companion,Kind::Desktop,a),"register all family members");
    Check(!(GetWindowLongPtrW(popup,GWL_EXSTYLE)&WS_EX_TOPMOST)&&!(GetWindowLongPtrW(editor,GWL_EXSTYLE)&WS_EX_TOPMOST),
          "transient windows do not retain global topmost");
    Check(ShellSurfaceImage(L"C:/Windows/SystemApps/ShellExperienceHost_cw5n1h2txyewy/ShellExperienceHost.exe")&&
          ShellSurfaceImage(L"C:/Windows/SystemApps/MicrosoftWindows.Client.CBS_cw5n1h2txyewy/searchhost.exe")&&
          ShellSurfaceImage(L"C:/WindowsApps/Microsoft.ScreenSketch/SnippingTool.exe")&&
          !ShellSurfaceImage(L"C:/Games/Game.exe")&&!ShellSurfaceImage(nullptr),"shell overlays never count as fullscreen applications");
    Check(Covers({0,0,800,600},{0,0,800,600})&&!Covers({0,0,800,560},{0,0,800,600}),"borderless fullscreen differs from work-area maximize");
    Start();next.fullscreen={{0,0,800,600}};next.foreignForeground=true;Update(next);Pump();
    Check(!IsWindowVisible(a)&&!IsWindowVisible(cross)&&IsWindowVisible(b),"fullscreen protects its display and crossing windows only");
    SetWindowPos(b,nullptr,60,50,200,170,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);Pump();
    Check(!IsWindowVisible(b),"moving into a protected display is checked against the new bounds");
    SetWindowPos(b,nullptr,1030,30,200,170,SWP_NOZORDER|SWP_NOACTIVATE);Refresh();Pump();
    Check(!IsWindowVisible(popup)&&!IsWindowVisible(editor)&&!IsWindowVisible(companion),"all attached visuals and dialogs leave together");
    ShowWindow(a,SW_SHOWNOACTIVATE);ShowWindow(popup,SW_SHOWNOACTIVATE);Pump();
    Check(!IsWindowVisible(a)&&!IsWindowVisible(popup),"late show cannot bypass active suppression");
    HWND cold=Make(L"LumeNativeDesktopCold",{30,40,240,230},WS_EX_TOOLWINDOW,nullptr,WS_POPUP);
    Register(cold,Kind::Desktop);desktop_level::Place(cold,true);Pump();
    Check(!IsWindowVisible(cold)&&Suppressed(cold),"component enabled during fullscreen remains hidden");
    next.fullscreen.clear();next.foreignForeground=false;Update(next);Pump();
    Check(IsWindowVisible(a)&&IsWindowVisible(b)&&IsWindowVisible(cross)&&IsWindowVisible(editor)&&IsWindowVisible(companion),"ordinary windows and editor resume their prior display intent");
    Check(!IsWindowVisible(popup),"expired popup does not reopen after fullscreen");
    Check(IsWindowVisible(cold),"component enabled during fullscreen appears when the display is available");
    DestroyWindow(cold);
    ShowWindow(a,SW_HIDE);next.allDisplays=true;Update(next);Pump();next.allDisplays=false;Update(next);Pump();
    Check(!IsWindowVisible(a)&&IsWindowVisible(b),"user-hidden component stays hidden after a global exclusive interval");
    const HWND doomed=Make(L"LumePolicyDisposable",{20,20,80,80});Register(doomed,Kind::Desktop);
    DestroyWindow(doomed);Check(!windows.count(doomed),"destroy unregisters window generation");
    HWND island=Make(L"LumePolicyIsland",{30,30,230,90},WS_EX_TOOLWINDOW|WS_EX_TOPMOST);
    HWND ordinary=Make(L"LumePolicyIslandOrdinaryApp",{0,0,800,560},0);
    HWND islandPopup=Make(L"LumePolicyIslandMenu",{40,45,180,150},WS_EX_TOOLWINDOW|WS_EX_TOPMOST,island);
    Register(island,Kind::Island,nullptr,true,true);Register(islandPopup,Kind::Popup,island);
    SetWindowPos(island,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    Check((GetWindowLongPtrW(island,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
          (GetWindowLongPtrW(islandPopup,GWL_EXSTYLE)&WS_EX_TOPMOST),"explicit island and its menu may overlay ordinary applications");
    Check(desktop_level::Above(island,ordinary),"explicit island is actually above the ordinary application in Z order");
    next.fullscreen={{0,0,800,600}};next.foreignForeground=true;Update(next);Pump();
    Check(!IsWindowVisible(island)&&!IsWindowVisible(islandPopup),"island defaults to hiding its whole family in fullscreen");
    ConfigureIsland(island,true,false);Pump();
    Check(IsWindowVisible(island)&&!Suppressed(island)&&(GetWindowLongPtrW(island,GWL_EXSTYLE)&WS_EX_TOPMOST),
          "island fullscreen option can permit an ordinary fullscreen application");
    Check(!IsWindowVisible(cross)&&Suppressed(cross),"island choice never disables other components' fullscreen protection");
    ShowWindow(islandPopup,SW_SHOWNOACTIVATE);Pump();
    Check(IsWindowVisible(islandPopup),"new island popup inherits the explicit fullscreen choice");
    next.exclusive=true;Update(next);Pump();
    ShowWindow(island,SW_SHOWNOACTIVATE);Pump();
    Check(!IsWindowVisible(island)&&!IsWindowVisible(islandPopup),"exclusive game protection overrides island settings and late shows");
    next.exclusive=false;next.fullscreen.clear();next.foreignForeground=false;Update(next);Pump();
    Check(IsWindowVisible(island)&&!IsWindowVisible(islandPopup),"island restores without reviving an expired menu");
    next.allDisplays=true;Update(next);Pump();
    Check(!IsWindowVisible(island),"unlocated exclusive or presentation protection still hides the island");
    next.allDisplays=false;Update(next);Pump();
    DestroyWindow(islandPopup);DestroyWindow(island);DestroyWindow(ordinary);
    Stop();contextReader={};
    for(HWND h:{popup,editor,companion,a,b,cross})DestroyWindow(h);

    HWND host=Make(L"LumePolicyDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    HWND app=Make(L"LumePolicyOrdinaryApp",{0,0,600,500},0);
    HWND widget=Make(L"LumeNativeDesktopPolicyWidget",{30,30,230,200});
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    SetWindowPos(host,HWND_BOTTOM,0,0,0,0,flags);
    desktop_level::foregroundDesktop=nullptr;
    desktop_level::Place(widget,true);
    desktop_level::Select(widget);
    Check(!desktop_level::Above(widget,app),"click cannot lift a desktop widget above an application");
    SetWindowPos(app,HWND_BOTTOM,0,0,0,0,flags);
    desktop_level::Watcher::ForegroundChanged(app);desktop_level::Place(widget,false);
    Check(!desktop_level::Above(widget,app),"application below a raised desktop remains a ceiling");
    for(HWND h:{widget,app,view,host})DestroyWindow(h);
}
void DesktopRestoreScenario(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    desktop_level::desktopPlacementAnchor.Reset();
    Context next;bool atDesktop=false;
    contextReader=[&]{return next;};desktopForeground=[&]{return atDesktop;};
    HWND host=Make(L"LumePolicyRestoreDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    HWND app=Make(L"LumePolicyRestoreBrowser",{0,0,800,560},0);
    HWND widget=Make(L"LumeNativeDesktopRestoreWidget",{30,30,230,200});
    HWND dock=Make(L"LumeNativeDesktopRestoreDock",{250,500,600,570});
    Check(Register(widget,Kind::Desktop)&&Register(dock,Kind::Desktop),"register resident restore fixtures");
    Start();SetWindowPos(host,HWND_BOTTOM,0,0,0,0,flags);
    for(HWND window:{widget,dock}){
        ShowWindow(window,SW_MINIMIZE);
        Check(IsIconic(window)&&WantsDesktop(window),"Show Desktop minimization preserves resident visibility intent");
        SendMessageW(window,RestackMessage(),0,0);
        Check(IsIconic(window),"application foreground does not restore a minimized desktop surface");
    }
    atDesktop=true;desktop_level::foregroundDesktop=host;
    SetWindowPos(host,HWND_TOP,0,0,0,0,flags);
    desktop_level::RequestAll();Pump();
    for(HWND window:{widget,dock}){
        desktop_level::Place(window,false);
        Check(IsWindowVisible(window)&&!IsIconic(window),"return to desktop restores minimized widget and Dock without reenabling");
        Check(!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST),"desktop restoration never promotes a surface to topmost");
        Check(desktop_level::Above(window,host),"restored desktop surfaces sit above their host");
    }
    // With no normal sibling above the raised desktop, the common placement
    // path must use its own hidden normal sibling rather than HWND_TOP.
    SetWindowPos(host,HWND_TOP,0,0,0,0,flags);
    SetWindowPos(widget,host,0,0,0,0,flags);
    Check(desktop_level::RequestPlacement(widget,HWND_TOP,flags,host),"desktop placement finds a concrete normal sibling");
    HWND anchor=desktop_level::desktopPlacementAnchor.Get();
    Check(anchor&&IsWindow(anchor)&&!IsWindowVisible(anchor)&&!GetWindow(anchor,GW_OWNER)&&
          !(GetWindowLongPtrW(anchor,GWL_EXSTYLE)&WS_EX_TOPMOST),
          "placement anchor remains hidden unowned and non-topmost");
    Check(desktop_level::Above(anchor,widget)&&desktop_level::Above(widget,host),
          "concrete sibling places the widget above the raised desktop");
    Check(desktop_level::RequestPlacement(widget,HWND_TOP,flags,host)&&
          desktop_level::desktopPlacementAnchor.Get()==anchor,"desktop placements reuse the anchor without create destroy loops");
    // HWND_TOP is not a reliable way to raise a fixture on an inactive
    // desktop. Move this test's hidden anchor below the host to reproduce
    // the same stale ordering without depending on foreground permission.
    Check(SetWindowPos(anchor,host,0,0,0,0,flags)!=FALSE,
          "fixture moves the cached anchor below the desktop host");
    Check(desktop_level::Above(host,anchor),"fixture raises the desktop above the cached anchor");
    Check(desktop_level::RequestPlacement(widget,HWND_TOP,flags,host)&&
          desktop_level::Above(desktop_level::desktopPlacementAnchor.Get(),host)&&desktop_level::Above(widget,host),
          "a newly raised desktop replaces the stale placement anchor");
    SetWindowPos(app,HWND_TOP,0,0,0,0,flags);
    Check(desktop_level::RequestPlacement(widget,HWND_TOP,flags,host)&&!desktop_level::Above(widget,app),
          "desktop sibling fallback still honors an application ceiling");
    // Explorer can also hide a layered top-level window during the desktop
    // transition. Explicit component suspension must still remain hidden.
    ShowWindow(widget,SW_HIDE);Check(WantsDesktop(widget),"desktop transition hiding preserves its enabled intent");
    desktop_level::RequestAll();Pump();
    Check(IsWindowVisible(widget),"restack includes and restores a hidden resident root");
    WantHidden(widget);ShowWindow(widget,SW_HIDE);desktop_level::RequestAll();Pump();
    Check(!IsWindowVisible(widget)&&!WantsDesktop(widget),"explicit component suspension is never undone by desktop recovery");
    ShowWindow(widget,SW_SHOWNOACTIVATE);
    atDesktop=false;desktop_level::foregroundDesktop=nullptr;
    SetWindowPos(app,HWND_TOP,0,0,0,0,flags);
    for(HWND window:{widget,dock}){
        desktop_level::Place(window,false);desktop_level::Select(window);
        Check(!desktop_level::Above(window,app),"browser foreground and widget clicks preserve the application ceiling after restoration");
    }
    next.foreignForeground=true;next.fullscreen={{0,0,800,600}};Update(next);Pump();
    atDesktop=true;desktop_level::RequestAll();Pump();
    Check(!IsWindowVisible(widget)&&!IsWindowVisible(dock),"desktop recovery cannot bypass fullscreen suppression");
    atDesktop=false;Stop();contextReader={};desktop_level::foregroundDesktop=nullptr;
    desktop_level::desktopPlacementAnchor.Reset();
    Check(!desktop_level::desktopPlacementAnchor.Get(),"placement anchor cleanup clears its native handle");
    for(HWND window:{widget,dock,app,view,host})DestroyWindow(window);
}
void HideBeforeShowDesktopScenario(){
    using namespace window_layer;
    Context next;bool atDesktop=false;
    contextReader=[&]{return next;};desktopForeground=[&]{return atDesktop;};
    HWND shelf=Make(L"LumeNativeDesktopShowDesktopShelf",{30,30,230,200});
    HWND clock=Make(L"LumeNativeDesktopShowDesktopClock",{260,30,460,200});
    HWND island=Make(L"LumeShowDesktopAboveAppsIsland",{300,0,500,65},WS_EX_TOPMOST|WS_EX_TOOLWINDOW);
    HWND unrelated=Make(L"LumeNativeDesktopShowDesktopUnrelated",{550,30,650,150});
    Check(Register(shelf,Kind::Desktop)&&Register(clock,Kind::Desktop)&&Register(island,Kind::Island,nullptr,true)&&
        Register(unrelated,Kind::Desktop),"register early-hide widget fixtures");
    for(const auto window:{shelf,clock,island})KeepShowDesktopIntent(window);
    Start();
    for(const auto window:{shelf,clock,island,unrelated})ShowWindow(window,SW_HIDE);
    Check(!IsIconic(shelf)&&WantsShowDesktopRecovery(shelf)&&WantsShowDesktopRecovery(clock)&&WantsShowDesktopRecovery(island),
          "early Explorer hide preserves opted-in components before desktop focus and minimization");
    desktop_level::RequestAll();Pump();
    Check(!IsWindowVisible(shelf)&&!IsWindowVisible(clock)&&!IsWindowVisible(island),
          "early hides do not restore until verified desktop foreground");
    atDesktop=true;desktop_level::RequestAll();Pump();
    Check(IsWindowVisible(shelf)&&IsWindowVisible(clock)&&IsWindowVisible(island)&&!IsWindowVisible(unrelated),
          "Show Desktop restores both resident components and the island, but no unrelated stopped surface");
    Check(!(GetWindowLongPtrW(shelf,GWL_EXSTYLE)&WS_EX_TOPMOST)&&!(GetWindowLongPtrW(clock,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
        (GetWindowLongPtrW(island,GWL_EXSTYLE)&WS_EX_TOPMOST),"show-desktop recovery preserves the existing z-order policy");
    WantHidden(clock);ShowWindow(clock,SW_HIDE);
    next.allDisplays=true;Update(next);desktop_level::RequestAll();Pump();
    Check(!IsWindowVisible(shelf)&&!IsWindowVisible(island),"show-desktop recovery does not bypass fullscreen policy");
    next.allDisplays=false;Update(next);desktop_level::RequestAll();Pump();
    Check(!IsWindowVisible(clock)&&!WantsShowDesktopRecovery(clock),"explicitly suspended clock remains hidden");
    Stop();contextReader={};
    for(const auto window:{unrelated,island,clock,shelf})DestroyWindow(window);
}
void DesktopMenuScenario(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND app=Make(L"LumePolicyMenuBrowser",{0,0,800,560},0);
    HWND host=Make(L"LumePolicyMenuDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    HWND widget=Make(L"LumeNativeDesktopMenuWidget",{30,30,230,200});
    HWND menu=Make(L"LumePolicyOwnedMenu",{80,80,260,340},WS_EX_TOOLWINDOW,widget);
    HWND submenu=Make(L"LumePolicyOwnedSubmenu",{260,80,420,240},WS_EX_TOOLWINDOW,menu);
    HWND manager=Make(L"LumePolicyMenuManager",{200,200,700,500});
    ShowWindow(manager,SW_HIDE);
    Check(Register(widget,Kind::Desktop)&&Register(menu,Kind::Popup,widget)&&Register(submenu,Kind::Popup,menu),
          "register desktop menu family");
    desktop_level::foregroundDesktop=nullptr;
    SetWindowPos(host,HWND_TOPMOST,0,0,0,0,flags);SetWindowPos(host,HWND_NOTOPMOST,0,0,0,0,flags);
    desktop_level::Watcher::ForegroundChanged(host);desktop_level::Place(widget,true);
    Check(desktop_level::Above(host,app)&&desktop_level::Above(widget,host),
          "show-desktop fixture leaves application behind host and widget above it");
    for(HWND foreground:{widget,menu,submenu,menu}) {
        desktop_level::Watcher::ForegroundChanged(foreground);
        Check(desktop_level::DesktopForeground(host)&&desktop_level::IsDesktopInteractionForeground(foreground,host),
              "widget and nested menus retain desktop interaction across policy ticks");
        Check(desktop_level::ApplicationCeiling(host)!=app,
              "menu never selects the application covered by Explorer as its ceiling");
        desktop_level::Place(widget,false);Pump();
        Check(desktop_level::Above(widget,host)&&IsWindowVisible(widget)&&!IsIconic(widget),
              "opening a desktop menu never drops its component behind the host");
        Check(!(GetWindowLongPtrW(widget,GWL_EXSTYLE)&WS_EX_TOPMOST),
              "menu interaction does not make the desktop component topmost");
    }
    ShowWindow(manager,SW_SHOWNOACTIVATE);
    desktop_level::Watcher::ForegroundChanged(manager);desktop_level::Place(widget,false);
    Check(!desktop_level::DesktopForeground(host)&&!desktop_level::Above(widget,manager),
          "the same-process manager ends the desktop exemption and covers widgets");
    ShowWindow(manager,SW_HIDE);
    desktop_level::Watcher::ForegroundChanged(app);desktop_level::Place(widget,false);
    Check(!desktop_level::DesktopForeground(host)&&!desktop_level::Above(widget,app),
          "returning to an application restores its ceiling even below the raised host");
    desktop_level::Watcher::ForegroundChanged(menu);desktop_level::Place(widget,false);
    Check(!desktop_level::DesktopForeground(host)&&!desktop_level::Above(widget,app),
          "a menu cannot invent a desktop exemption after an application became foreground");
    desktop_level::foregroundDesktop=nullptr;desktop_level::desktopPlacementAnchor.Reset();
    for(HWND window:{submenu,menu,widget,manager,view,host,app})DestroyWindow(window);
}
struct ImmediateRestackFixture { unsigned messages=0; bool nested=false; };
HWND immediateForeground=nullptr;
HWND WINAPI ImmediateForeground(){return immediateForeground;}
LRESULT CALLBACK ImmediateRestackProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCCREATE)
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    if(message==desktop_level::Message()){
        auto* fixture=reinterpret_cast<ImmediateRestackFixture*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        ++fixture->messages;
        if(fixture->nested){fixture->nested=false;desktop_level::RequestAll(true);}
        desktop_level::Place(window,false);
        return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
HWND pretendPlacedWindow=nullptr,ignoredInsertAfter=nullptr;
unsigned ignoredPlacements=0;
BOOL WINAPI IgnoreFirstForeignPlacement(HWND window,HWND after,int x,int y,int w,int h,UINT flags){
    if(window==pretendPlacedWindow&&after==ignoredInsertAfter){++ignoredPlacements;return TRUE;}
    return SetWindowPos(window,after,x,y,w,h,flags);
}
void VerifiedDesktopPlacementScenario(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND lower=Make(L"LumePolicyLowerProgman",{0,0,800,600});
    HWND lowerView=Make(L"SHELLDLL_DefView",{0,0,1,1},0,lower,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(lower);
    HWND foregroundHost=Make(L"LumePolicyActualWorkerW",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,foregroundHost,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(foregroundHost);
    HWND shelf=Make(L"LumeNativeDesktopVerifiedShelf",{30,30,230,200});
    HWND app=Make(L"LumePolicyVerifiedApplication",{0,0,800,560});
    Check(Register(shelf,Kind::Desktop),"register verified placement shelf");
    KeepShowDesktopIntent(shelf);
    SetWindowPos(lower,HWND_BOTTOM,0,0,0,0,flags);
    SetWindowPos(foregroundHost,HWND_TOP,0,0,0,0,flags);
    SetWindowPos(app,HWND_TOP,0,0,0,0,flags);
    SetWindowPos(shelf,foregroundHost,0,0,0,0,flags);
    immediateForeground=foregroundHost;
    Check(desktop_level::ForegroundIconHost(immediateForeground,lower,true)==foregroundHost&&
        desktop_level::Above(foregroundHost,shelf)&&desktop_level::Above(shelf,lower),
        "the active icon-view host supersedes the wrong lower Progman");
    Check(desktop_level::detail::RepairCoveredShowDesktopWidgets(lower,ImmediateForeground)&&
        desktop_level::Above(app,shelf)&&desktop_level::Above(shelf,foregroundHost),
        "desktop repair uses the exact foreground host and preserves the application ceiling");
    SetWindowPos(shelf,foregroundHost,0,0,0,0,flags);
    pretendPlacedWindow=shelf;ignoredInsertAfter=app;ignoredPlacements=0;
    const desktop_level::VerifiedDesktopOrder verified{foregroundHost,ImmediateForeground,IgnoreFirstForeignPlacement};
    Check(desktop_level::MoveAboveVerifiedDesktop(shelf,app,flags,verified)&&ignoredPlacements==1&&
        desktop_level::Above(shelf,foregroundHost)&&desktop_level::Above(app,shelf)&&
        !(GetWindowLongPtrW(shelf,GWL_EXSTYLE)&WS_EX_TOPMOST),
        "a successful API no-op is caught and retried via an owned sibling below the application");
    SetPropW(shelf,lume::window_ids::DesktopShelfProp,reinterpret_cast<HANDLE>(1));
    desktop_level::verifiedInteractionDesktop=foregroundHost;
    Check(desktop_level::OrdinaryVerifiedDesktopHost(shelf,false,true,shelf,true)==foregroundHost&&
          !desktop_level::OrdinaryVerifiedDesktopHost(shelf,false,true,app,true),
          "selecting the shelf keeps the real desktop host, but unrelated app focus cannot use it");
    const auto ordinaryHost=desktop_level::OrdinaryVerifiedDesktopHost(shelf,false,false,immediateForeground,true);
    Check(ordinaryHost==foregroundHost&&!desktop_level::OrdinaryVerifiedDesktopHost(shelf,true,false,immediateForeground,true)&&
          desktop_level::OrdinaryVerifiedDesktopHost(shelf,false,true,immediateForeground,true)==foregroundHost,
          "ordinary restack and shelf selection reuse the verified host, unlike a show");
    const desktop_level::VerifiedDesktopOrder ordinary{ordinaryHost,ImmediateForeground,IgnoreFirstForeignPlacement};
    desktop_level::Place(shelf,false,false,true,&ordinary);
    immediateForeground=shelf;
    desktop_level::Place(shelf,false,true,true,&ordinary);
    Check(ignoredPlacements==1&&desktop_level::Above(shelf,foregroundHost)&&desktop_level::Above(app,shelf),
          "subsequent ordinary restack preserves correct order without repeating a native placement");
    SetWindowPos(shelf,foregroundHost,0,0,0,0,flags);
    immediateForeground=app;
    Check(!desktop_level::MoveAboveVerifiedDesktop(shelf,app,flags,verified)&&desktop_level::Above(foregroundHost,shelf)&&
        IsWindowVisible(shelf),"application focus vetoes retry without hiding the widget");
    immediateForeground=nullptr;
    desktop_level::passiveDesktopHost=foregroundHost;
    desktop_level::passiveDesktopUntil=GetTickCount64()+1000;
    Check(desktop_level::detail::RepairCoveredShowDesktopWidgets(lower,ImmediateForeground)&&desktop_level::Above(shelf,foregroundHost),
          "passive shelf interaction keeps desktop order while foreground is NULL");
    SetWindowPos(shelf,foregroundHost,0,0,0,0,flags);
    immediateForeground=app;
    Check(!desktop_level::detail::RepairCoveredShowDesktopWidgets(lower,ImmediateForeground)&&desktop_level::Above(foregroundHost,shelf),
          "a real foreign foreground vetoes a still-live passive latch");
    immediateForeground=nullptr;desktop_level::passiveDesktopHost=nullptr;desktop_level::passiveDesktopUntil=0;
    desktop_level::verifiedInteractionDesktop=nullptr;pretendPlacedWindow=ignoredInsertAfter=nullptr;
    desktop_level::desktopPlacementAnchor.Reset();
    for(const auto window:{app,shelf,view,foregroundHost,lowerView,lower})DestroyWindow(window);
}
unsigned refusedPlacementAttempts=0,forcedPlacementHides=0;
BOOL WINAPI RefuseWidgetPlacement(HWND window,HWND after,int x,int y,int w,int h,UINT flags){
    if(flags&SWP_HIDEWINDOW){++forcedPlacementHides;return SetWindowPos(window,after,x,y,w,h,flags);}
    ++refusedPlacementAttempts;SetLastError(ERROR_ACCESS_DENIED);return FALSE;
}
void PlacementFailureScenario(){
    using namespace desktop_level;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND host=Make(L"LumePolicyFailureHost",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    MarkFixtureDesktopHost(host);
    HWND widget=Make(L"LumeNativeDesktopFailureWidget",{40,40,260,220});
    HWND app=Make(L"LumePolicyFailureApp",{0,0,800,550},0);

    SetWindowPos(app,HWND_BOTTOM,0,0,0,0,flags);
    SetWindowPos(host,HWND_TOP,0,0,0,0,flags);
    SetWindowPos(widget,host,0,0,0,0,flags);
    foregroundDesktop=verifiedInteractionDesktop=host;immediateForeground=host;
    refusedPlacementAttempts=forcedPlacementHides=0;
    Check(!RequestPlacement(widget,app,flags,host,true,RefuseWidgetPlacement,ImmediateForeground)&&
          refusedPlacementAttempts==2&&forcedPlacementHides==0&&IsWindowVisible(widget),
          "failed verified desktop placement keeps widget visible for next retry");

    SetWindowPos(app,HWND_TOP,0,0,0,0,flags);
    foregroundDesktop=verifiedInteractionDesktop=nullptr;immediateForeground=app;
    refusedPlacementAttempts=forcedPlacementHides=0;
    Check(!RequestPlacement(widget,app,flags,host,true,RefuseWidgetPlacement,ImmediateForeground)&&
          refusedPlacementAttempts==2&&forcedPlacementHides==0&&IsWindowVisible(widget)&&Above(app,widget),
          "failed ordinary-app placement preserves only an already-covered widget");

    SetWindowPos(widget,HWND_TOP,0,0,0,0,flags);
    Check(Above(widget,app),"failure test starts with widget dangerously above ordinary foreground");
    refusedPlacementAttempts=forcedPlacementHides=0;
    Check(!RequestPlacement(widget,app,flags,host,true,RefuseWidgetPlacement,ImmediateForeground)&&
          refusedPlacementAttempts==2&&forcedPlacementHides==1&&!IsWindowVisible(widget),
          "failed placement still hides a widget above an ordinary foreground app");
    immediateForeground=nullptr;foregroundDesktop=verifiedInteractionDesktop=nullptr;
    for(HWND w:{app,widget,view,host})DestroyWindow(w);
}
void BatchDesktopRepairScenario(){
    using namespace desktop_level;
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND host=Make(L"LumePolicyBatchHost",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    MarkFixtureDesktopHost(host);
    HWND app=Make(L"LumePolicyBatchApplication",{0,0,800,560},0);
    HWND first=Make(L"LumeNativeDesktopBatchOne",{30,30,230,200});
    HWND second=Make(L"LumeNativeDesktopBatchTwo",{260,30,460,200});
    HWND shelf=Make(L"LumeNativeDesktopBatchShelf",{40,240,460,440});
    HWND icons=Make(lume::window_ids::DockIconsClass,{200,520,600,570});
    HWND bar=Make(lume::window_ids::DockBarClass,{200,540,600,580});
    HWND companion=Make(L"LumePolicyBatchDisplay",{30,30,230,200});
    SetPropW(shelf,lume::window_ids::DesktopShelfProp,reinterpret_cast<HANDLE>(1));
    SetPropW(companion,lume::window_ids::DesktopCompanionOwnerProp,first);
    for(HWND w:{first,second,shelf,icons,bar}){
        Check(Register(w,Kind::Desktop),"register all-covered batch root");
        if(w!=icons&&w!=bar)KeepShowDesktopIntent(w);
    }
    Check(Register(companion,Kind::Desktop,first),"register visible same-thread display companion");
    const std::vector<HWND> covered{first,second,shelf};
    const std::vector<HWND> all{first,second,shelf,icons,bar,companion};
    SetWindowPos(app,HWND_TOPMOST,0,0,0,0,flags);
    SetWindowPos(app,HWND_NOTOPMOST,0,0,0,0,flags);
    foregroundDesktop=verifiedInteractionDesktop=host;immediateForeground=host;
    // Replay the measured real Shell transition: the old foreground
    // notification is still outstanding; live WorkerW is already foreground.
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    foregroundDesktop=verifiedInteractionDesktop=nullptr;immediateForeground=app;
    const HWND parent=GetAncestor(host,GA_PARENT);
    Check(!detail::VerifiedReorderHost(nullptr,parent,EVENT_OBJECT_REORDER,OBJID_WINDOW,CHILDID_SELF,
        immediateForeground,true)&&!detail::TryBatchForActualDesktop(host,ImmediateForeground)&&Above(host,first),
        "old live ordinary foreground cannot bootstrap uncached desktop placement");
    immediateForeground=host;
    Check(detail::VerifiedReorderHost(nullptr,parent,EVENT_OBJECT_REORDER,OBJID_WINDOW,CHILDID_SELF,
        immediateForeground,true)==host&&
        !detail::VerifiedReorderHost(nullptr,app,EVENT_OBJECT_REORDER,OBJID_WINDOW,CHILDID_SELF,immediateForeground,true),
        "exact actual desktop-parent reorder authenticates host before delayed foreground notification");
    Check(detail::TryBatchForActualDesktop(host,ImmediateForeground)&&Above(app,icons)&&Above(icons,bar)&&
        Above(bar,shelf)&&Above(shelf,first)&&Above(first,companion)&&Above(companion,host)&&Above(second,host),
        "ordinary queued entry atomically repairs all covered roots without cached foreground proof");
    Check(!detail::TryBatchForActualDesktop(host,ImmediateForeground),
        "already-ordered families require no further batch");
    foregroundDesktop=verifiedInteractionDesktop=host;
    LARGE_INTEGER frequency{},begin{},end{};QueryPerformanceFrequency(&frequency);
    double maximumBatchMs=0;
    for(unsigned cycle=0;cycle<8;++cycle){
        for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
        Check(Above(app,host)&&Above(host,first)&&Above(host,bar),
            "all visible resident families are behind real desktop, below application ceiling");
        QueryPerformanceCounter(&begin);
        const bool restored=detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true);
        QueryPerformanceCounter(&end);
        if(frequency.QuadPart>0)maximumBatchMs=(std::max)(maximumBatchMs,
            1000.0*static_cast<double>(end.QuadPart-begin.QuadPart)/static_cast<double>(frequency.QuadPart));
        Check(restored,"single verified native deferred batch restores all covered widget and Dock roots");
        for(HWND w:all)Check(IsWindowVisible(w)&&Above(w,host)&&Above(app,w)&&
            !(GetWindowLongPtrW(w,GWL_EXSTYLE)&WS_EX_TOPMOST),
            "batch keeps every family visible, normal-band and below ordinary app ceiling");
        Check(Above(icons,bar)&&GetWindow(icons,GW_HWNDNEXT)==bar&&Above(bar,shelf)&&
            Above(shelf,first)&&Above(shelf,second)&&GetWindow(first,GW_HWNDNEXT)==companion,
            "batch preserves contiguous Dock pair, resident bands and owner/display order");
    }
    std::printf("private desktop eight verified batch cycles: max %.3f ms (not compositor latency)\n",maximumBatchMs);
    // Real Windows desktops may have hundreds of hidden top-level HWNDs.
    // Exercise the ranked sibling snapshot with actual HWNDs (private desktop
    // only), keeping the original strict app ceiling and family assertions.
    std::vector<HWND> inert;
    for(unsigned i=0;i<240;++i){
        const HWND item=Make(L"LumePolicyInertHidden",{0,0,1,1},WS_EX_TOOLWINDOW,nullptr,WS_POPUP);
        if(item){SetWindowPos(item,host,0,0,0,0,flags);inert.push_back(item);}
    }
    Check(inert.size()==240,"create high-window-count isolated rank fixture");
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    const detail::ZOrderSnapshot crowded(host);
    Check(crowded.order.size()>=inert.size()+all.size()&&crowded.Above(app,host)&&
        crowded.Above(host,first)&&!crowded.Above(first,host),
        "rank snapshot detects actual covered registered roots on a crowded private desktop");
    Check(detail::TryBatchForActualDesktop(host,ImmediateForeground)&&Above(app,icons)&&
        Above(icons,bar)&&Above(bar,shelf)&&Above(first,companion)&&Above(companion,host),
        "crowded actual desktop batch keeps exact ceiling and clears covered roots");
    for(HWND item:inert)DestroyWindow(item);
    // The Dock watcher may win the foreground-event race and settle its
    // two HWNDs before the shared widget watcher sees the remaining cover.
    // Keep that already-correct higher band in place, then batch below it.
    for(HWND w:{first,second,shelf,companion})SetWindowPos(w,host,0,0,0,0,flags);
    const HWND dockPrev=GetWindow(icons,GW_HWNDPREV);
    Check(Above(icons,host)&&Above(bar,host)&&Above(host,first),"partial recovery starts below an already correct Dock pair");
    Check(detail::BatchCoveredDesktop(host,ImmediateForeground,covered,false)&&
        GetWindow(icons,GW_HWNDPREV)==dockPrev&&GetWindow(icons,GW_HWNDNEXT)==bar&&Above(bar,shelf)&&
        Above(shelf,first)&&Above(shelf,second)&&Above(app,icons)&&Above(first,host),
        "batch restores covered widgets below the already-correct Dock and ordinary app ceiling");
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    immediateForeground=app;
    Check(!detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true)&&Above(host,first),
        "ordinary live foreground forbids a batch even with stale desktop intent");
    const DesktopBatchPlacement placement{host,ImmediateForeground,all};
    activeDesktopBatch=&placement;
    WINDOWPOS denied{first,app,0,0,0,0,flags};
    Changing(reinterpret_cast<LPARAM>(&denied));
    Check((denied.flags&SWP_NOZORDER)!=0,"batch window callback rechecks changed foreground before moving");
    immediateForeground=host;
    WINDOWPOS allowed{first,app,0,0,0,0,flags};
    Changing(reinterpret_cast<LPARAM>(&allowed));
    Check((allowed.flags&SWP_NOZORDER)==0,"only current verified batch member permits z-order");
    activeDesktopBatch=nullptr;
    HWND menu=Make(L"LumePolicyBatchMenu",{40,40,260,260},WS_EX_TOOLWINDOW,first);
    Check(Register(menu,Kind::Popup,first),"register independent active popup beside batch");
    Check(!detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true),
        "visible popup takes conservative menu/family placement path, not group restack");
    DestroyWindow(menu);
    HWND topCompanion=Make(L"LumePolicyTopmostBatchCompanion",{30,30,230,200},WS_EX_TOOLWINDOW|WS_EX_TOPMOST);
    SetPropW(topCompanion,lume::window_ids::DesktopCompanionOwnerProp,first);
    Check(!detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true),
        "topmost associated companion vetoes normal-band deferred transaction");
    DestroyWindow(topCompanion);
    HWND topPopup=Make(L"LumePolicyTopmostBatchPopup",{40,40,260,260},WS_EX_TOOLWINDOW|WS_EX_TOPMOST,first);
    Check(!detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true),
        "topmost owned popup vetoes whole desktop family batch");
    DestroyWindow(topPopup);
    // Real taskbar hover gallery signature: only this exact registered,
    // same-thread normal owned popup is part of the Dock batch. The existing
    // unrelated/menu/topmost vetoes above must remain unchanged.
    constexpr DWORD previewEx=WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE;
    HWND hoverPreview=Make(L"LumeNativeDockPreview",{200,350,600,510},previewEx,icons);
    Check(Register(hoverPreview,Kind::Popup,icons)&&detail::VerifiedDockPreview(hoverPreview,icons),
        "exact passive owned Dock hover gallery has verified signature");
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    SetWindowPos(hoverPreview,host,0,0,0,0,flags);
    Check(Above(host,hoverPreview)&&Above(host,icons),"host covers real owned gallery and its owner");
    Check(detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true)&&
        Above(app,hoverPreview)&&Above(hoverPreview,icons)&&detail::NextVisibleSibling(hoverPreview)==icons&&
        GetWindow(hoverPreview,GW_OWNER)==icons&&Above(icons,bar)&&Above(bar,shelf)&&Above(first,host),
        "batch restores real passive preview immediately above its owner under application ceiling");
    // Dock and one widget already recovered by earlier queued messages:
    // preserve the Dock preview family and batch the remaining widget roots
    // without rejecting the already-correct opted-in peer.
    for(HWND w:{first,shelf,companion})SetWindowPos(w,host,0,0,0,0,flags);
    Check(Above(second,host)&&Above(host,first),"mix of previously recovered and covered widget roots");
    const HWND previewPrev=GetWindow(hoverPreview,GW_HWNDPREV);
    Check(detail::BatchCoveredDesktop(host,ImmediateForeground,{first,shelf},false)&&
        GetWindow(hoverPreview,GW_HWNDPREV)==previewPrev&&detail::NextVisibleSibling(hoverPreview)==icons&&
        Above(app,hoverPreview)&&Above(bar,shelf)&&Above(shelf,second)&&Above(shelf,first)&&
        Above(first,companion)&&Above(companion,host)&&Above(second,host),
        "mixed resident widget batch respects already-correct Dock hover family and ordinary app ceiling");
    HWND fakeHover=Make(L"LumeNativeDockPreview",{200,350,600,510},previewEx,first);
    Check(Register(fakeHover,Kind::Popup,first)&&!detail::VerifiedDockPreview(fakeHover,icons),
        "same class with wrong owner is never a verified Dock hover gallery");
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    SetWindowPos(hoverPreview,host,0,0,0,0,flags);
    Check(!detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true),
        "wrong-owner lookalike remains an arbitrary owned popup veto");
    DestroyWindow(fakeHover);
    SetWindowPos(hoverPreview,HWND_TOPMOST,0,0,0,0,flags);
    Check(!detail::VerifiedDockPreview(hoverPreview,icons)&&
        !detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true),
        "topmost exact class is not eligible for a normal-band batch");
    DestroyWindow(hoverPreview);
    // Unrelated overlay remains topmost and does not block a safe normal-band batch.
    HWND overlay=Make(L"LumePolicyBatchForeignOverlay",{10,10,100,80},WS_EX_TOOLWINDOW|WS_EX_TOPMOST);
    for(HWND w:all)SetWindowPos(w,host,0,0,0,0,flags);
    Check(detail::BatchCoveredDesktop(host,ImmediateForeground,covered,true)&&
        (GetWindowLongPtrW(overlay,GWL_EXSTYLE)&WS_EX_TOPMOST)&&Above(overlay,icons),
        "unrelated topmost overlay stays untouched above restored desktop batch");
    DestroyWindow(overlay);
    // Production hover gallery is normally destroyed with its own Dock
    // icon owner (never reparent the owner's family).
    HWND ownerLifetimePreview=Make(L"LumeNativeDockPreview",{200,350,600,510},previewEx,icons);
    Check(Register(ownerLifetimePreview,Kind::Popup,icons),"register owner-lifetime preview");
    DestroyWindow(icons);
    Check(!IsWindow(ownerLifetimePreview),"native owned preview lifetime follows only its actual Dock owner");
    immediateForeground=nullptr;foregroundDesktop=verifiedInteractionDesktop=nullptr;
    desktopPlacementAnchor.Reset();
    for(HWND w:{companion,bar,shelf,second,first,app,view,host})DestroyWindow(w);
}
void DialogAndMenuTransitionScenario(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    const HWND host=Make(L"LumePolicyDialogDesktop",{0,0,800,600});
    const HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    const HWND first=Make(L"LumeNativeDesktopDialogWidget",{30,30,230,200});
    const HWND second=Make(L"LumeNativeDesktopDialogPeer",{260,30,460,200});
    const HWND app=Make(lume::window_ids::ManagerClass,{0,0,800,560},0);
    const HWND dialog=Make(L"LumePolicyNativeFileChooser",{100,100,700,500},0,first,
                           WS_POPUP|WS_CAPTION|WS_VISIBLE);
    const HWND dialogView=Make(L"SHELLDLL_DefView",{0,0,1,1},0,dialog,WS_CHILD|WS_VISIBLE);
    for(HWND widget:{first,second}){
        Check(Register(widget,Kind::Desktop),"register dialog/menu transition widget");
        KeepShowDesktopIntent(widget);
    }
    Check(!desktop_level::HostsDesktopIcons(dialog)&&desktop_level::Host()==host,
          "same-process file dialog with icon view cannot become desktop host");
    Check(!desktop_level::OwnDesktopInteraction(dialog),
          "arbitrary modal dialog does not inherit desktop exemption from its owner");
    verifiedDesktopInteraction=[&](HWND active){
        return desktop_level::IsDesktopInteractionForeground(active,host);
    };
    Context next;contextReader=[&]{return next;};Start();
    const HWND initialForeground=GetForegroundWindow();
    for(unsigned cycle=0;cycle<12;++cycle){
        // Model a true desktop raise while ordinary windows remain on the
        // desktop's z-order, as Explorer does during repeated Win+D.
        ShowWindow(dialog,SW_HIDE);ShowWindow(app,SW_HIDE);
        SetWindowPos(host,HWND_TOPMOST,0,0,0,0,flags);
        SetWindowPos(host,HWND_NOTOPMOST,0,0,0,0,flags);
        desktop_level::Watcher::ForegroundChanged(host,host);
        desktop_level::verifiedInteractionDesktop=host;
        Check(desktop_level::OrdinaryVerifiedDesktopHost(first,false,true,host,true)==host&&
              desktop_level::KeepVerifiedDesktopMenuFocus(first,first)&&
              !desktop_level::KeepVerifiedDesktopMenuFocus(first,app),
              "ordinary widget selection and same-thread menu use verified desktop order; ordinary apps do not");
        for(HWND widget:{first,second})desktop_level::Place(widget,false);
        for(HWND widget:{first,second})
            Check(IsWindowVisible(widget)&&desktop_level::Above(widget,host)&&
                !(GetWindowLongPtrW(widget,GWL_EXSTYLE)&WS_EX_TOPMOST),
                "show desktop keeps resident widgets visible above the host in normal band");

        const HWND menu=Make(L"LumePolicyNativeWidgetMenu",{60,60,260,260},WS_EX_TOOLWINDOW,first);
        const HWND child=Make(L"LumePolicyNativeWidgetSubmenu",{260,60,420,260},WS_EX_TOOLWINDOW,menu);
        Check(Register(menu,Kind::Popup,first)&&Register(child,Kind::Popup,menu),"register actual nested popup HWNDs");
        for(HWND active:{menu,child,menu}){
            desktop_level::Watcher::ForegroundChanged(active,active);
            desktop_level::verifiedInteractionDesktop=host;
            next=CaptureForeground(active,QUNS_RUNNING_D3D_FULL_SCREEN);
            Refresh();
            Check(!next.exclusive&&!next.allDisplays&&next.fullscreen.empty(),
                  "verified desktop menu cannot inherit stale game notification state");
            for(HWND widget:{first,second}){
                SetWindowPos(widget,host,0,0,0,0,flags);
            }
            immediateForeground=active;
            Check(desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground),
                  "late desktop raise during genuine menu interaction is repaired");
            for(HWND widget:{first,second})
                Check(IsWindowVisible(widget)&&desktop_level::Above(widget,host)&&!Suppressed(widget),
                      "opening nested menu retains both widgets above desktop");
        }
        DestroyWindow(child);DestroyWindow(menu);
        // Live reproduction: Win+D -> active widget/menu -> NULL foreground;
        // all still-visible roots move below WorkerW for seconds, without
        // suppression/minimize. An expired short lease must not discard the
        // verified desktop interaction and reclassify it as an application.
        desktop_level::passiveDesktopHost=host;desktop_level::passiveDesktopUntil=0;
        immediateForeground=nullptr;
        next=CaptureForeground(nullptr,QUNS_BUSY);Refresh();
        Check(!next.exclusive&&!next.allDisplays&&desktop_level::PassiveDesktopHost(nullptr,true)==host,
              "proven desktop interaction survives NULL beyond short menu lease");
        for(HWND widget:{first,second})SetWindowPos(widget,host,0,0,0,0,flags);
        desktop_level::Watcher::ForegroundChanged(app,nullptr); // stale queued event, actual NULL
        Check(desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground)&&
              desktop_level::Above(first,host)&&desktop_level::Above(second,host),
              "NULL desktop interaction repairs both covered widgets despite stale foreground delivery");
        Check(IsWindowVisible(first)&&IsWindowVisible(second)&&!Suppressed(first)&&!Suppressed(second),
              "visible desktop roots remain unsuppressed in normal QUNS state");
        Check(CaptureForeground(nullptr,QUNS_RUNNING_D3D_FULL_SCREEN).allDisplays,
              "NULL provenance does not override actual exclusive notification protection");
        desktop_level::Watcher::ForegroundChanged(host,host);
        for(HWND widget:{first,second})desktop_level::Place(widget,false);
        Check(IsWindowVisible(first)&&IsWindowVisible(second)&&desktop_level::Above(first,host)&&
              desktop_level::Above(second,host),"dismiss nested menus without hiding either component");

        // Settings and a same-process common file chooser are real normal
        // top-level windows, not the widget family, even when owned by it.
        ShowWindow(app,SW_SHOWNOACTIVATE);ShowWindow(dialog,SW_SHOWNOACTIVATE);
        SetWindowPos(app,HWND_TOP,0,0,0,0,flags);SetWindowPos(dialog,HWND_TOP,0,0,0,0,flags);
        const auto delivered=desktop_level::detail::CurrentForegroundEvent(host,dialog);
        Check(delivered==dialog,"late desktop event cannot override live file dialog foreground");
        desktop_level::Watcher::ForegroundChanged(delivered,dialog);
        for(HWND widget:{first,second})desktop_level::Place(widget,false);
        Check(!desktop_level::DesktopForeground(host)&&desktop_level::Host()==host&&
              desktop_level::PassiveDesktopHost(nullptr,true)==nullptr&&
              desktop_level::Above(app,first)&&desktop_level::Above(app,second)&&
              desktop_level::Above(dialog,first)&&desktop_level::Above(dialog,second),
              "both settings and file chooser cover all resident widgets");
        Check(GetForegroundWindow()==initialForeground,"isolated layer changes do not activate any widget");
    }
    // Preserve the existing fullscreen protection and restore policy.
    next={};next.allDisplays=true;Refresh();
    Check(!IsWindowVisible(first)&&!IsWindowVisible(second),"real fullscreen protection still hides widgets");
    next={};Refresh();
    Check(IsWindowVisible(first)&&IsWindowVisible(second),"fullscreen exit restores both wanted widgets");
    Stop();contextReader={};verifiedDesktopInteraction={};
    immediateForeground=nullptr;desktop_level::foregroundDesktop=nullptr;
    desktop_level::verifiedInteractionDesktop=nullptr;desktop_level::passiveDesktopHost=nullptr;desktop_level::passiveDesktopUntil=0;
    desktop_level::desktopPlacementAnchor.Reset();
    for(HWND w:{dialogView,dialog,app,second,first,view,host})DestroyWindow(w);
}
void LateDesktopRaiseScenario(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND host=Make(L"LumePolicyLateRaisedDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    HWND shelf=Make(L"LumeNativeDesktopLateRaiseShelf",{30,30,230,200});
    HWND clock=Make(L"LumeNativeDesktopLateRaiseClock",{260,30,460,200});
    HWND island=Make(L"LumeNativeDesktopLateRaiseIsland",{300,0,500,65});
    HWND unrelated=Make(L"LumeNativeDesktopLateRaiseUnrelated",{550,30,650,150});
    HWND app=Make(L"LumePolicyLateRaiseApp",{0,0,800,560});
    HWND overlay=Make(L"LumeLateRaiseAboveAppsIsland",{500,0,700,65},WS_EX_TOPMOST|WS_EX_TOOLWINDOW);
    for(const auto window:{shelf,clock,island,unrelated})Check(Register(window,Kind::Desktop),"register visible desk reorder fixture");
    Check(Register(overlay,Kind::Island,nullptr,true),"register island that stays above apps");
    for(const auto window:{shelf,clock,island,overlay})KeepShowDesktopIntent(window);
    SetPropW(shelf,lume::window_ids::DesktopShelfProp,reinterpret_cast<HANDLE>(1));
    SetWindowPos(app,HWND_BOTTOM,0,0,0,0,flags);
    desktop_level::foregroundDesktop=host;
    SetWindowPos(unrelated,host,0,0,0,0,flags);
    for(const auto window:{shelf,clock,island})SetWindowPos(window,host,0,0,0,0,flags);
    Check(desktop_level::detail::DesktopHostReorder(host,GetAncestor(host,GA_PARENT),EVENT_OBJECT_REORDER,OBJID_CLIENT,CHILDID_SELF)&&
        !desktop_level::detail::DesktopHostReorder(host,app,EVENT_OBJECT_REORDER,OBJID_WINDOW,CHILDID_SELF),
        "desktop parent client reorder is accepted, unrelated applications are not");
    immediateForeground=app;
    Check(!desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground)&&desktop_level::Above(host,shelf),
          "application foreground cannot trigger fast desktop repair");
    immediateForeground=host;
    for(int cycle=0;cycle<2;++cycle){
        // Reproduce Explorer putting WorkerW above already-visible widgets,
        // after initial Win+D was handled. No hide/minimize or pumped messages.
        for(const auto window:{shelf,clock,island}){
            SetWindowPos(window,host,0,0,0,0,flags);
            Check(IsWindowVisible(window)&&!IsIconic(window)&&desktop_level::Above(host,window),
                  "late shell reorder covers a visible widget");
        }
        Check(desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground)&&
            desktop_level::Above(shelf,host)&&desktop_level::Above(clock,host)&&desktop_level::Above(island,host)&&
            desktop_level::Above(shelf,clock)&&desktop_level::Above(shelf,island),
            "same-turn repair puts the three widget roots into their normal desktop bands");
        Check(desktop_level::Above(host,unrelated)&&(GetWindowLongPtrW(overlay,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
            !desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground),
            "nonopted surfaces and overlay remain unchanged; already ordered desktop needs no work");
    }
    SetPropW(clock,lume::window_ids::LayerSuppressedProp,reinterpret_cast<HANDLE>(1));
    SetWindowPos(clock,host,0,0,0,0,flags);
    Check(!desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground)&&desktop_level::Above(host,clock),
          "late order repair never raises a fullscreen-suppressed widget");
    immediateForeground=nullptr;desktop_level::foregroundDesktop=nullptr;desktop_level::desktopPlacementAnchor.Reset();
    for(const auto window:{overlay,app,unrelated,island,clock,shelf,view,host})DestroyWindow(window);
}
void ImmediateRestackScenario(){
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND host=Make(L"LumePolicyImmediateDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=ImmediateRestackProc;
    type.lpszClassName=L"LumeNativeDesktopImmediateFixture";RegisterClassW(&type);
    ImmediateRestackFixture fixture;
    HWND widget=CreateWindowExW(WS_EX_TOOLWINDOW,type.lpszClassName,L"Immediate restack",WS_POPUP|WS_VISIBLE,
        30,30,200,160,nullptr,nullptr,type.hInstance,&fixture);
    window_layer::Register(widget,window_layer::Kind::Desktop);
    // The isolated desktop must never steal the user's input foreground. Feed
    // its known host through the internal delivery seam; production always
    // supplies GetForegroundWindow and rechecks it before each direct send.
    SetWindowPos(widget,host,0,0,0,0,flags);
    Check(desktop_level::Above(host,widget),"desktop initially covers its resident fixture");
    immediateForeground=nullptr;
    desktop_level::detail::RequestAllImpl(true,ImmediateForeground);
    Check(fixture.messages==0,"an absent real desktop foreground retains queued delivery");
    Pump();
    fixture.messages=0;
    SetWindowPos(widget,host,0,0,0,0,flags);
    immediateForeground=host;
    desktop_level::detail::RequestAllImpl(true,ImmediateForeground);
    Check(fixture.messages>0&&desktop_level::Above(widget,host),
          "validated desktop restack repairs its own widgets before the posted message queue runs");
    fixture.messages=0;fixture.nested=true;
    desktop_level::detail::RequestAllImpl(true,ImmediateForeground);
    Check(fixture.messages==1,"nested desktop restacks are queued instead of recursively sent");
    Pump();immediateForeground=nullptr;
    desktop_level::foregroundDesktop=nullptr;desktop_level::desktopPlacementAnchor.Reset();
    DestroyWindow(widget);DestroyWindow(view);DestroyWindow(host);
}
void SameDesktopFocusReturnScenario(){
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    HWND host=Make(L"LumePolicyClickDesktop",{0,0,800,600});
    HWND view=Make(L"SHELLDLL_DefView",{0,0,1,1},0,host,WS_CHILD|WS_VISIBLE);
    desktop_level::MarkFixtureDesktopHost(host);
    const HWND widget=Make(L"LumeNativeDesktopClickFixture",{30,30,230,200});
    const HWND app=Make(lume::window_ids::ManagerClass,{0,0,800,560},0);
    Check(window_layer::Register(widget,window_layer::Kind::Desktop),"register same-host click fixture");
    window_layer::KeepShowDesktopIntent(widget);
    Check(desktop_level::detail::SameVerifiedDesktopFocus(host,host,widget,host)&&
          desktop_level::detail::SameVerifiedDesktopFocus(host,host,host,widget)&&
          !desktop_level::detail::SameVerifiedDesktopFocus(host,host,app,host)&&
          !desktop_level::detail::SameVerifiedDesktopFocus(host,host,widget,app),
          "click return within verified desktop is distinguished from a real application transition");
    window_layer::Context before{},after{};
    before.foreground=widget;after.foreground=host;
    Check(!desktop_level::detail::ShouldBroadcastDesktopFocus(true,before,after,false,false)&&
          desktop_level::detail::ShouldBroadcastDesktopFocus(false,before,after,false,false),
          "settled same desktop click skips the broadcast; genuine desktop return does not");
    after.exclusive=true;
    Check(!desktop_level::detail::DesktopReturnPolicyUnchanged(before,after,false,false),"exclusive policy transition still demands normal reconciliation");
    SetWindowPos(widget,host,0,0,0,0,flags);
    immediateForeground=host;
    Check(desktop_level::Above(host,widget)&&desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground)&&
          desktop_level::Above(widget,host),"actual Explorer raise still repairs the specifically covered widget");
    immediateForeground=app;
    Check(!desktop_level::detail::RepairCoveredShowDesktopWidgets(host,ImmediateForeground),"ordinary app foreground vetoes desktop repair");
    immediateForeground=nullptr;
    DestroyWindow(widget);DestroyWindow(app);DestroyWindow(view);DestroyWindow(host);
    desktop_level::foregroundDesktop=desktop_level::verifiedInteractionDesktop=nullptr;
}
}
int main(){
    wchar_t name[80]{};swprintf_s(name,L"LumeLayerPolicy-%lu",GetCurrentProcessId());
    HDESK desktop=CreateDesktopW(name,nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desktop)return 2;
    std::thread test([&]{if(!SetThreadDesktop(desktop)){++failures;return;}BalancedGames();ManagerScreenshotScenario();FullscreenProtectionDisabled();PopupContentOcclusion();DesktopPeekScenario();BlockedMaterialRestackScenario();ShellTransitionScenario();MaximizedWorkAreaTransitionScenario();FullscreenInputReleaseScenario();Scenario();DesktopRestoreScenario();HideBeforeShowDesktopScenario();DesktopMenuScenario();VerifiedDesktopPlacementScenario();PlacementFailureScenario();BatchDesktopRepairScenario();DialogAndMenuTransitionScenario();LateDesktopRaiseScenario();ImmediateRestackScenario();SameDesktopFocusReturnScenario();});test.join();CloseDesktop(desktop);
    if(!failures)std::puts("PASS isolated display policy: fullscreen, multimonitor, families, late callbacks and application ceilings");
    return failures?1:0;
}
