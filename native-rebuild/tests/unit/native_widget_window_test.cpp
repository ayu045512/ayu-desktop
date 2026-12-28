#include "platform/windows/widget_ui/native_widget_window.h"
#include "platform/windows/widget_ui/hover_card_motion.h"
#include "platform/windows/widget_ui/LumeWidgetMenu.h"
#include "platform/windows/edition.h"
#include <objbase.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <set>
#include <vector>
#include <thread>
#include "widget_presentation_capture.h"
#include "platform/windows/widget_ui/widget_snap_protocol.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "widget_snap_message_probe.h"
#include "material_release_wait.h"
using namespace lume::platform::windows;
void Expect(bool ok,const char* text){if(!ok){std::cerr<<text<<'\n';std::exit(1);}}
namespace {
WNDPROC originalProcedure=nullptr;
unsigned dragCount=0;
LPARAM dragPoint=0;
LRESULT CALLBACK ObserveDrag(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCLBUTTONDOWN&&w==HTCAPTION){++dragCount;dragPoint=l;return 0;}
    return CallWindowProcW(originalProcedure,window,message,w,l);
}
void PumpSnapMessages(){
    MSG message{};
    while(PeekMessageW(&message,nullptr,widget_snap::Message,widget_snap::Message+16,PM_REMOVE))
        DispatchMessageW(&message);
}
struct CursorRestore {
    POINT saved{};
    CursorRestore(){Expect(GetCursorPos(&saved)!=FALSE,"save cursor for isolated drag regression");}
    ~CursorRestore(){SetCursorPos(saved.x,saved.y);}
};
// Own only the button press injected into this test's verified topmost window.
// A timer-queue callback can release it even while the UI thread is modal.
struct OwnedDragInput {
    explicit OwnedDragInput(HWND owner):window(owner){}
    ~OwnedDragInput(){Restore();}
    bool Press(POINT point){
        for(const int button:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2})
            if(GetAsyncKeyState(button)&0x8000)return false;
        DWORD process=0;
        GetWindowThreadProcessId(window,&process);
        if(process!=GetCurrentProcessId()||
           !SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE))return false;
        SetForegroundWindow(window);
        if(!SetCursorPos(point.x,point.y)||WindowFromPoint(point)!=window)return false;
        if(!CreateTimerQueueTimer(&watchdog,nullptr,Timeout,this,5000,0,WT_EXECUTEONLYONCE))return false;
        std::lock_guard<std::mutex> lock(buttonMutex);
        POINT actual{};
        if(timedOut||!GetCursorPos(&actual)||actual.x!=point.x||actual.y!=point.y||
           WindowFromPoint(actual)!=window||(GetAsyncKeyState(VK_LBUTTON)&0x8000))return false;
        INPUT input{};input.type=INPUT_MOUSE;input.mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
        held=SendInput(1,&input,sizeof(input))==1;
        return held;
    }
    bool Release(){
        std::lock_guard<std::mutex> lock(buttonMutex);
        if(!held)return true;
        INPUT input{};input.type=INPUT_MOUSE;input.mi.dwFlags=MOUSEEVENTF_LEFTUP;
        if(SendInput(1,&input,sizeof(input))!=1){failed=true;return false;}
        held=false;return true;
    }
    void Cancel(){
        Release();
        PostMessageW(window,WM_CANCELMODE,0,0);
        PostMessageW(window,WM_LBUTTONUP,0,0);
    }
    void Restore(){
        if(restored)return;
        if(watchdog){DeleteTimerQueueTimer(nullptr,watchdog,INVALID_HANDLE_VALUE);watchdog=nullptr;}
        Release();
        if(GetCapture()==window)ReleaseCapture();
        if(IsWindow(foreground)&&GetForegroundWindow()==window)SetForegroundWindow(foreground);
        restored=true;
    }
    static VOID CALLBACK Timeout(PVOID context,BOOLEAN){
        auto& input=*static_cast<OwnedDragInput*>(context);
        input.timedOut=true;input.Cancel();
    }
    HWND window=nullptr,foreground=GetForegroundWindow();
    HANDLE watchdog=nullptr;
    std::mutex buttonMutex;
    std::atomic<bool> timedOut=false,failed=false;
    bool held=false,restored=false;
};
unsigned systemMoveMessages=0,systemMoveEntries=0,systemMoveExits=0,systemCaptureChanges=0;
POINT systemMoveStart{};
RECT systemMoveOrigin{};
bool systemMoveOriginValid=false;
bool systemMoveHorizontal=true,systemMoveGeometryValid=true;
bool systemMoveTracing=false;
unsigned systemMoveTick=0,systemMoveLastTraceTick=~0u;
struct SystemMoveTrace {
    UINT message=0;unsigned sequence=0,tick=0,dpi=0;
    POINT cursor{},physical{};
    RECT actual{},before{},after{};
    HWND capture=nullptr,nextCapture=nullptr;
};
std::vector<SystemMoveTrace> systemMoveTrace;
WNDPROC systemMoveProcedure=nullptr;
LRESULT CALLBACK ObserveSystemMove(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_ENTERSIZEMOVE){
        ++systemMoveEntries;
        systemMoveOriginValid=GetCursorPos(&systemMoveStart)&&GetWindowRect(window,&systemMoveOrigin);
    }
    if(message==WM_MOVING)++systemMoveMessages;
    if(message==WM_EXITSIZEMOVE)++systemMoveExits;
    if(message==WM_CAPTURECHANGED)++systemCaptureChanges;
    const bool trace=systemMoveTracing&&(message==WM_ENTERSIZEMOVE||message==WM_EXITSIZEMOVE||
        message==WM_CAPTURECHANGED||message==WM_DPICHANGED||
        (message==WM_MOVING&&(systemMoveMessages<=4||systemMoveTick!=systemMoveLastTraceTick)));
    const auto index=systemMoveTrace.size();
    if(trace){
        SystemMoveTrace sample;sample.message=message;sample.sequence=systemMoveMessages;
        sample.tick=systemMoveTick;sample.dpi=GetDpiForWindow(window);
        GetCursorPos(&sample.cursor);GetPhysicalCursorPos(&sample.physical);GetWindowRect(window,&sample.actual);
        sample.capture=GetCapture();
        if(message==WM_CAPTURECHANGED)sample.nextCapture=reinterpret_cast<HWND>(l);
        if(message==WM_MOVING||message==WM_DPICHANGED)sample.before=*reinterpret_cast<RECT*>(l);
        systemMoveTrace.push_back(sample);
        if(message==WM_MOVING)systemMoveLastTraceTick=systemMoveTick;
    }
    POINT moveCursor{};
    if(message==WM_MOVING)GetCursorPos(&moveCursor);
    const auto result=CallWindowProcW(systemMoveProcedure,window,message,w,l);
    if(message==WM_MOVING&&systemMoveOriginValid){
        const auto& bounds=*reinterpret_cast<RECT*>(l);
        const auto delta=systemMoveHorizontal?moveCursor.x-systemMoveStart.x:moveCursor.y-systemMoveStart.y;
        const auto expected=delta < -12 ? delta : 0;
        const auto edges=reinterpret_cast<UINT_PTR>(GetPropW(window,widget_snap::ActiveEdges));
        const auto axis=systemMoveHorizontal?3u:12u;
        systemMoveGeometryValid=systemMoveGeometryValid&&delta<=0&&delta>=-20&&
            bounds.left==systemMoveOrigin.left+(systemMoveHorizontal?expected:0)&&
            bounds.top==systemMoveOrigin.top+(systemMoveHorizontal?0:expected)&&
            ((edges&axis)!=0)==(delta>=-12);
    }
    if(trace&&(message==WM_MOVING||message==WM_DPICHANGED))
        systemMoveTrace[index].after=*reinterpret_cast<RECT*>(l);
    return result;
}
int SystemMoveReleaseRegression(bool horizontal){
    CursorRestore cursor;
    constexpr UINT_PTR timer=0x7519;
    const lume::widget::Limits limits{340,216,320,204,720,720};
    unsigned ticks=0,boundsEvents=0,movesAtLastTick=0,preludeSteps=0;POINT start{};
    // Exercise Windows' actual modal move loop with input messages addressed
    // only to our HWND. Raw injected clicks are an optional desktop diagnostic,
    // since another application's/user's input can intercept their drag start.
    const bool systemCommand=std::getenv("LUME_WIDGET_DRAG_MOUSE_INPUT")==nullptr;
    OwnedDragInput* input=nullptr;
    bool cursorFailed=false;
    WidgetWindowPorts ports;
    ports.draw=[](WidgetCanvas& canvas,float,float){canvas.Text(L"system move",{20,20,140,20},12);};
    ports.action=[&](WidgetAction action,const auto&){if(action==WidgetAction::Bounds)++boundsEvents;};
    ports.event=[&](HWND hwnd,UINT message,WPARAM w,LPARAM)->std::optional<LRESULT>{
        if(message!=WM_TIMER||w!=timer)return {};
        if(!input||systemMoveExits)return 0;
        if(!systemMoveEntries){
            // Some system paths wait for drag detection before entering.
            if(preludeSteps<8){
                const auto step=static_cast<int>(++preludeSteps);
                if(!SetCursorPos(start.x-(horizontal?step:0),start.y-(horizontal?0:step))){
                    cursorFailed=true;KillTimer(hwnd,timer);input->Cancel();
                }
            }
            return 0;
        }
        if(systemMoveEntries!=1||!systemMoveOriginValid)return 0;
        if(!ticks)start=systemMoveStart;
        if(systemCommand&&!systemMoveMessages&&!ticks){
            PostMessageW(hwnd,WM_KEYDOWN,horizontal?VK_LEFT:VK_UP,0);
            return 0;
        }
        // Allow the system to consume each move before issuing the next one.
        if(ticks&&systemMoveMessages==movesAtLastTick)return 0;
        if(ticks<20){
            movesAtLastTick=systemMoveMessages;
            systemMoveTick=ticks+1;
            ++ticks;
            if(!SetCursorPos(start.x-(horizontal?static_cast<int>(ticks):0),
                start.y-(horizontal?0:static_cast<int>(ticks)))){
                cursorFailed=true;KillTimer(hwnd,timer);input->Cancel();
            }else if(systemCommand){
                POINT point{start.x-(horizontal?static_cast<LONG>(ticks):0),
                    start.y-(horizontal?0:static_cast<LONG>(ticks))};
                ScreenToClient(hwnd,&point);
                PostMessageW(hwnd,WM_MOUSEMOVE,0,MAKELPARAM(point.x,point.y));
            }
        }else {
            KillTimer(hwnd,timer);input->Release();
            if(systemCommand)PostMessageW(hwnd,WM_LBUTTONUP,0,0);
        }
        return 0;
    };
    NativeWidgetWindow source(GetModuleHandleW(nullptr),L"System drag source",limits,ports);
    NativeWidgetWindow target(GetModuleHandleW(nullptr),L"System drag target",limits,{});
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=700;preferences.y=240;
    Expect(target.Configure(preferences)&&target.Start(),"system drag target starts");
    RECT neighbor{};GetWindowRect(target.Handle(),&neighbor);
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
    Expect(GetMonitorInfoW(MonitorFromWindow(target.Handle(),MONITOR_DEFAULTTOPRIMARY),&monitor)!=FALSE,
        "system drag work area");
    const auto width=neighbor.right-neighbor.left;
    SetWindowPos(target.Handle(),nullptr,monitor.rcWork.left+128+width+8,neighbor.top,0,0,
        SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    GetWindowRect(target.Handle(),&neighbor);
    preferences.x=neighbor.left-MulDiv(preferences.width,static_cast<int>(GetDpiForWindow(target.Handle())),96)-8;
    Expect(source.Configure(preferences)&&source.Start(),"system drag source starts");
    RECT origin{};GetWindowRect(source.Handle(),&origin);start={origin.left+60,origin.top+70};
    systemMoveEntries=0;systemMoveMessages=0;systemMoveExits=0;systemCaptureChanges=0;systemMoveOriginValid=false;
    systemMoveHorizontal=horizontal;systemMoveGeometryValid=true;
    systemMoveTracing=std::getenv("LUME_WIDGET_DRAG_TRACE")!=nullptr;
    systemMoveTick=0;systemMoveLastTraceTick=~0u;systemMoveTrace.clear();
    systemMoveProcedure=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(source.Handle(),GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(ObserveSystemMove)));
    OwnedDragInput dragInput(source.Handle());input=&dragInput;
    const bool timerReady=SetTimer(source.Handle(),timer,35,nullptr)!=0;
    bool pressed=false;
    if(timerReady&&systemCommand){
        SetWindowPos(source.Handle(),HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        SetCursorPos(start.x,start.y);
        pressed=CreateTimerQueueTimer(&dragInput.watchdog,nullptr,OwnedDragInput::Timeout,&dragInput,
            5000,0,WT_EXECUTEONLYONCE)!=FALSE;
        if(pressed)SendMessageW(source.Handle(),WM_SYSCOMMAND,SC_MOVE,0);
    }else pressed=timerReady&&dragInput.Press(start);
    if(pressed){
        const auto deadline=GetTickCount64()+6000;
        while(!systemMoveExits&&!dragInput.timedOut&&GetTickCount64()<deadline){
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                TranslateMessage(&message);DispatchMessageW(&message);
            }
            if(!systemMoveExits&&!dragInput.timedOut)
                MsgWaitForMultipleObjectsEx(0,nullptr,35,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        }
        if(!systemMoveExits)dragInput.Cancel();
    }
    KillTimer(source.Handle(),timer);
    dragInput.Restore();input=nullptr;
    RECT result{};GetWindowRect(source.Handle(),&result);
    SetWindowLongPtrW(source.Handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(systemMoveProcedure));
    const bool released=pressed&&!cursorFailed&&!dragInput.timedOut&&!dragInput.failed&&
        ticks==20&&systemMoveEntries==1&&systemMoveExits==1&&boundsEvents==1&&systemMoveOriginValid&&
        systemMoveMessages>=13&&systemMoveGeometryValid&&
        result.left==systemMoveOrigin.left-(horizontal?20:0)&&result.top==systemMoveOrigin.top-(horizontal?0:20)&&
        result.right-result.left==origin.right-origin.left&&result.bottom-result.top==origin.bottom-origin.top;
    std::cout<<"system drag axis="<<(horizontal?"x":"y")<<" pressed="<<pressed<<" timedOut="<<dragInput.timedOut<<" ticks="<<ticks
        <<" prelude="<<preludeSteps<<" entries="<<systemMoveEntries<<" moves="<<systemMoveMessages
        <<" exits="<<systemMoveExits<<" captureChanges="<<systemCaptureChanges
        <<" boundsEvents="<<boundsEvents<<" geometryValid="<<systemMoveGeometryValid
        <<" pointerDelta=-20 windowDelta="<<(horizontal?result.left-systemMoveOrigin.left:result.top-systemMoveOrigin.top)<<'\n';
    for(const auto& sample:systemMoveTrace){
        const char* name=sample.message==WM_ENTERSIZEMOVE?"enter":sample.message==WM_EXITSIZEMOVE?"exit":
            sample.message==WM_CAPTURECHANGED?"capture":sample.message==WM_DPICHANGED?"dpi":"moving";
        std::cout<<"drag trace "<<name<<" tick="<<sample.tick<<" move="<<sample.sequence<<" dpi="<<sample.dpi
            <<" cursor="<<sample.cursor.x<<','<<sample.cursor.y<<" physical="<<sample.physical.x<<','<<sample.physical.y
            <<" actual="<<sample.actual.left<<','<<sample.actual.top
            <<" in="<<sample.before.left<<','<<sample.before.top<<" out="<<sample.after.left<<','<<sample.after.top
            <<" capture="<<sample.capture<<" nextCapture="<<sample.nextCapture<<'\n';
    }
    source.Stop();target.Stop();PumpSnapMessages();
    if(!released)std::cerr<<"FAIL: actual Windows move loop releases after accumulated small cursor movement\n";
    return released?0:1;
}
int DpiDragAnchorRegression(){
    CursorRestore cursor;
    const lume::widget::Limits limits{340,216,320,204,720,720};
    NativeWidgetWindow source(GetModuleHandleW(nullptr),L"DPI drag anchor",limits,{});
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=160;preferences.y=240;
    Expect(source.Configure(preferences)&&source.Start(),"DPI drag source starts");
    RECT origin{};GetWindowRect(source.Handle(),&origin);
    POINT start{origin.left+60,origin.top+70};
    Expect(SetCursorPos(start.x,start.y)!=FALSE,"DPI drag cursor origin");
    SendMessageW(source.Handle(),WM_ENTERSIZEMOVE,0,0);
    Expect(GetCursorPos(&start)!=FALSE,"read the accepted DPI drag cursor origin");
    Expect(SetCursorPos(start.x+20,start.y)!=FALSE,"move before the DPI transition");
    RECT moving=origin;OffsetRect(&moving,20,0);
    SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
    SetWindowPos(source.Handle(),nullptr,moving.left,moving.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    const auto nextDpi=GetDpiForWindow(source.Handle())==144?120:144;
    RECT suggested{moving.left+48,moving.top+32,
        moving.left+48+MulDiv(preferences.width,nextDpi,96),
        moving.top+32+MulDiv(preferences.height,nextDpi,96)};
    SendMessageW(source.Handle(),WM_DPICHANGED,MAKELONG(nextDpi,nextDpi),reinterpret_cast<LPARAM>(&suggested));
    RECT applied{};GetWindowRect(source.Handle(),&applied);
    Expect(SetCursorPos(start.x+21,start.y)!=FALSE,"move one pixel after the DPI transition");
    moving=suggested;OffsetRect(&moving,1,0);
    SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
    const bool rebased=EqualRect(&applied,&suggested)&&moving.left==suggested.left+1&&
        moving.top==suggested.top&&moving.right-moving.left==suggested.right-suggested.left&&
        moving.bottom-moving.top==suggested.bottom-suggested.top;
    std::cout<<"DPI drag suggested="<<suggested.left<<','<<suggested.top
        <<" next="<<moving.left<<','<<moving.top<<'\n';
    SendMessageW(source.Handle(),WM_EXITSIZEMOVE,0,0);source.Stop();PumpSnapMessages();
    if(!rebased)std::cerr<<"FAIL: moving after a DPI transition uses the suggested window origin\n";
    return rebased?0:1;
}
// Supply the same accumulated cursor movement as a real system move loop.
// The RECT deliberately feeds back the previous snapped position: slow moves
// must still escape once total pointer movement exceeds the release distance.
int SnapReleaseRegression(){
    CursorRestore cursor;
    const lume::widget::Limits limits{340,216,320,204,720,720};
    WidgetWindowPorts ports;
    ports.draw=[](WidgetCanvas& canvas,float,float){canvas.Text(L"drag release",{20,20,140,20},12);};
    NativeWidgetWindow source(GetModuleHandleW(nullptr),L"Snap release source",limits,ports);
    NativeWidgetWindow target(GetModuleHandleW(nullptr),L"Snap release target",limits,ports);
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=700;preferences.y=240;
    Expect(target.Configure(preferences)&&target.Start(),"snap release target starts");
    RECT neighbor{};GetWindowRect(target.Handle(),&neighbor);
    const auto dpi=static_cast<int>(GetDpiForWindow(target.Handle()));
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
    Expect(GetMonitorInfoW(MonitorFromWindow(target.Handle(),MONITOR_DEFAULTTOPRIMARY),&monitor)!=FALSE,
        "slow drag work area");
    SetWindowPos(target.Handle(),nullptr,monitor.rcWork.left+128+neighbor.right-neighbor.left+8,neighbor.top,0,0,
        SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    GetWindowRect(target.Handle(),&neighbor);
    preferences.x=neighbor.left-MulDiv(preferences.width,dpi,96)-8;
    Expect(source.Configure(preferences)&&source.Start(),"snap release source starts");
    unsigned failures=0;
    const auto verify=[&](bool valid,const char* text){
        if(!valid){++failures;std::cerr<<"FAIL: "<<text<<'\n';}
    };
    for(const bool horizontal:{true,false}){
        auto reset=source.Bounds();reset.x=preferences.x;reset.y=preferences.y;
        Expect(source.Configure(reset),"restore starting geometry between axes");
        RECT origin{};GetWindowRect(source.Handle(),&origin);
        POINT start{origin.left+60,origin.top+70};
        Expect(SetCursorPos(start.x,start.y)!=FALSE,"place test cursor at drag origin");
        SendMessageW(source.Handle(),WM_ENTERSIZEMOVE,0,0);
        Expect(GetCursorPos(&start)!=FALSE,"read the accepted slow drag cursor origin");
        RECT moving=origin;
        SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));PumpSnapMessages();
        Expect(GetPropW(source.Handle(),widget_snap::ActiveEdges)&&GetPropW(target.Handle(),widget_snap::ActiveEdges),
            "slow drag regression begins with both guides");
        for(int distance=1;distance<=20;++distance){
            Expect(SetCursorPos(start.x-(horizontal?distance:0),start.y-(horizontal?0:distance))!=FALSE,
                "advance cursor by one physical pixel");
            OffsetRect(&moving,horizontal?-1:0,horizontal?0:-1);
            SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
            SetWindowPos(source.Handle(),nullptr,moving.left,moving.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            PumpSnapMessages();
            const auto value=horizontal?moving.left:moving.top;
            const auto initial=horizontal?origin.left:origin.top;
            verify(value==initial-(distance>12?distance:0),
                "slow accumulated drag releases after twelve pixels instead of remaining stuck");
            if(distance==13){
                const auto own=reinterpret_cast<UINT_PTR>(GetPropW(source.Handle(),widget_snap::ActiveEdges));
                const auto peer=reinterpret_cast<UINT_PTR>(GetPropW(target.Handle(),widget_snap::ActiveEdges));
                verify(!(own&(horizontal?3u:12u))&&!(peer&(horizontal?3u:12u)),
                    "released axis clears both source and peer guides");
            }
        }
        verify(moving.right-moving.left==origin.right-origin.left&&moving.bottom-moving.top==origin.bottom-origin.top,
            "drag release preserves the original size");
        // Return within the original acquisition distance in the same drag.
        Expect(SetCursorPos(start.x-(horizontal?6:0),start.y-(horizontal?0:6))!=FALSE,"return toward snap target");
        moving=origin;OffsetRect(&moving,horizontal?-6:0,horizontal?0:-6);
        SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));PumpSnapMessages();
        verify(moving.left==origin.left&&moving.top==origin.top,"drag can reacquire the original snap target");
        SetWindowPos(source.Handle(),nullptr,moving.left,moving.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        SendMessageW(source.Handle(),WM_EXITSIZEMOVE,0,0);
        SendMessageW(source.Handle(),WM_ENTERSIZEMOVE,0,0);
        SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));PumpSnapMessages();
        verify(GetPropW(source.Handle(),widget_snap::ActiveEdges)&&GetPropW(target.Handle(),widget_snap::ActiveEdges),
            "a second drag starts from its new anchor and reacquires guides");
        SendMessageW(source.Handle(),WM_CANCELMODE,0,0);PumpSnapMessages();
        verify(!GetPropW(source.Handle(),widget_snap::ActiveEdges)&&!GetPropW(target.Handle(),widget_snap::ActiveEdges),
            "cancelled drag clears both guide owners");
    }
    source.Stop();target.Stop();PumpSnapMessages();
    return failures?1:0;
}
int SnapRegression(bool handoff){
    const lume::widget::Limits limits{340,216,320,204,720,720};
    unsigned sourcePaints=0,targetPaints=0,failures=0;
    const auto verify=[&](bool valid,const char* text){
        if(!valid){++failures;std::cerr<<"FAIL: "<<text<<'\n';}
    };
    WidgetWindowPorts sourcePorts,targetPorts;
    sourcePorts.draw=[&](WidgetCanvas& canvas,float,float){++sourcePaints;canvas.Text(L"source",{20,20,100,20},12);};
    targetPorts.draw=[&](WidgetCanvas& canvas,float,float){++targetPaints;canvas.Text(L"target",{20,20,100,20},12);};
    NativeWidgetWindow source(GetModuleHandleW(nullptr),L"Snap source regression",limits,sourcePorts);
    NativeWidgetWindow target(GetModuleHandleW(nullptr),L"Snap target regression",limits,targetPorts);
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=60;preferences.y=80;
    Expect(source.Configure(preferences)&&source.Start(),"snap regression source starts");
    preferences.x=560;
    Expect(target.Configure(preferences)&&target.Start(),"snap regression target starts");
    lume::test::WidgetSnapMessageProbe messages(target.Handle());
    Expect(messages.Attached(),"observe real peer snap message delivery");
    RECT sourceBounds{},targetBounds{};GetWindowRect(source.Handle(),&sourceBounds);GetWindowRect(target.Handle(),&targetBounds);
    const auto width=sourceBounds.right-sourceBounds.left,height=sourceBounds.bottom-sourceBounds.top;
    RECT moving{targetBounds.left-width-7,targetBounds.top,targetBounds.left-7,targetBounds.top+height};
    // These are message/highlight tests with explicit geometry. Do not enter a
    // cursor-driven system drag: the real input regression covers that path.
    widget_snap::BeginInteraction(source.Handle());
    SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
    PumpSnapMessages();
    if(!GetPropW(source.Handle(),widget_snap::ActiveEdges)||!GetPropW(target.Handle(),widget_snap::ActiveEdges)){
        POINT current{};GetCursorPos(&current);
        std::cerr<<"FAIL: snap regression establishes both guide owners; source="
            <<sourceBounds.left<<','<<sourceBounds.top<<" target="<<targetBounds.left<<','<<targetBounds.top
            <<" size="<<width<<','<<height
            <<" cursor="<<current.x<<','<<current.y
            <<" result="<<moving.left<<','<<moving.top<<" dpi="<<GetDpiForWindow(source.Handle())<<'\n';
        source.Stop();target.Stop();PumpSnapMessages();return 1;
    }
    if(handoff){
        SendMessageW(source.Handle(),WM_EXITSIZEMOVE,0,0);PumpSnapMessages();
        SendMessageW(target.Handle(),WM_ENTERSIZEMOVE,0,0);PumpSnapMessages();
        verify(!GetPropW(source.Handle(),widget_snap::ActiveEdges),
            "starting a drag on the former target clears the previous source guide");
        verify(!GetPropW(target.Handle(),widget_snap::ActiveEdges),
            "starting a drag on the former target clears its received guide immediately");
        SendMessageW(target.Handle(),WM_EXITSIZEMOVE,0,0);
    }else{
        const auto initialSourcePaints=sourcePaints,initialTargetPaints=targetPaints;
        const auto initialMessages=messages.Count();
        for(unsigned repeat=0;repeat<3;++repeat){
            SendMessageW(source.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
            PumpSnapMessages();
        }
        verify(sourcePaints==initialSourcePaints,"unchanged local snap guides do not repaint the source");
        verify(messages.Count()==initialMessages,"unchanged target and edge signature does not enqueue peer messages");
        verify(targetPaints==initialTargetPaints,"unchanged snap target and edges do not repaint the peer");
        const auto edges=reinterpret_cast<UINT_PTR>(GetPropW(target.Handle(),widget_snap::ActiveEdges));
        const auto beforeDuplicate=targetPaints;
        SendMessageW(target.Handle(),widget_snap::Message,edges,reinterpret_cast<LPARAM>(source.Handle()));
        verify(targetPaints==beforeDuplicate,"a duplicate received guide does not repaint the peer");
        SendMessageW(source.Handle(),WM_EXITSIZEMOVE,0,0);
    }
    source.Stop();target.Stop();PumpSnapMessages();
    return failures?1:0;
}
}
bool Below(HWND window,HWND other){
    for(HWND w=GetWindow(window,GW_HWNDPREV);w;w=GetWindow(w,GW_HWNDPREV))if(w==other)return true;
    return false;
}
// Explorer can replace the desktop host after a widget is shown (Win10 creates
// WorkerW hosts above the old one on a wallpaper's 0x052C). A widget left
// behind the host must return above it when the shell asks for a restack.
// The host is a hidden in-process stand-in; Explorer is never touched.
int DesktopLevelRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeTestDesktopHost";Expect(RegisterClassExW(&type)!=0,"register stand-in host");
    type.lpszClassName=L"SHELLDLL_DefView";Expect(RegisterClassExW(&type)!=0,"register stand-in icon view");
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumeTestDesktopHost",L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD,0,0,1,1,host,nullptr,type.hInstance,nullptr),
        "create stand-in desktop host");
    ShowWindow(host,SW_SHOWNOACTIVATE);
    Expect(desktop_level::Host()==host,"stand-in is the topmost desktop host");
    const lume::widget::Limits limits{340,216,320,204,720,720};
    NativeWidgetWindow widget(GetModuleHandleW(nullptr),L"Desktop level",limits,{});
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=120;preferences.y=160;
    Expect(widget.Configure(preferences)&&widget.Start(),"desktop level widget starts");
    Expect(Below(host,widget.Handle()),"started widget sits above the desktop host");
    // A glass surface right below its owner and above the host: restacking must
    // not insert the widget below its own surface (that showed as flicker).
    type.lpszClassName=L"LumeSharedMaterialSurfaceTest";Expect(RegisterClassExW(&type)!=0,"register stand-in glass");
    const HWND glass=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(glass&&SetWindowPos(glass,widget.Handle(),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE),
        "stand-in glass sits below its widget");
    Expect(Below(glass,widget.Handle())&&Below(host,glass),"glass is between widget and host");
    desktop_level::Place(widget.Handle(),false);
    const bool keptAboveGlass=Below(glass,widget.Handle());
    DestroyWindow(glass);
    if(!keptAboveGlass){std::cerr<<"FAIL: restack keeps a widget above its own glass surface\n";widget.Stop();DestroyWindow(host);return 1;}
    SetWindowPos(host,GetWindow(widget.Handle(),GW_HWNDPREV),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    Expect(Below(widget.Handle(),host),"fixture stacks a new host above the widget");
    desktop_level::Watcher watcher;
    Expect(watcher.Start(GetModuleHandleW(nullptr)),"desktop level watcher starts");
    desktop_level::Watcher::ForegroundChanged(host);
    MSG message{};
    for(const auto deadline=GetTickCount64()+1000;GetTickCount64()<deadline&&!Below(host,widget.Handle());){
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
        Sleep(10);
    }
    const bool restored=Below(host,widget.Handle());
    watcher.Stop();
    bool keptLevel=true;
    if(restored){
        // Activation (a click, its menu or search box) asks to lift the widget
        // to the top; it must stay right above the host, under other windows.
        const HWND cover=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumeTestDesktopHost",L"",WS_POPUP|WS_VISIBLE,
            0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
        Expect(cover&&Below(widget.Handle(),cover),"stand-in application window covers the widget");
        SetWindowPos(widget.Handle(),HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);
        keptLevel=Below(widget.Handle(),cover)&&Below(host,widget.Handle());
        DestroyWindow(cover);
    }
    ShowWindow(widget.Handle(),SW_HIDE);
    desktop_level::RequestAll();
    while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
    const bool stayedHidden=!IsWindowVisible(widget.Handle());
    widget.Stop();DestroyWindow(host);
    if(!restored)std::cerr<<"FAIL: watcher restacks a widget left behind the desktop host\n";
    if(!stayedHidden)std::cerr<<"FAIL: restack never shows a hidden widget\n";
    if(!keptLevel)std::cerr<<"FAIL: activating a desktop widget lifts it above other windows\n";
    return restored&&stayedHidden&&keptLevel?0:1;
}
int GlassPairRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeGlassPairOwnerTest";Expect(RegisterClassExW(&type)!=0,"register pair owner");
    const HWND owner=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP|WS_VISIBLE,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(owner&&SetPropW(owner,L"LumeDesktopWidget",reinterpret_cast<HANDLE>(1)),"create pair owner");
    type.lpszClassName=L"LumeSharedGlassPairTest";Expect(RegisterClassExW(&type)!=0,"register pair glass");
    const HWND glass=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP|WS_VISIBLE,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(glass&&SetPropW(glass,L"LumeGlassSurfaceOwner",owner),"create owned glass stand-in");
    desktop_level::Place(owner,false);
    const bool initial=Below(glass,owner);
    SetWindowPos(glass,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    const bool displaced=Below(owner,glass);
    desktop_level::Place(owner,false);
    const bool repaired=Below(glass,owner);
    RemovePropW(glass,L"LumeGlassSurfaceOwner");DestroyWindow(glass);
    RemovePropW(owner,L"LumeDesktopWidget");DestroyWindow(owner);
    if(!initial||!displaced||!repaired)std::cerr<<"FAIL: desktop restack repairs an inverted foreground/glass pair\n";
    return initial&&displaced&&repaired?0:1;
}
int ManagerCeilingRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeOriginalPageWindow";Expect(RegisterClassExW(&type)!=0,"register stand-in manager");
    const HWND manager=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP|WS_VISIBLE,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(manager!=nullptr,"create stand-in manager");
    type.lpszClassName=L"LumeTestDesktopHost";
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD,0,0,1,1,host,nullptr,type.hInstance,nullptr),
        "create replacement host above manager");
    const lume::widget::Limits limits{340,216,320,204,720,720};
    NativeWidgetWindow widget(type.hInstance,L"Manager ceiling",limits,{});
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=120;preferences.y=160;
    Expect(widget.Configure(preferences)&&widget.Start(),"ceiling widget starts");
    Expect(Below(widget.Handle(),manager),"showing widget never crosses the manager even with a raised desktop host");
    for(int i=0;i<12;++i){
        SetWindowPos(host,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        desktop_level::RequestAll();
        MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
        Expect(Below(widget.Handle(),manager),"automatic restacks stay below manager without clicking any widget");
    }
    type.lpszClassName=L"LumeSharedManagerSurfaceTest";Expect(RegisterClassExW(&type)!=0,"register manager glass");
    const HWND glass=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP|WS_VISIBLE,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(glass&&SetPropW(glass,L"LumeGlassSurfaceOwner",manager),"create manager glass");
    Expect(!desktop_level::InDesktopLayer(glass),"manager glass is not a desktop widget surface");
    SetWindowPos(glass,manager,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    desktop_level::Place(widget.Handle(),false);
    Expect(Below(widget.Handle(),glass),"widget stays below manager glass as well as its owner");
    widget.Stop();DestroyWindow(glass);DestroyWindow(host);DestroyWindow(manager);
    return 0;
}
// A clicked widget is lifted above other windows; once another window takes
// the foreground it must sink back, so closing or minimizing that window does
// not reveal the widget over the user's work.
int DeselectRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeTestWorkApplication";Expect(RegisterClassExW(&type)!=0,"register stand-in application");
    type.lpszClassName=L"LumeTestDesktopHost";
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD,0,0,1,1,host,nullptr,type.hInstance,nullptr),"create stand-in host");
    SetWindowPos(host,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    const HWND work=CreateWindowExW(0,L"LumeTestWorkApplication",L"Work",WS_OVERLAPPEDWINDOW|WS_VISIBLE,40,40,300,200,nullptr,nullptr,type.hInstance,nullptr);
    const HWND other=CreateWindowExW(0,L"LumeTestWorkApplication",L"Other",WS_OVERLAPPEDWINDOW,60,60,300,200,nullptr,nullptr,type.hInstance,nullptr);
    Expect(work&&other,"create stand-in applications");
    const lume::widget::Limits limits{340,216,320,204,720,720};
    NativeWidgetWindow widget(type.hInstance,L"Deselect",limits,{});
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=120;preferences.y=160;
    Expect(widget.Configure(preferences)&&widget.Start(),"deselect widget starts");
    desktop_level::Watcher watcher;Expect(watcher.Start(type.hInstance),"watcher starts");
    MSG message{};
    auto pump=[&](unsigned ms){for(const auto end=GetTickCount64()+ms;GetTickCount64()<end;){while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);Sleep(10);}};
    pump(200);
    desktop_level::Select(widget.Handle());pump(100);
    Expect(Below(widget.Handle(),work),"a clicked widget stays below the application");
    ShowWindow(other,SW_SHOW);SetForegroundWindow(other);pump(600);
    // Without foreground rights in a test session, deliver the change the hook would see.
    if(GetForegroundWindow()!=other){desktop_level::Watcher::ForegroundChanged(other);pump(300);}
    ShowWindow(other,SW_MINIMIZE);pump(300);
    const bool sank=Below(widget.Handle(),work);
    watcher.Stop();widget.Stop();DestroyWindow(other);DestroyWindow(work);DestroyWindow(host);
    if(!sank)std::cerr<<"FAIL: a widget clicked earlier reappears over the user's application\n";
    return sank?0:1;
}
// The desktop layer keeps fixed bands: ordinary widgets below the icon
// organizer, both below the Dock. Clicking, showing or an outside lift of a
// widget must never put it over the organizer or the Dock it overlaps.
int BandRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=lume::window_ids::DockIconsClass;Expect(RegisterClassExW(&type)!=0,"register stand-in Dock");
    // The previous regression minimizes a window; let Windows finish
    // activating the next one first, or it lands inside this fixture's layer.
    MSG message{};
    for(const auto end=GetTickCount64()+400;GetTickCount64()<end;Sleep(10))
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumeTestDesktopHost",L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD,0,0,1,1,host,nullptr,type.hInstance,nullptr),
        "create band stand-in host");
    Expect(desktop_level::Host()==host,"band stand-in is the topmost desktop host");
    const lume::widget::Limits limits{340,216,320,204,720,720};
    auto at=[&](int x,int y){auto p=lume::widget::Defaults(limits);p.placed=true;p.x=x;p.y=y;return p;};
    NativeWidgetWindow widget(type.hInstance,L"Band widget",limits,{});
    WidgetWindowPorts shelfPorts;shelfPorts.shelf=true;
    NativeWidgetWindow shelf(type.hInstance,L"Band shelf",limits,shelfPorts);
    NativeWidgetWindow later(type.hInstance,L"Band later widget",limits,{});
    Expect(widget.Configure(at(120,160))&&widget.Start(),"band widget starts");
    Expect(shelf.Configure(at(200,200))&&shelf.Start(),"band shelf starts");
    const HWND dock=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,lume::window_ids::DockIconsClass,L"",WS_POPUP|WS_VISIBLE,
        100,300,400,80,nullptr,nullptr,type.hInstance,nullptr);
    Expect(dock&&SetWindowPos(dock,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE),"stand-in Dock above the layer");
    const auto ordered=[&](HWND w){return Below(host,w)&&Below(w,shelf.Handle())&&Below(w,dock)&&Below(shelf.Handle(),dock);};
    const bool started=ordered(widget.Handle());
    desktop_level::Select(widget.Handle());
    const bool clicked=ordered(widget.Handle());
    {desktop_level::PlacementScope lift(widget.Handle());
     SetWindowPos(widget.Handle(),HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
    Expect(Below(dock,widget.Handle()),"fixture lifts the widget over the Dock");
    desktop_level::Place(widget.Handle(),false);
    const bool restored=ordered(widget.Handle());
    Expect(later.Configure(at(140,180))&&later.Start(),"later widget starts");
    const bool joined=ordered(later.Handle())&&ordered(widget.Handle());
    desktop_level::Select(widget.Handle());
    const bool reordered=Below(later.Handle(),widget.Handle())&&ordered(widget.Handle())&&ordered(later.Handle());
    later.Stop();shelf.Stop();widget.Stop();DestroyWindow(dock);DestroyWindow(host);
    if(!started)std::cerr<<"FAIL: a started widget sits below the organizer and the Dock\n";
    if(!clicked)std::cerr<<"FAIL: clicking a widget never lifts it over the organizer or the Dock\n";
    if(!restored)std::cerr<<"FAIL: a widget lifted over the Dock returns below it on restack\n";
    if(!joined)std::cerr<<"FAIL: a newly shown widget joins below the organizer\n";
    if(!reordered)std::cerr<<"FAIL: a click still brings a widget to the top of its own band\n";
    return started&&clicked&&restored&&joined&&reordered?0:1;
}
// A widget drawn anew every frame (the spectrum) takes the mouse only on its
// fixed hit shape; its frames show through a click-through display window
// that stays directly below it and follows it.
int SplitHitRegression(){
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumeTestDesktopHost",L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD,0,0,1,1,host,nullptr,GetModuleHandleW(nullptr),nullptr),
        "create split stand-in host");
    const lume::widget::Limits limits{400,200,200,60,800,400};
    WidgetWindowPorts ports;ports.glass=false;ports.hoverPane=false;ports.bottom=true;ports.showCloseButton=false;
    std::vector<bool> visibility;
    ports.contentVisibilityChanged=[&](bool value){visibility.push_back(value);};
    ports.draw=[](WidgetCanvas& canvas,float w,float h){canvas.Rounded({0,0,w,h},0,0xff3366,1);};
    ports.hitShape=[](float w,float h){return std::vector<WidgetRect>{{20,h-30,w-40,20}};};
    NativeWidgetWindow widget(GetModuleHandleW(nullptr),L"Split hit",limits,ports);
    auto preferences=lume::widget::Defaults(limits);preferences.placed=true;preferences.x=160;preferences.y=180;
    Expect(widget.Configure(preferences)&&widget.Start(),"split widget starts");
    Expect(!visibility.empty()&&visibility.back()&&widget.ContentVisible(),"initial visible content starts its sampler");
    MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE))DispatchMessageW(&message);
    HWND display=nullptr;
    for(HWND w=FindWindowExW(nullptr,nullptr,L"LumeWidgetDisplaySurface",nullptr);w;w=FindWindowExW(nullptr,w,L"LumeWidgetDisplaySurface",nullptr))
        if(GetPropW(w,lume::window_ids::DesktopCompanionOwnerProp)==widget.Handle())display=w;
    Expect(display!=nullptr,"split widget creates its display window");
    const auto matches=[&]{RECT a{},b{};GetWindowRect(widget.Handle(),&a);GetWindowRect(display,&b);return EqualRect(&a,&b)!=FALSE;};
    RECT r{};GetWindowRect(widget.Handle(),&r);
    const int scale=static_cast<int>(GetDpiForWindow(widget.Handle()));
    const POINT drawnOnly{(r.left+r.right)/2,r.top+MulDiv(40,scale,96)};
    const POINT grip{(r.left+r.right)/2,r.bottom-MulDiv(20,scale,96)};
    const bool shown=IsWindowVisible(display)&&GetWindow(widget.Handle(),GW_HWNDNEXT)==display&&matches();
    const HWND overDrawing=WindowFromPoint(drawnOnly);
    const bool through=overDrawing!=widget.Handle()&&overDrawing!=display;
    const bool grabbed=WindowFromPoint(grip)==widget.Handle();
    SetWindowPos(widget.Handle(),nullptr,r.left+60,r.top+40,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    const bool followed=matches();
    desktop_level::Place(widget.Handle(),false);
    const bool paired=GetWindow(widget.Handle(),GW_HWNDNEXT)==display;
    window_layer::Context policy;policy.foreignForeground=true;GetWindowRect(widget.Handle(),&policy.foregroundBounds);
    const auto pumpVisibility=[] {MSG message{};const auto id=window_layer::ContentVisibilityMessage();while(PeekMessageW(&message,nullptr,id,id,PM_REMOVE))DispatchMessageW(&message);};
    window_layer::contextReader=[&]{return policy;};window_layer::Start();pumpVisibility();
    Expect(!widget.ContentVisible()&&!visibility.back()&&IsWindowVisible(widget.Handle()),
           "full foreground coverage suspends content while preserving the desktop HWND");
    const auto coveredEvents=visibility.size();window_layer::Update(policy);pumpVisibility();
    Expect(visibility.size()==coveredEvents,"unchanged coverage does not repeatedly notify the sampler");
    ++policy.foregroundBounds.left;window_layer::Update(policy);pumpVisibility();
    Expect(widget.ContentVisible()&&visibility.back(),"partial uncover resumes without a sampler update message");
    policy.foregroundBounds={};window_layer::Stop();window_layer::contextReader={};pumpVisibility();
    ShowWindow(widget.Handle(),SW_HIDE);
    const bool hidden=!IsWindowVisible(display);
    Expect(!widget.ContentVisible()&&!visibility.back(),"explicit hide suspends content synchronously");
    widget.Stop();DestroyWindow(host);
    if(!shown)std::cerr<<"FAIL: the display window shows directly below its widget\n";
    if(!through)std::cerr<<"FAIL: drawn content outside the hit shape lets clicks through\n";
    if(!grabbed)std::cerr<<"FAIL: the fixed hit shape takes the mouse\n";
    if(!followed)std::cerr<<"FAIL: the display window follows a moved widget\n";
    if(!paired)std::cerr<<"FAIL: restacking keeps the display window below its widget\n";
    if(!hidden)std::cerr<<"FAIL: hiding the widget hides its display window\n";
    return shown&&through&&grabbed&&followed&&paired&&hidden?0:1;
}
// Windows refuses a z-order request against a window owned by a higher-
// integrity or protected process, and that refusal also cancels the requested
// show. A refused anchor must not leave a desktop widget invisible.
int PlacementRefusalRegression(){
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeTestRefusedAnchor";Expect(RegisterClassExW(&type)!=0,"register refused-anchor class");
    const HWND widget=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP,
        200,200,120,80,nullptr,nullptr,type.hInstance,nullptr);
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,type.lpszClassName,L"",WS_POPUP,
        0,0,1,1,nullptr,nullptr,type.hInstance,nullptr);
    Expect(widget&&host&&!IsWindowVisible(widget),"create a hidden widget and its host");
    const UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW;
    const HWND unusable=reinterpret_cast<HWND>(static_cast<INT_PTR>(0x7FFE1234));
    // An unusable anchor is skipped: the host anchor still places and shows it.
    const bool placed=desktop_level::RequestPlacement(widget,unusable,flags,host);
    const bool fellBack=placed&&IsWindowVisible(widget);
    ShowWindow(widget,SW_HIDE);
    // With no safe anchor, stay hidden instead of jumping above an application.
    const bool ordered=desktop_level::RequestPlacement(widget,unusable,flags,nullptr);
    const bool safelyHidden=!ordered&&!IsWindowVisible(widget);
    DestroyWindow(widget);DestroyWindow(host);
    if(!fellBack)std::cerr<<"FAIL: a refused anchor keeps a desktop widget hidden\n";
    if(!safelyHidden)std::cerr<<"FAIL: placement exposes a widget without a safe anchor\n";
    return fellBack&&safelyHidden?0:1;
}
namespace {
HWND canvasPolicyForeground=nullptr;
HWND WINAPI CanvasPolicyForeground(){return canvasPolicyForeground;}
// No real Explorer/user input: a private desktop and active-host fixture
// reproduce early hide and late shell reorder for the actual NativeWidgetWindow.
int CanvasShowDesktopRegression(){
    using namespace window_layer;
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    WNDCLASSEXW type{};type.cbSize=sizeof(type);type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumeCanvasRecoveryTestHost";Expect(RegisterClassExW(&type)!=0,"register Canvas recovery host");
    type.lpszClassName=L"SHELLDLL_DefView";Expect(RegisterClassExW(&type)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"register icon view fixture");
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumeCanvasRecoveryTestHost",L"",WS_POPUP|WS_VISIBLE,0,0,800,600,nullptr,nullptr,type.hInstance,nullptr);
    lume::platform::windows::desktop_level::MarkFixtureDesktopHost(host);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD|WS_VISIBLE,0,0,1,1,host,nullptr,type.hInstance,nullptr),
        "create simulated Explorer icon host");
    Expect(desktop_level::Host()==host,"Canvas regression uses only private desktop host");
    bool atDesktop=false;
    Context next;
    contextReader=[&]{return next;};
    desktopForeground=[&]{return atDesktop;};
    Start();
    const lume::widget::Limits limits{340,216,320,204,720,720};
    WidgetWindowPorts canvasPorts;canvasPorts.keepShowDesktopIntent=true;
    unsigned frames=0;
    canvasPorts.draw=[&](WidgetCanvas& canvas,float w,float h){++frames;canvas.Rounded({16,16,w-32,h-32},8,0xaaddff,1);};
    NativeWidgetWindow canvas(type.hInstance,L"Canvas opt-in",limits,canvasPorts);
    NativeWidgetWindow legacy(type.hInstance,L"Legacy default",limits,{});
    auto prefs=lume::widget::Defaults(limits);prefs.enabled=true;prefs.transparent=true;prefs.placed=true;prefs.x=80;prefs.y=120;
    Expect(canvas.Configure(prefs)&&canvas.Start(),"Canvas actual widget starts");
    prefs.x=460;
    Expect(legacy.Configure(prefs)&&legacy.Start(),"legacy actual widget starts");
    const HWND opted=canvas.Handle(),old=legacy.Handle();
    Expect(WantsShowDesktopRecovery(opted)&&!WantsShowDesktopRecovery(old),"only opted-in actual widget retains Show Desktop intent");
    Expect(desktop_level::BandOf(opted)==desktop_level::Band::Widget&&desktop_level::BandOf(old)==desktop_level::Band::Widget,
        "Canvas remains in normal widget band");
    // Explorer can hide both before it advertises the real desktop foreground.
    ShowWindow(opted,SW_HIDE);ShowWindow(old,SW_HIDE);
    Expect(WantsShowDesktopRecovery(opted)&&!WantsDesktop(old),"early host hide preserves only opted-in wanted state");
    RestoreDesktop(opted);RestoreDesktop(old);
    Expect(!IsWindowVisible(opted)&&!IsWindowVisible(old),"no restoration before desktop intent is verified");
    atDesktop=true;
    SendMessageW(opted,desktop_level::Message(),0,0);SendMessageW(old,desktop_level::Message(),0,0);
    Expect(IsWindowVisible(opted)&&!IsWindowVisible(old),"verified desktop restores selected Canvas opt-in without altering legacy default");
    ShowWindow(old,SW_SHOWNOACTIVATE);
    // Late Explorer raises the real desktop over still-visible widget roots.
    canvasPolicyForeground=host;
    for(int cycle=0;cycle<2;++cycle){
        {desktop_level::PlacementScope scope(opted);SetWindowPos(opted,host,0,0,0,0,flags);}
        {desktop_level::PlacementScope scope(old);SetWindowPos(old,host,0,0,0,0,flags);}
        Expect(IsWindowVisible(opted)&&IsWindowVisible(old)&&desktop_level::Above(host,opted)&&desktop_level::Above(host,old),
            "both live HWNDs are covered by late host reorder");
        const auto before=frames;
        Expect(desktop_level::detail::RepairCoveredShowDesktopWidgets(host,CanvasPolicyForeground)&&desktop_level::Above(opted,host)&&
            desktop_level::Above(host,old),"verified fast path repairs Canvas without moving unopted legacy");
        Expect(frames==before&&!(GetWindowLongPtrW(opted,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
            !desktop_level::detail::RepairCoveredShowDesktopWidgets(host,CanvasPolicyForeground),
            "same-turn repair is z-order only, no extra frame/topmost/repeat");
    }
    // Fullscreen protection and explicit destruction/disable still take precedence.
    next.allDisplays=true;Update(next);
    Expect(Suppressed(opted)&&!IsWindowVisible(opted)&&!desktop_level::detail::RepairCoveredShowDesktopWidgets(host,CanvasPolicyForeground),
        "Canvas recovery cannot bypass fullscreen suppression");
    WantHidden(opted);next.allDisplays=false;Update(next);RestoreDesktop(opted);
    Expect(!IsWindowVisible(opted)&&!WantsShowDesktopRecovery(opted),"explicit stop intent not re-shown");
    canvas.Stop();legacy.Stop();Stop();contextReader={};canvasPolicyForeground=nullptr;
    desktop_level::verifiedInteractionDesktop=nullptr;desktop_level::desktopPlacementAnchor.Reset();
    DestroyWindow(host);
    std::cout<<"CANVAS_SHOW_DESKTOP_PASS early=1 late=2 oldDefaults=1 noPaint=1 noTopmost=1 fullscreen=1\n";
    return 0;
}
}
namespace {
// Actual native widget on a private desktop. The menu callback returns its
// selected Close command instead of ever requiring global input or a popup.
struct PrivateMenuDriver {
    HWND owner=nullptr, root=nullptr, child=nullptr;
    int rootRow=0, childRow=-1, stage=0;
    bool fullSize=false;
    ULONGLONG deadline=0;
    HWND desktopHost=nullptr;
    bool passive=false,order=true;
};
PrivateMenuDriver* activeMenuDriver=nullptr;
HWND privateMenuForeground=nullptr;
HWND WINAPI PrivateMenuForeground(){return privateMenuForeground;}
HWND FindPrivateOwnedMenu(HWND owner){
    struct Search {HWND owner,found;};
    Search result{owner,nullptr};
    EnumThreadWindows(GetCurrentThreadId(),[](HWND window,LPARAM parameter)->BOOL{
        auto& search=*reinterpret_cast<Search*>(parameter);
        wchar_t name[64]{};
        GetClassNameW(window,name,64);
        if(GetWindow(window,GW_OWNER)==search.owner&&lstrcmpW(name,L"LumeWidgetMenuWindow")==0){
            search.found=window;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&result));
    return result.found;
}
void CALLBACK DrivePrivateCanvasMenu(HWND,UINT,UINT_PTR,DWORD){
    auto& driver=*activeMenuDriver;
    if(GetTickCount64()>driver.deadline){
        if(driver.child&&IsWindow(driver.child))PostMessageW(driver.child,WM_KEYDOWN,VK_ESCAPE,1);
        if(auto root=FindPrivateOwnedMenu(driver.owner))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
        return;
    }
    const auto selectRow=[](HWND menu,int row,UINT command){
        PostMessageW(menu,WM_KEYDOWN,VK_HOME,1);
        for(int i=0;i<row;++i)PostMessageW(menu,WM_KEYDOWN,VK_DOWN,1);
        PostMessageW(menu,WM_KEYDOWN,command,1);
    };
    if(driver.stage==0){
        if(auto menu=FindPrivateOwnedMenu(driver.owner)){
            driver.root=menu;
            RECT rect{};GetClientRect(menu,&rect);
            driver.fullSize=rect.right>=MulDiv(240,static_cast<int>(GetDpiForWindow(menu)),96);
            if(driver.passive){
                const auto ex=GetWindowLongPtrW(menu,GWL_EXSTYLE);
                const bool aboveOwner=desktop_level::Above(menu,driver.owner),aboveHost=desktop_level::Above(menu,driver.desktopHost);
                driver.order=IsWindowVisible(menu)&&aboveOwner&&aboveHost&&(ex&WS_EX_NOACTIVATE)&&!(ex&WS_EX_TOPMOST);
                if(!driver.order){
                    const auto& trace=desktop_level::desktopPopupPlacementTrace;
                    std::fprintf(stderr,"passive root visible=%d ownerAboveHost=%d menuAboveOwner=%d menuAboveHost=%d ex=%llx selected=%d registered=%d stage=%u first=%d/%u retry=%d/%u\n",
                        IsWindowVisible(menu)!=FALSE,desktop_level::Above(driver.owner,driver.desktopHost),aboveOwner,aboveHost,
                        static_cast<unsigned long long>(ex),trace.selected,trace.registered,trace.stage,
                        trace.firstAccepted,trace.firstFlags,trace.retryAccepted,trace.retryFlags);
                }
            }
            driver.stage=driver.childRow<0?2:1;
            if(driver.rootRow<0)PostMessageW(menu,WM_KEYDOWN,VK_ESCAPE,1);
            else selectRow(menu,driver.rootRow,driver.childRow<0?VK_RETURN:VK_RIGHT);
        }
    }else if(driver.stage==1){
        if(auto menu=FindPrivateOwnedMenu(driver.root)){
            driver.child=menu;driver.stage=2;
            if(driver.passive){
                const auto ex=GetWindowLongPtrW(menu,GWL_EXSTYLE);
                const bool aboveParent=desktop_level::Above(menu,driver.root),aboveHost=desktop_level::Above(menu,driver.desktopHost);
                const bool ordered=IsWindowVisible(menu)&&aboveParent&&aboveHost&&(ex&WS_EX_NOACTIVATE)&&!(ex&WS_EX_TOPMOST);
                if(!ordered){
                    const auto& trace=desktop_level::desktopPopupPlacementTrace;
                    std::fprintf(stderr,"passive child visible=%d parentAboveHost=%d menuAboveParent=%d menuAboveHost=%d ex=%llx selected=%d registered=%d stage=%u first=%d/%u retry=%d/%u\n",
                        IsWindowVisible(menu)!=FALSE,desktop_level::Above(driver.root,driver.desktopHost),aboveParent,aboveHost,
                        static_cast<unsigned long long>(ex),trace.selected,trace.registered,trace.stage,
                        trace.firstAccepted,trace.firstFlags,trace.retryAccepted,trace.retryFlags);
                }
                driver.order=driver.order&&ordered;
            }
            selectRow(menu,driver.childRow,VK_RETURN);
        }
    }
}
void CheckCanvasMenus(HWND owner,HWND host){
    const auto verify=[&](bool system,int rootRow,int childRow,UINT expected,bool passive=false){
        PrivateMenuDriver driver;
        driver.owner=owner;driver.rootRow=rootRow;driver.childRow=childRow;
        driver.deadline=GetTickCount64()+2500;driver.desktopHost=host;driver.passive=passive;
        activeMenuDriver=&driver;
        const auto timer=SetTimer(owner,0x6a44,10,DrivePrivateCanvasMenu);
        Expect(timer!=0,"private canvas menu driver timer");
        POINT point{220,220};
        const auto command=system?LumeWidgetMenu::ShowCanvasStyle(owner,point,true,
            {L"One",L"Two",L"Three"},1,0x5311):
            LumeWidgetMenu::ShowActions(owner,point,false,false,false,false,false,false,true);
        KillTimer(owner,timer);activeMenuDriver=nullptr;
        Expect(driver.fullSize&&driver.stage==2&&command==expected,
            "canvas uses full-size legacy icon menu and preserves style/settings/lock/close actions");
        if(passive)Expect(driver.order,"verified passive menu and submenu stay above owner/WorkerW without topmost/activation");
    };
    // Repeatedly traverse actual popup/child HWNDs, with no real desktop input.
    for(int repeat=0;repeat<2;++repeat){
        verify(false,0,-1,11);verify(false,1,-1,12);verify(false,2,-1,1);
        verify(true,0,0,0x5311);verify(true,0,1,0x5312);verify(true,0,2,0x5313);
        verify(true,1,-1,11);verify(true,2,-1,12);verify(true,3,-1,1);
    }
    // Repeat real popup creation with a verified same-thread desktop owner.
    // This injects only the foreground read on the already-isolated desktop.
    desktop_level::foregroundDesktop=desktop_level::verifiedInteractionDesktop=host;
    privateMenuForeground=owner;desktop_level::menuForegroundReader=&PrivateMenuForeground;
    // A private non-input desktop may ignore HWND_TOP when the fixture
    // originally creates its widget. Reproduce the live precondition:
    // the verified owner is visible and above the true icon host before
    // a right-click, using the same verified normal-band restacker.
    const desktop_level::VerifiedDesktopOrder verified{host,&PrivateMenuForeground};
    desktop_level::Place(owner,false,false,false,&verified);
    Expect(IsWindowVisible(owner)&&desktop_level::Above(owner,host),
        "verified passive menu fixture starts with visible owner above desktop");
    for(int repeat=0;repeat<2;++repeat){
        verify(false,0,-1,11,true);verify(true,0,1,0x5312,true);verify(false,-1,-1,0,true);
    }
    desktop_level::menuForegroundReader=&GetForegroundWindow;privateMenuForeground=nullptr;
    desktop_level::foregroundDesktop=desktop_level::verifiedInteractionDesktop=desktop_level::passiveDesktopHost=nullptr;
    desktop_level::passiveDesktopUntil=0;
    std::cout<<"CANVAS_MENU_PASS 18 actual legacy-style and 6 verified passive popup actions\n";
}
int DesktopCloseMenuRegression(){
    WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.lpfnWndProc=DefWindowProcW;
    type.lpszClassName=L"LumePrivateMenuDesktopHost";
    Expect(RegisterClassW(&type)!=0,"register private menu desktop host");
    type.lpszClassName=L"SHELLDLL_DefView";
    Expect(RegisterClassW(&type)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS,"register private menu icon view");
    const HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"LumePrivateMenuDesktopHost",L"",
        WS_POPUP|WS_VISIBLE,0,0,800,600,nullptr,nullptr,type.hInstance,nullptr);
    Expect(host&&CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD|WS_VISIBLE,0,0,1,1,host,nullptr,type.hInstance,nullptr),
        "create private menu icon host");
    desktop_level::MarkFixtureDesktopHost(host);
    SetWindowPos(host,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    const lume::widget::Limits limits{340,216,320,204,720,720};
    unsigned closed=0,menus=0;
    WidgetWindowPorts ports;
    Expect(!ports.showCloseButton,"all shared desktop widgets default to no X");
    ports.action=[&](WidgetAction action,const auto&){if(action==WidgetAction::Close)++closed;};
    ports.menu=[&](HWND,POINT,const auto&){++menus;return 1u;};
    NativeWidgetWindow widget(GetModuleHandleW(nullptr),L"Desktop close menu only",limits,ports);
    auto p=lume::widget::Defaults(limits);p.enabled=true;p.transparent=true;p.locked=true;p.placed=true;p.x=120;p.y=160;
    Expect(widget.Configure(p)&&widget.Start(),"default actual desktop widget starts");
    const auto hwnd=widget.Handle();const int dpi=static_cast<int>(GetDpiForWindow(hwnd));
    RECT size{};GetClientRect(hwnd,&size);
    const int clickX=size.right-MulDiv(16,dpi,96),clickY=MulDiv(14,dpi,96);
    SendMessageW(hwnd,WM_MOUSEMOVE,0,MAKELPARAM(clickX,clickY));
    // The former cross must not paint even during pointer hover.
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=size.right;info.bmiHeader.biHeight=-size.bottom;info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    const auto dc=CreateCompatibleDC(nullptr);void* bits=nullptr;
    const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    Expect(dc&&dib&&bits,"create isolated transparent foreground sample");
    const auto old=SelectObject(dc,dib);
    SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
    const auto* pixels=static_cast<const unsigned*>(bits);
    for(int y=MulDiv(8,dpi,96);y<MulDiv(21,dpi,96);++y)
        for(int x=size.right-MulDiv(22,dpi,96);x<size.right-MulDiv(10,dpi,96);++x)
            Expect((pixels[static_cast<size_t>(y)*static_cast<size_t>(size.right)+static_cast<size_t>(x)]>>24)<=1,
                "hovering former X region paints no close glyph");
    SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);
    SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(clickX,clickY));
    SendMessageW(hwnd,WM_LBUTTONUP,0,MAKELPARAM(clickX,clickY));
    Expect(closed==0&&menus==0&&widget.Handle()==hwnd,"former X hit region cannot close default desktop widget");
    POINT screen{clickX,clickY};ClientToScreen(hwnd,&screen);
    SendMessageW(hwnd,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(hwnd),MAKELPARAM(screen.x,screen.y));
    Expect(menus==1&&closed==1,"right-click menu Close remains a persistence action");
    CheckCanvasMenus(hwnd,host);
    widget.Stop();desktop_level::desktopPlacementAnchor.Reset();DestroyWindow(host);
    std::cout<<"DESKTOP_CLOSE_MENU_PASS noGlyph=1 noHitbox=1 menuClose=1\n";
    return 0;
}
}
namespace {
int DesktopCardHoverRegression(){
    const lume::widget::Limits limits{340,216,320,204,720,720};
    WidgetWindowPorts ports;unsigned paints=0;
    ports.glassScope=glass_scope::Notes;
    struct RestoreHoverStyle{~RestoreHoverStyle(){widget_hover::Set(glass_scope::Notes,nullptr);}} restoreHoverStyle;
    widget_hover::Set(glass_scope::Notes,nullptr);
    ports.draw=[&](WidgetCanvas& canvas,float w,float h){
        ++paints;
        // A feature's local offset and scale remain independent of the outer
        // body animation, as required by existing organizer/item layouts.
        canvas.Offset(w*.125f,h*.125f);canvas.Scale(.8f);
        canvas.Rounded({w*.4f,h*.4f,30,24},3,0xff2211,1);
        canvas.Scale(1);canvas.Offset(0,0);
    };
    NativeWidgetWindow widget(GetModuleHandleW(nullptr),L"Whole card hover isolated",limits,ports);
    auto p=lume::widget::Defaults(limits);p.enabled=true;p.solid=true;p.panelColor=0x2266aa;p.locked=true;p.placed=true;p.x=120;p.y=160;
    Expect(widget.Configure(p)&&widget.Start(),"start isolated hover widget");
    const HWND hwnd=widget.Handle();RECT placed{},size{};GetWindowRect(hwnd,&placed);GetClientRect(hwnd,&size);
    const auto same=[&]{RECT r{};GetWindowRect(hwnd,&r);const auto b=widget.PreferredBounds();return EqualRect(&r,&placed)&&
        b.x==p.x&&b.y==p.y&&b.width==p.width&&b.height==p.height;};
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=size.right;
    info.bmiHeader.biHeight=-size.bottom;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    const auto dc=CreateCompatibleDC(nullptr);void* bits=nullptr;
    const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    Expect(dc&&dib&&bits,"create private visual sample");const auto prev=SelectObject(dc,dib);
    const auto alphaAt=[&](int x,int y){
        SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
        return static_cast<const unsigned*>(bits)[static_cast<size_t>(y)*static_cast<size_t>(size.right)+static_cast<size_t>(x)]>>24;
    };
    const bool animate=hover_card::AnimationsEnabled();
    const int mid=size.bottom/2;
    // The original fixed hit body still occupies the 6% gap when the whole
    // visual panel is at its smaller idle scale.
    const auto idle=alphaAt(1,mid);
    Expect(animate?idle<=1:idle>=240,"idle material panel follows system hover animation preference");
    const int visibleGrowthSample=static_cast<int>(size.right*.022f);
    Expect(animate?alphaAt(visibleGrowthSample,mid)<=1:alphaAt(visibleGrowthSample,mid)>=240,"idle gap large enough for perceptible six-percent expansion");
    const auto center=MAKELPARAM(size.right/2,size.bottom/2);
    unsigned actualFrames=0;
    const auto advance=[&](DWORD ms){
        const auto deadline=GetTickCount64()+ms;
        do{
            MSG message{};
            while(PeekMessageW(&message,hwnd,WM_TIMER,WM_TIMER,PM_REMOVE)){
                if(message.wParam==hover_card::Timer)++actualFrames;
                DispatchMessageW(&message);
            }
            Sleep(1);
        }while(GetTickCount64()<deadline);
    };
    SendMessageW(hwnd,WM_MOUSEMOVE,0,center);
    const auto initialPaints=paints;
    for(int i=0;i<5;++i){advance(40);Expect(same(),"hover never resizes/moves native HWND or saved bounds");}
    Expect(alphaAt(1,mid)>=240,"hover expands the actual colored panel, not merely its text");
    Expect(!animate||(paints>initialPaints&&actualFrames>=3),"real refresh messages interpolate visible content");
    const auto settled=paints;const auto settledFrames=actualFrames;advance(65);
    Expect(paints==settled&&actualFrames<=settledFrames+1,"hover timer at rest does not paint another frame");
    // Real native pixels: setting 50 halves the original idle inset; zero
    // disables size animation and cannot leave a recurring hover timer.
    widget_hover::Settings half{50,100,300};widget_hover::Set(glass_scope::Notes,&half);
    SendMessageW(hwnd,WM_SETTINGCHANGE,0,0);SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
    advance(320);
    Expect(alphaAt(visibleGrowthSample,mid)>=240&&(!animate||alphaAt(1,mid)<=1),"half amplitude has a smaller actual idle inset");
    const auto opaqueWidth=[&]{
        SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
        unsigned n=0;for(int x=0;x<size.right;++x)if((static_cast<const unsigned*>(bits)[static_cast<size_t>(mid)*static_cast<size_t>(size.right)+static_cast<size_t>(x)]>>24)>=240)++n;return n;
    };
    const auto halfIdle=opaqueWidth();SendMessageW(hwnd,WM_MOUSEMOVE,0,center);
    std::vector<unsigned> samples{halfIdle};for(int i=0;i<5;++i){advance(24);samples.push_back(opaqueWidth());}
    advance(240);
    const auto halfFull=opaqueWidth();std::set<unsigned> distinct(samples.begin(),samples.end());
    Expect(!animate||(halfFull>halfIdle&&distinct.size()>=3&&samples.back()<halfFull),"300 ms hover has several real intermediate presentations from real refresh messages");
    widget_hover::Settings off{0,100,80};widget_hover::Set(glass_scope::Notes,&off);
    SendMessageW(hwnd,WM_SETTINGCHANGE,0,0);SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
    SendMessageW(hwnd,WM_MOUSEMOVE,0,center);SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
    const auto disabledPaints=paints;advance(40);
    Expect(alphaAt(1,mid)>=240&&paints==disabledPaints&&same(),"zero amplitude is full-size and does not animate or resize HWND");
    widget_hover::Set(glass_scope::Notes,nullptr);SendMessageW(hwnd,WM_SETTINGCHANGE,0,0);
    SendMessageW(hwnd,WM_MOUSEMOVE,0,center);
    SendMessageW(hwnd,WM_MOUSELEAVE,0,0);
    advance(20);
    ShowWindow(hwnd,SW_HIDE);
    const auto hiddenPaints=paints;advance(65);
    Expect(paints==hiddenPaints&&!IsWindowVisible(hwnd),"hidden or desktop transition kills hover work");
    MSG m{};bool timerPending=false;
    while(PeekMessageW(&m,hwnd,WM_TIMER,WM_TIMER,PM_REMOVE))if(m.wParam==hover_card::Timer)timerPending=true;
    // A previously posted WM_TIMER may survive KillTimer; the next interval
    // must not post any continuing hover timer.
    (void)timerPending;Sleep(40);
    while(PeekMessageW(&m,hwnd,WM_TIMER,WM_TIMER,PM_REMOVE))
        Expect(m.wParam!=hover_card::Timer,"no continuous hidden hover timer");
    SelectObject(dc,prev);DeleteObject(dib);DeleteDC(dc);widget.Stop();
    std::cout<<"DESKTOP_CARD_HOVER_PASS pane=1 fixedBounds=1 idleStopped=1 hiddenStopped=1 actualFrames="<<actualFrames<<" reduced="<<!animate<<"\n";
    return 0;
}
}
int main(int argc,char** argv){
    const auto initialAwareness=GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext());
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Expect(AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2),
        "shared widget tests use the shell's per-monitor DPI context");
    if(std::getenv("LUME_WIDGET_DRAG_TRACE"))
        std::cout<<"widget DPI awareness before="<<initialAwareness
            <<" after="<<GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext())<<'\n';
    const bool materialHit=argc==2&&std::string(argv[1])=="--material-hit";
    if(materialHit||(argc==2&&std::string(argv[1])=="--compatible-fallback")){
        if(!materialHit)Expect(!GetModuleHandleW(L"AyuGlass.dll"),"fallback probe starts without material DLL");
        const auto previous=GetThreadDesktop(GetCurrentThreadId());
        const auto name=L"LumeFallbackTest-"+std::to_wstring(GetCurrentProcessId());
        const auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        Expect(desktop&&SetThreadDesktop(desktop),"bind fallback probe to isolated desktop");
        Expect(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"fallback COM");
        window_layer::contextReader=[] { return window_layer::Context{}; };
        {
            lume::widget::Limits limits{220,160,220,160,220,160};
            WidgetWindowPorts ports;ports.materialBottomInset=[](float,float){return 20u;};ports.showCloseButton=false;
            bool menuOpened=false;
            ports.menu=[&](HWND,POINT,const auto& current){menuOpened=current.transparent;return 0u;};
            NativeWidgetWindow window(GetModuleHandleW(nullptr),L"Transparent fallback test",limits,ports);
            auto prefs=lume::widget::Defaults(limits);prefs.enabled=true;
            Expect(window.Configure(prefs)&&window.Start(),"real widget starts when capture backend is unavailable");
            for(int i=0;i<30;++i){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}Sleep(5);}
            if(!materialHit)Expect(window.MaterialState()==WidgetMaterialState::TransparentFallback&&!GetModuleHandleW(L"AyuGlass.dll"),"missing backend reports transparent fallback");
            RECT size{};GetClientRect(window.Handle(),&size);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth=size.right;info.bmiHeader.biHeight=-size.bottom;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
            void* bits=nullptr;const auto dc=CreateCompatibleDC(nullptr);const auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);const auto old=SelectObject(dc,dib);
            for(bool frosted:{false,true}){
                prefs.frosted=frosted;Expect(window.Configure(prefs)&&window.Paint(),"widget renders after changing glass type");
                SendMessageW(window.Handle(),WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
                const auto* pixels=static_cast<const unsigned*>(bits);
                Expect((pixels[(size.bottom/2)*size.right+size.right/2]>>24)==1,"blank widget body keeps only the hit-test alpha after failed capture");
                POINT center{size.right/2,size.bottom/2};
                ClientToScreen(window.Handle(),&center);
                Expect(SendMessageW(window.Handle(),WM_NCHITTEST,0,MAKELPARAM(center.x,center.y))==HTCLIENT,"blank widget body accepts mouse input");
                Expect((pixels[0]>>24)==0&&(pixels[(size.bottom-1)*size.right+size.right/2]>>24)==0,"fallback preserves rounded corners and the reserved bottom strip");
            }
            if(materialHit){
                const HWND hwnd=window.Handle();
                RECT before{},after{};GetWindowRect(hwnd,&before);
                const auto glassBounds=window.PreferredBounds();
                prefs=glassBounds;prefs.transparent=true;prefs.frosted=false;
                Expect(window.Configure(prefs)&&window.MaterialState()==WidgetMaterialState::Detached,"no glass backend is active for none");
                GetWindowRect(hwnd,&after);Expect(EqualRect(&before,&after),"switching material preserves widget placement");
                const POINT client{size.right/2,size.bottom/2};POINT point=client;ClientToScreen(hwnd,&point);
                const LPARAM here=MAKELPARAM(point.x,point.y),local=MAKELPARAM(client.x,client.y);
                Expect(WindowFromPoint(point)==hwnd,"Windows routes empty panel space to the widget");
                SendMessageW(hwnd,WM_MOUSEMOVE,0,local);
                SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);GdiFlush();
                const auto* pixels=static_cast<const unsigned*>(bits);
                Expect((pixels[client.y*size.right+client.x]>>24)==1&&(pixels[0]>>24)==0&&
                    (pixels[(size.bottom-1)*size.right+client.x]>>24)==0,"empty body stays visually clear on hover; corners and bottom strip remain open");
                SendMessageW(WindowFromPoint(point),WM_CONTEXTMENU,reinterpret_cast<WPARAM>(hwnd),here);
                Expect(menuOpened,"context menu opens on empty space with the current material");
                originalProcedure=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ObserveDrag)));
                SendMessageW(WindowFromPoint(point),WM_LBUTTONDOWN,MK_LBUTTON,local);
                SetWindowLongPtrW(hwnd,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(originalProcedure));
                Expect(dragCount==1&&dragPoint==here,"empty space starts a system drag at the pointer");
            }
            SelectObject(dc,old);DeleteObject(dib);DeleteDC(dc);window.Stop();
        }
        CoUninitialize();SetThreadDesktop(previous);CloseDesktop(desktop);
        if(materialHit)std::cout<<"MATERIAL_HIT_PASS geometry=unchanged bodyAlpha=1 menu=1 drag=1 glass=detached\n";
        else std::cout<<"COMPATIBLE_WIDGET_PASS missingCapture=verified bodyAlpha=1 hitTest=client cornersAndBottom=transparent\n";
        return 0;
    }
    Expect(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM");
    if(argc==2&&(std::string(argv[1])=="--canvas-show-desktop"||std::string(argv[1])=="--desktop-close-menu"||std::string(argv[1])=="--desktop-card-hover")){
        const bool closeMenu=std::string(argv[1])=="--desktop-close-menu";
        const bool hoverCard=std::string(argv[1])=="--desktop-card-hover";
        const auto name=L"LumeCanvasRecoveryTest-"+std::to_wstring(GetCurrentProcessId());
        const HDESK desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        Expect(desktop!=nullptr,"isolated Canvas recovery desktop");
        int result=1;
        std::thread run([&]{
            Expect(SetThreadDesktop(desktop)!=FALSE,"bind Canvas recovery thread to isolated desktop");
            Expect(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"Canvas recovery COM");
            window_layer::contextReader=[] {return window_layer::Context{};};
            result=hoverCard?DesktopCardHoverRegression():closeMenu?DesktopCloseMenuRegression():CanvasShowDesktopRegression();
            window_layer::contextReader={};CoUninitialize();
        });
        run.join();CloseDesktop(desktop);CoUninitialize();return result;
    }
    if(argc==2&&std::string(argv[1])=="--desktop-level"){
        const auto name=L"LumeWidgetLayerTest-"+std::to_wstring(GetCurrentProcessId());
        HDESK desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);Expect(desktop!=nullptr,"isolated layer desktop");
        int result=1;std::thread run([&]{Expect(SetThreadDesktop(desktop)!=FALSE,"bind isolated layer desktop");
            CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
            window_layer::contextReader=[] { return window_layer::Context{}; };
            const auto scenario=[](const char* name,auto test){
                std::cerr<<"layer phase="<<name<<" begin\n";
                const int code=test();std::cerr<<"layer phase="<<name<<" result="<<code<<'\n';return code;
            };
            result=scenario("desktop",DesktopLevelRegression);
            result|=scenario("placement-refusal",PlacementRefusalRegression);
            result|=scenario("glass-pair",GlassPairRegression);
            result|=scenario("manager-ceiling",ManagerCeilingRegression);
            result|=scenario("deselect",DeselectRegression);
            result|=scenario("bands",BandRegression);
            result|=scenario("split-hit",SplitHitRegression);
            window_layer::contextReader={};std::cerr<<"layer phase=com-shutdown begin\n";CoUninitialize();
            std::cerr<<"layer phase=com-shutdown complete\n";});
        run.join();CloseDesktop(desktop);CoUninitialize();
        if(!result)std::cout<<"desktop level regression passed\n";
        return result;
    }
    if(argc==3&&std::string(argv[1])=="--capture-presentation"){
        const int result=widget_presentation_capture::Run(argv[2]);CoUninitialize();return result;
    }
    if(argc==2&&(std::string(argv[1])=="--snap-dedup"||std::string(argv[1])=="--snap-handoff")){
        const int result=SnapRegression(std::string(argv[1])=="--snap-handoff");CoUninitialize();return result;
    }
    if(argc==2&&std::string(argv[1])=="--snap-release"){
        const int result=SnapReleaseRegression();CoUninitialize();return result;
    }
    if(argc==2&&std::string(argv[1])=="--snap-system-release"){
        const int horizontal=SystemMoveReleaseRegression(true);
        const int vertical=SystemMoveReleaseRegression(false);
        CoUninitialize();return horizontal||vertical;
    }
    if(argc==2&&std::string(argv[1])=="--snap-dpi-anchor"){
        const int result=DpiDragAnchorRegression();CoUninitialize();return result;
    }
    Expect(argc==1,"Usage: lume-native-widget-window-test [--snap-dedup|--snap-handoff|--snap-release|--snap-system-release|--snap-dpi-anchor|--capture-presentation <directory>]");
    Expect(SnapRegression(false)==0&&SnapRegression(true)==0,"snap redraw and interaction handoff regressions");
    // Use the production OS material selection; Win10 cannot exercise Win11 capture.
    lume::edition::Load();
    const bool nativeGpu = !lume::edition::DrawnGlass(true);
    HMODULE glass=LoadLibraryW(L"AyuGlass.dll");Expect(glass!=nullptr,"shared glass library");
    auto address=GetProcAddress(glass,"LumeMaterialStatistics");LumeMaterialStatisticsFn statistics=nullptr;
    std::memcpy(&statistics,&address,sizeof(statistics));Expect(statistics!=nullptr,"statistics export");
    const auto stats=[&]{LumeMaterialStatisticsData s{};s.size=sizeof(s);Expect(statistics(&s)!=0,"material statistics");return s;};
    {
        const lume::widget::Limits limits{340,216,320,204,720,720};
        unsigned actions=0,events=0,panelRequests=0,inputEvents=0,geometryEvents=0,paints=0;
        WidgetWindowPorts ports;
        ports.draw=[&](WidgetCanvas& c,float,float){++paints;c.Text(L"CPU",{20,20,100,20},12);};
        ports.action=[&](WidgetAction action,const auto&){if(action==WidgetAction::Close)++actions;};
        ports.event=[&](HWND,UINT message,WPARAM,LPARAM)->std::optional<LRESULT>{
            if(message==WM_TIMER){++events;return 71;}
            if(message==WM_LBUTTONDBLCLK||message==WM_CONTEXTMENU||message==WM_COMMAND) {
                ++inputEvents;return 72;
            }
            if(message==WM_SIZE||message==WM_MOVE||message==WM_DPICHANGED)++geometryEvents;
            return {};
        };
        ports.panels=[&](float,float){
            ++panelRequests;return std::vector<LumeMaterialPanel>{{20,40,100,40,8},{20,90,100,40,8}};
        };
        NativeWidgetWindow first(GetModuleHandleW(nullptr),L"Performance verification",limits,ports);
        Expect(!ports.showCloseButton,"default widget has no upper-right close button");
        ports.materialBottomInset=[](float,float){return 36u;};
        NativeWidgetWindow second(GetModuleHandleW(nullptr),L"Shared material verification",limits,ports);
        Expect(!first.Handle()&&stats().users==0,"no resources before enable");
        auto p=lume::widget::Defaults(limits);p.placed=true;p.x=60;p.y=80;p.frosted=true; // Frosted now uses the same translucent CPU pane on both Windows versions.
        Expect(first.Configure(p)&&first.Start(),"first native window starts");
        p.x=460;
        Expect(second.Configure(p)&&second.Start(),"second native window starts");
        const auto beforeMaterialReady=paints;
        SendMessageW(second.Handle(),LumeMaterialStatusChangedMessage,0,0);
        Expect(paints==beforeMaterialReady+1,"material readiness refreshes the layered foreground");
        auto shared=stats();
        if(nativeGpu) Expect(shared.users==2&&shared.devices==1,"two frosted material leases share one GPU device");
        else Expect(shared.users==0&&shared.devices==0,"compatible frosted widgets use the existing drawn material");
        if(nativeGpu) Expect(panelRequests>=2,"business panels are passed through the common material lease");
        Expect(SendMessageW(first.Handle(),WM_TIMER,123,0)==71&&events==1,"business events remain feature owned");
        Expect(SendMessageW(first.Handle(),WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(50,80))==72&&inputEvents==1,
               "double click reaches feature instead of being lost in shared window");
        Expect((GetClassLongPtrW(first.Handle(),GCL_STYLE)&CS_DBLCLKS)!=0,
               "native window class requests actual double click messages");
        Expect(SendMessageW(first.Handle(),WM_CONTEXTMENU,0,MAKELPARAM(50,80))==72&&
               SendMessageW(first.Handle(),WM_COMMAND,123,0)==72&&inputEvents==3,
               "feature context menu and editor commands are routed");
        Expect(geometryEvents>0,"feature observes actual geometry changes");
        auto withoutClose=second.Bounds();withoutClose.locked=true;
        Expect(second.Configure(withoutClose),"configure feature with its own close interaction");
        const int closeX=MulDiv(withoutClose.width-16,static_cast<int>(GetDpiForWindow(second.Handle())),96);
        const int closeY=MulDiv(12,static_cast<int>(GetDpiForWindow(second.Handle())),96);
        SendMessageW(second.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(closeX,closeY));
        SendMessageW(second.Handle(),WM_LBUTTONUP,0,MAKELPARAM(closeX,closeY));
        Expect(actions==0,"hidden shared close button has no leftover active hitbox");
        Expect(first.Bounds().width==340&&first.Bounds().height==216,"original DIP dimensions");
        Expect(widget_snap::Compatible(first.Handle())&&widget_snap::Compatible(second.Handle()),
               "all shared widgets participate in the shared snap protocol");
        RECT neighbor{},moving{};GetWindowRect(second.Handle(),&neighbor);GetWindowRect(first.Handle(),&moving);
        const auto width=moving.right-moving.left,height=moving.bottom-moving.top;
        moving={neighbor.left-width-7,neighbor.top,neighbor.left-7,neighbor.top+height};
        widget_snap::BeginInteraction(first.Handle());
        SendMessageW(first.Handle(),WM_MOVING,0,reinterpret_cast<LPARAM>(&moving));
        Expect(moving.right==neighbor.left-8&&moving.top==neighbor.top,
               "shared widgets actively snap to neighbors using the original eight pixel gap");
        MSG pending{};
        while(PeekMessageW(&pending,nullptr,0,0,PM_REMOVE)){TranslateMessage(&pending);DispatchMessageW(&pending);}
        Expect(GetPropW(first.Handle(),widget_snap::ActiveEdges)&&GetPropW(second.Handle(),widget_snap::ActiveEdges),
               "both aligned shared widgets expose their guide edges");
        SendMessageW(first.Handle(),WM_EXITSIZEMOVE,0,0);
        originalProcedure=reinterpret_cast<WNDPROC>(SetWindowLongPtrW(first.Handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(ObserveDrag)));
        POINT expected{40,50};Expect(ClientToScreen(first.Handle(),&expected)!=FALSE,"screen coordinates");
        SendMessageW(first.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(40,50));
        Expect(dragCount==1&&dragPoint==MAKELPARAM(expected.x,expected.y),"drag must pass screen coordinates to nonclient message");
        auto locked=first.Bounds();locked.locked=true;Expect(first.Configure(locked),"lock window");
        SendMessageW(first.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(40,50));
        Expect(dragCount==1,"locked window cannot start dragging");
        SetWindowLongPtrW(first.Handle(),GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(originalProcedure));
        SendMessageW(first.Handle(),WM_CLOSE,0,0);Expect(actions==1,"close dispatches persistence action");
        first.Stop();Expect(!first.Handle()&&second.Handle()&&stats().users==(nativeGpu?1u:0u),"closing one does not close the other");
        Expect(second.Paint(),"remaining widget still draws");
        second.Stop();
        shared=stats();
        Expect(material_test::Released(statistics,shared,[](DWORD delay){
            const auto end=GetTickCount64()+delay;
            do{MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}Sleep(1);}while(GetTickCount64()<end);
        }),"last lease asynchronously releases shared resources");
        for(int i=0;i<3;++i){Expect(first.Start(),"restart");first.Stop();}
        Expect(stats().users==0,"repeated lifecycle releases leases");
        p.frosted=false;
        Expect(first.Configure(p)&&first.Start()&&first.Paint(),"transparent liquid widget still draws");
        Expect(stats().users==0,"transparent liquid widget holds no GPU material lease");
        first.Stop();
    }
    FreeLibrary(glass);CoUninitialize();
    std::cout<<"native widget shared material lifecycle passed\n";
}



