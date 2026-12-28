#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/widget_ui/visual_frame_timer.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cmath>
#include <initializer_list>

using lume::platform::windows::FrameClock;

namespace {
std::atomic<int> frames{0};
std::atomic<HWND> target{nullptr};
FrameClock* frameClockRef = nullptr;
lume::platform::windows::VisualFrameTimer* visualTimerRef=nullptr;
constexpr UINT_PTR VisualTestTimer=0x6c21;
bool slowFrame=false,queuedDuringPaint=false;
bool CheckSyntheticCadence(){
    // Exercise the exact production dispatch gate using virtual display
    // periods, without pretending these virtual rates are physical displays.
    const double hzValues[]{59.94,60,75,90,100,120,144,155,165,180,239.76,240,360,480,540};
    for(double hz:hzValues){
        const int ticks=static_cast<int>(std::ceil(hz*2));
        const double period=1.0/hz;
        for(double renderMs:{1.0,5.0,11.0,24.0}){
            lume::platform::windows::FrameDispatchGate gate;
            double finished=-1;int count=0;
            for(int n=0;n<ticks;++n){
                double t=n*period;
                if(finished>=0&&t+1e-10>=finished){gate.Complete();finished=-1;}
                if(gate.TryAcquire()){++count;finished=t+renderMs/1000.0;}
            }
            const int stride=static_cast<int>(std::ceil(renderMs/1000.0/period-1e-10));
            const int expected=(ticks+stride-1)/stride;
            if(count!=expected){std::fprintf(stderr,"FAIL %.2fHz %.1fms: %d expected %d\n",hz,renderMs,count,expected);return false;}
        }
        std::printf("PASS virtual %.2f Hz: every available refresh, bounded slow frames\n",hz);
    }
    constexpr double varying[]{.0167,.0099,.00645,.00417,.00833,.0133,.0111,.007};
    for(double paint:{.001,.018}){
        lume::platform::windows::FrameDispatchGate gate;
        double now=0,until=-1;int accepted=0,missed=0;
        for(int n=0;n<800;++n){
            now+=varying[n%8];
            if(until>=0&&now>=until){gate.Complete();until=-1;}
            const bool available=until<0;
            const bool acquired=gate.TryAcquire();
            if(acquired!=available)return false;
            if(acquired){++accepted;until=now+paint;}else ++missed;
        }
        if((paint<.002&&(accepted!=800||missed))||(paint>.01&&(!accepted||!missed)))return false;
    }
    std::printf("PASS nonuniform variable refresh signals and bounded slow paint\n");
    return true;
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if(message==WM_TIMER&&w==VisualTestTimer&&visualTimerRef){
        const auto done=visualTimerRef->FinishFrame();
        if(visualTimerRef->Active()&&window==target.load())++frames;
        return 0;
    }
    if (message == WM_APP + 1) {
        if(slowFrame){
            // Deliberately hold the dispatch gate through a real slow paint.
            // Even multiple hardware refreshes may not queue another frame.
            Sleep(45);
            MSG next{};
            if(PeekMessageW(&next,window,WM_APP+1,WM_APP+1,PM_NOREMOVE))queuedDuringPaint=true;
        }
        if (frameClockRef) frameClockRef->Consumed();
        if (window == target.load()) ++frames;
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

HWND Make() {
    return CreateWindowExW(0, L"LumeFrameClockTest", L"", 0, 0, 0, 0, 0,
                           HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void Pump(int milliseconds) {
    const DWORD end = GetTickCount() + static_cast<DWORD>(milliseconds);
    MSG message;
    while (GetTickCount() < end) {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(1);
    }
}

bool ExpectFrames(const char* stage, HWND window, int milliseconds) {
    target = window;
    frames = 0;
    Pump(milliseconds);
    const int seen = frames.load();
    std::printf("%s: frames=%d\n", stage, seen);
    return seen > 0;
}
}  // namespace

int main() {
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = Procedure;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"LumeFrameClockTest";
    if (!RegisterClassW(&windowClass)) return 2;

    FrameClock frameClock;
    frameClockRef = &frameClock;
    int failures = CheckSyntheticCadence()?0:1;
    HWND first = Make();
    if (!first) return 2;
    frameClock.Start(first, WM_APP + 1);
    if (!ExpectFrames("initial", first, 250)) ++failures;

    // Leave a frame message queued, then stop and destroy the old target. The
    // destroyed window can never consume it; Start must not inherit that latch.
    Sleep(40);
    frameClock.Pause();
    DestroyWindow(first);
    HWND second = Make();
    if (!second) return 2;
    frameClock.Start(second, WM_APP + 1);
    if (!ExpectFrames("restart after destroyed target", second, 300)) ++failures;

    // Retarget while the clock is already running. The old window may already
    // have a frame in flight; the new target must still receive frames.
    HWND third = Make();
    if (!third) return 2;
    target = third;
    frameClock.Start(third, WM_APP + 1);
    if (!ExpectFrames("retarget while running", third, 300)) ++failures;

    // Pause and start the same live target again.
    frameClock.Pause();
    frameClock.Start(third, WM_APP + 1);
    if (!ExpectFrames("restart same target", third, 300)) ++failures;

    slowFrame=true;queuedDuringPaint=false;
    if(!ExpectFrames("real slow paint (no queued backlog)",third,350)||queuedDuringPaint)++failures;
    slowFrame=false;
    // Destroy an active target without an explicit pause (unexpected HWND
    // teardown). Its frame worker must park and still be reusable.
    DestroyWindow(third);Pump(100);
    if(frameClock.Running()){std::fprintf(stderr,"FAIL dead HWND still running\n");++failures;}
    frameClock.Start(second,WM_APP+1);
    if(!ExpectFrames("restart after unexpected destruction",second,200))++failures;
    frameClock.Pause();
    lume::platform::windows::VisualFrameTimer visualTimer;
    visualTimerRef=&visualTimer;
    if(!visualTimer.Start(second,VisualTestTimer)||!ExpectFrames("visual timer native identifier",second,200))++failures;
    visualTimer.Stop();Pump(35);frames=0;Pump(70);
    if(frames.load()!=0){std::fprintf(stderr,"FAIL idle visual timer\n");++failures;}
    visualTimerRef=nullptr;
    DestroyWindow(second);
    if (failures) std::fprintf(stderr, "FAIL: %d frame-clock lifecycle stage(s) stalled\n", failures);
    return failures ? 1 : 0;
}

