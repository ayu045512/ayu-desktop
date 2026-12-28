#include "platform/windows/control_center/classic_tray.h"
#include "apps/shell/dock_session.h"
#include "apps/shell/taskbar_session.h"
#include "platform/windows/taskbar/taskbar_visibility.h"
#include <filesystem>
#include "platform/windows/application_tray.h"
#include "core/taskbar/edition_lock.h"
// Runs the entire scenario process (including material worker threads) on an
// isolated desktop. No input-desktop switch or running Lume is involved.
#include "platform/windows/dock/dock_window.h"
#include "platform/windows/edition.h"
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/dock/dock_desktop_layer.h"
#include "platform/windows/taskbar/foreground_windows.h"
#include "platform/windows/control_center/tray_handoff.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include <objbase.h>
#include <commctrl.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace lume::platform::windows;
using lume::dock::Item;
using lume::dock::Kind;
namespace {
char* checkpoint=nullptr;
void Check(bool ok, const char* why) {
    if(checkpoint)strncpy_s(checkpoint,512,why,_TRUNCATE);
    if (!ok) { std::fprintf(stderr, "FAIL: %s (Win32=%lu)\n", why, GetLastError()); std::fflush(stderr); std::exit(1); }
}
LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_APP + 1 || message == WM_CLOSE) { DestroyWindow(window); PostQuitMessage(0); return 0; }
    return DefWindowProcW(window, message, w, l);
}
HWND Window(const wchar_t* name, const RECT& bounds, DWORD style = WS_POPUP, HWND owner = nullptr) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = Procedure; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = name;
    Check(RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS, "register fixture class");
    HWND window = CreateWindowExW(0, name, name, style, bounds.left, bounds.top,
        bounds.right - bounds.left, bounds.bottom - bounds.top, owner, nullptr, wc.hInstance, nullptr);
    Check(window != nullptr, "create fixture window");
    return window;
}
void Pump(DWORD milliseconds = 0) {
    const auto end = GetTickCount64() + milliseconds;
    do {
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        if (milliseconds) Sleep(2);
    } while (GetTickCount64() < end);
}
template<class Predicate> bool WaitFor(Predicate predicate, DWORD timeout = 1500) {
    const auto end = GetTickCount64() + timeout;
    do { Pump(5); if (predicate()) return true; } while (GetTickCount64() < end);
    return predicate();
}
std::wstring DesktopName() {
    wchar_t name[256]{}; DWORD bytes = 0;
    Check(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof(name), &bytes),
          "read isolated desktop name");
    return std::wstring(L"WinSta0\\") + name;
}
struct Child {
    PROCESS_INFORMATION process{};
    HANDLE job = nullptr;
    Child(const wchar_t* mode, const std::wstring& desktop) {
        wchar_t executable[32768]{};
        Check(GetModuleFileNameW(nullptr, executable, 32768) != 0, "find fixture executable");
        std::wstring command = std::wstring(L"\"") + executable + L"\" " + mode;
        STARTUPINFOW startup{}; startup.cb = sizeof(startup); startup.lpDesktop = const_cast<wchar_t*>(desktop.c_str());
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        job = CreateJobObjectW(nullptr, nullptr);
        Check(job != nullptr, "create fixture lifetime job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        Check(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "bound fixture lifetime");
        Check(CreateProcessW(executable, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
            nullptr, nullptr, &startup, &process), "start isolated fixture process");
        Check(AssignProcessToJobObject(job, process.hProcess), "assign fixture lifetime job");
        Check(ResumeThread(process.hThread) != static_cast<DWORD>(-1), "resume fixture process");
    }
    ~Child() {
        if (job) CloseHandle(job);
        if (process.hThread) CloseHandle(process.hThread);
        if (process.hProcess) { WaitForSingleObject(process.hProcess, 1000); CloseHandle(process.hProcess); }
    }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
};
int HandoffRecoveryScenario() {
    const auto CaptureOverlayShape=[](const wchar_t* exe,const RECT& bounds,const RECT& monitor,DWORD style){return capture_overlay::Shape(exe,bounds,monitor,style);};
    const RECT clipMonitor{0,0,1920,1080},clipDialog{20,20,560,380};
    Check(CaptureOverlayShape(L"ScreenClippingHost.exe",clipMonitor,clipMonitor,WS_POPUP)&&
        CaptureOverlayShape(L"SnippingTool.exe",clipMonitor,clipMonitor,WS_POPUP)&&
        !CaptureOverlayShape(L"SnippingTool.exe",clipDialog,clipMonitor,WS_POPUP)&&
        !CaptureOverlayShape(L"SnippingTool.exe",clipMonitor,clipMonitor,WS_OVERLAPPEDWINDOW)&&
        !capture_overlay::Shape(L"StartMenuExperienceHost.exe",clipMonitor,clipMonitor,WS_POPUP)&&
        capture_overlay::Shape(L"Weixin.exe",clipMonitor,clipMonitor,0x96000000,WS_EX_TOPMOST,L"Qt51514QWindowIcon")&&
        capture_overlay::Shape(L"QQ.exe",clipMonitor,clipMonitor,WS_POPUP,WS_EX_TOPMOST,L"Qt51514QWindowIcon")&&
        capture_overlay::Shape(L"Snipaste.exe",clipMonitor,clipMonitor,WS_POPUP,WS_EX_TOPMOST)&&
        !capture_overlay::Shape(L"Weixin.exe",clipMonitor,clipMonitor,WS_POPUP,0,L"Qt51514QWindowIcon")&&
        !capture_overlay::Shape(L"Weixin.exe",clipMonitor,clipMonitor,WS_POPUP,WS_EX_TOPMOST,L"NormalPlayer")&&
        !capture_overlay::Shape(L"Game.exe",clipMonitor,clipMonitor,WS_POPUP,WS_EX_TOPMOST,L"UnityWndClass"),
        "only a genuine clipping overlay preserves the pre-capture owner");
    using lume::taskbar::DockOwner;
    using foreground_windows::NativeHandoff;
    const auto monitor=MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{sizeof(info)};
    Check(GetMonitorInfoW(monitor,&info)!=FALSE,"read isolated monitor bounds");
    const auto desktop=Window(L"FixtureHandoffDesk",info.rcMonitor,WS_POPUP|WS_VISIBLE);
    Window(L"SHELLDLL_DefView",{0,0,1,1},WS_CHILD,desktop);
    desktop_level::MarkFixtureDesktopHost(desktop);
    const auto max=Window(L"FixtureHandoffMax",info.rcWork,WS_OVERLAPPEDWINDOW|WS_VISIBLE|WS_MAXIMIZE);
    const auto tray=Window(L"Shell_TrayWnd",{info.rcMonitor.left,info.rcMonitor.bottom-40,info.rcMonitor.right,info.rcMonitor.bottom},WS_POPUP|WS_VISIBLE);
    const RECT smallBounds{info.rcWork.left+40,info.rcWork.top+40,info.rcWork.left+430,info.rcWork.top+300};
    const auto smallApp=Window(L"FixtureHandoffSmall",smallBounds,WS_OVERLAPPEDWINDOW|WS_VISIBLE);
    Check(NativeHandoff(smallApp,true,DockOwner::Dock)==DockOwner::Windows,"native taskbar stays with still-visible maximized background");
    Check(NativeHandoff(tray,true,DockOwner::Windows)==DockOwner::Windows,"native taskbar focus does not interrupt maximized application");
    Check(NativeHandoff(nullptr,true,DockOwner::Windows)==DockOwner::Windows,"transient missing focus protects visible maximized app");
    // The real input assistant can briefly own focus with a screen-sized,
    // unowned layered tool window after the taskbar minimizes Chrome.
    RECT toolBounds=info.rcMonitor; InflateRect(&toolBounds,-1,-1);
    const auto assistant=Window(L"FixtureHandoffInputAssistant",toolBounds,WS_POPUP|WS_VISIBLE);
    SetWindowLongPtrW(assistant,GWL_EXSTYLE,WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_TOPMOST);
    SetLayeredWindowAttributes(assistant,0,255,LWA_ALPHA);
    Check(NativeHandoff(assistant,true,DockOwner::Dock)==DockOwner::Windows,
          "input assistant focus preserves the real maximized background");
    ShowWindow(max,SW_MINIMIZE);
    Check(IsIconic(max)!=FALSE,"last maximal app is minimized");
    Check(NativeHandoff(assistant,true,DockOwner::Windows)==DockOwner::Dock,
          "screen-sized input assistant must not keep Windows taskbar after last app minimizes");
    SetWindowPos(assistant,HWND_TOPMOST,info.rcMonitor.left,info.rcMonitor.top,
                 info.rcMonitor.right-info.rcMonitor.left,info.rcMonitor.bottom-info.rcMonitor.top,
                 SWP_NOACTIVATE|SWP_FRAMECHANGED);
    Check(NativeHandoff(assistant,true,DockOwner::Windows)==DockOwner::Dock,
          "exact-monitor tool overlay is not a fullscreen application");
    Check(NativeHandoff(assistant,false,DockOwner::Windows)==DockOwner::Dock,
          "hidden-taskbar preference also ignores exact-monitor tool overlay");
    SetWindowLongPtrW(assistant,GWL_EXSTYLE,WS_EX_TOOLWINDOW|WS_EX_APPWINDOW);
    Check(NativeHandoff(assistant,true,DockOwner::Dock)==DockOwner::Fullscreen,
          "explicit taskbar application identity retains real fullscreen");
    DestroyWindow(assistant);
    Check(NativeHandoff(tray,true,DockOwner::Windows)==DockOwner::Dock,"taskbar foreground after minimize recovers large Dock without desktop click");
    Check(NativeHandoff(max,true,DockOwner::Windows)==DockOwner::Dock,"stale minimized foreground recovers Dock");
    Check(NativeHandoff(nullptr,true,DockOwner::Windows)==DockOwner::Dock,"null foreground recovers Dock once maximized window is gone");
    const auto fullscreen=Window(L"UnityWndClass",info.rcMonitor,WS_POPUP|WS_VISIBLE);
    Check(NativeHandoff(fullscreen,true,DockOwner::Dock)==DockOwner::Fullscreen,"direct fullscreen protects game");
    Check(NativeHandoff(tray,true,DockOwner::Fullscreen)==DockOwner::Fullscreen,"transient shell focus preserves visible fullscreen game");
    Check(NativeHandoff(nullptr,false,DockOwner::Fullscreen)==DockOwner::Fullscreen,"hidden-taskbar preference also protects visible fullscreen during focus gap");
    // A small foreground app must not reveal Explorer just because a
    // maximized window is visible in the inventory BELOW the fullscreen game.
    ShowWindow(max,SW_RESTORE);ShowWindow(max,SW_MAXIMIZE);
    constexpr UINT zorder=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
    SetWindowPos(fullscreen,HWND_TOP,0,0,0,0,zorder);
    SetWindowPos(smallApp,HWND_TOP,0,0,0,0,zorder);
    Check(NativeHandoff(smallApp,true,DockOwner::Fullscreen)==DockOwner::Fullscreen,
          "small foreground window over fullscreen game keeps native taskbar hidden even with maximized app below");
    Check(NativeHandoff(smallApp,false,DockOwner::Fullscreen)==DockOwner::Fullscreen,
          "hidden-taskbar mode still protects the fullscreen background");
    SetWindowPos(max,HWND_TOP,0,0,0,0,zorder);
    SetWindowPos(smallApp,HWND_TOP,0,0,0,0,zorder);
    Check(NativeHandoff(smallApp,true,DockOwner::Fullscreen)==DockOwner::Windows,
          "ordinary maximized window above game still keeps native taskbar");
    Check(NativeHandoff(max,true,DockOwner::Fullscreen)==DockOwner::Windows,
          "foreground maximized ordinary window retains native taskbar");
    ShowWindow(max,SW_MINIMIZE);
    ShowWindow(fullscreen,SW_MINIMIZE);
    Check(NativeHandoff(tray,false,DockOwner::Fullscreen)==DockOwner::Dock,"minimized game releases ownership");
    control_center::tray_handoff::Start(tray);
    Check(NativeHandoff(tray,true,DockOwner::Windows)==DockOwner::Windows,"active tray-menu handoff does not switch under pointer");
    control_center::tray_handoff::Stop(tray);
    Check(NativeHandoff(tray,true,DockOwner::Windows)==DockOwner::Dock,"finished tray-menu handoff reconciles ownership");
    Check(NativeHandoff(desktop,true,DockOwner::Windows)==DockOwner::Dock,"true desktop always takes ownership");
    DestroyWindow(fullscreen);DestroyWindow(smallApp);DestroyWindow(tray);DestroyWindow(max);DestroyWindow(desktop);
    std::puts("PASS transient foreground recovery: minimize, shell focus, missing HWND, background maximize, fullscreen and tray menus");
    return 0;
}
void BelowApplication(const DockWindow& dock, HWND app, const char* context) {
    Check(dock.LayersVisible(), "both native layers stay available");
    Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),"ordinary applications cover Dock without hiding its windows");
    Check(desktop_level::Above(app, dock.Handle()), context);
    Check(desktop_level::Above(app, dock.BarHandle()), "bar remains below application");
    Check(desktop_level::Above(dock.Handle(), dock.BarHandle()), "icons remain above bar");
    Check(!(GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST), "icons never become topmost");
    Check(!(GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TOPMOST), "bar never becomes topmost");
}
HWND Surface(HWND owner) {
    struct Search { HWND owner, surface; } search{owner, nullptr};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& s = *reinterpret_cast<Search*>(data);
        if (GetPropW(window, L"LumeGlassSurfaceOwner") == s.owner) { s.surface = window; return FALSE; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.surface;
}
struct IdleOrder {
    HWND icons, bar;
    unsigned changes = 0, inversions = 0, iconChanges = 0, barChanges = 0;
    static LRESULT CALLBACK Observe(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        const LRESULT result = DefSubclassProc(window, message, w, l);
        if (message == WM_WINDOWPOSCHANGED) {
            auto& self = *reinterpret_cast<IdleOrder*>(data);
            ++self.changes;
            if(window==self.icons)++self.iconChanges;
            if(window==self.bar)++self.barChanges;
            const HWND glass = Surface(self.bar);
            if (desktop_level::Above(self.bar, self.icons) ||
                (glass && IsWindowVisible(glass) && desktop_level::Above(glass, self.icons))) {
                ++self.inversions;
                if (self.inversions <= 6) {
                    const auto* p = reinterpret_cast<WINDOWPOS*>(l);
                    wchar_t after[80]{};
                    GetClassNameW(p->hwndInsertAfter, after, 80);
                    std::printf("inversion: changed=%s flags=%x after=%p barAbove=%d glassAbove=%d\n",
                        window == self.icons ? "icons" : "bar", p->flags, p->hwndInsertAfter,
                        desktop_level::Above(self.bar, self.icons), desktop_level::Above(glass, self.icons));
                    std::wprintf(L"  anchor=%ls\n", after);
                }
            }
        }
        return result;
    }
};
int LiveIdle(bool fixture, bool frosted = false) {
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "initialize idle probe COM");
    const HWND previousForeground = GetForegroundWindow();
    MONITORINFO info{}; info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    const HWND host = fixture ? Window(L"LumeProbeIdleDesktop", info.rcWork) : desktop_level::Host();
    const HWND view = fixture ? Window(L"SHELLDLL_DefView", {0, 0, 1, 1}, WS_CHILD, host) : nullptr;
    if(fixture)desktop_level::MarkFixtureDesktopHost(host);
    if (fixture) { ShowWindow(host, SW_SHOW); SetForegroundWindow(host); }
    Check(WaitFor([&] { return desktop_level::IsDesktopForegroundWindow(GetForegroundWindow(), host); }, fixture ? 30000 : 0),
        "activate desktop before starting live idle probe");
    desktop_level::Watcher watcher;
    Check(watcher.Start(GetModuleHandleW(nullptr)), "start idle desktop watcher");
    desktop_level::Watcher::ForegroundChanged(host);
    DockWindow dock(GetModuleHandleW(nullptr), {});
    Check(dock.Show({{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Lume, {}, "Lume", false}}, frosted), "show idle Dock");
    const bool ready = WaitFor([&] { auto glass = Surface(dock.BarHandle()); return glass && IsWindowVisible(glass); }, 5000);
    if (!ready) {
        std::printf("idle startup: material=%d iconsVisible=%d barVisible=%d desktop=%d\n",
            static_cast<int>(dock.MaterialState()), IsWindowVisible(dock.Handle()), IsWindowVisible(dock.BarHandle()),
            desktop_level::DesktopForeground(host));
        EnumWindows([](HWND w, LPARAM) -> BOOL {
            if (!IsWindowVisible(w)) return TRUE;
            wchar_t name[128]{}; GetClassNameW(w, name, 128);
            std::wprintf(L"visible: %ls zoomed=%d\n", name, IsZoomed(w)); return TRUE;
        }, 0);
    }
    Check(ready, "idle glass becomes visible");
    Pump(500);
    IdleOrder order{dock.Handle(), dock.BarHandle()};
    SetWindowSubclass(order.icons, IdleOrder::Observe, 1, reinterpret_cast<DWORD_PTR>(&order));
    SetWindowSubclass(order.bar, IdleOrder::Observe, 1, reinterpret_cast<DWORD_PTR>(&order));
    unsigned samples = 0, unstable = 0;
    const auto until = GetTickCount64() + 8000;
    do {
        Pump(5);
        ++samples;
        const HWND glass = Surface(order.bar);
        if (!IsWindowVisible(order.icons) || !IsWindowVisible(order.bar) || !IsWindowVisible(glass) ||
            !desktop_level::Above(order.icons, order.bar) || !desktop_level::Above(order.bar, glass)) ++unstable;
    } while (GetTickCount64() < until);
    RemoveWindowSubclass(order.icons, IdleOrder::Observe, 1);
    RemoveWindowSubclass(order.bar, IdleOrder::Observe, 1);
    std::printf("idle Dock: frosted=%d window changes=%u transient inversions=%u samples=%u unstable=%u\n",
        frosted, order.changes, order.inversions, samples, unstable);
    watcher.Stop(); dock.Stop();
    if (fixture) { DestroyWindow(view); DestroyWindow(host); if (IsWindow(previousForeground)) SetForegroundWindow(previousForeground); }
    CoUninitialize();
    Check(order.inversions == 0, "idle restacking never places material above icons");
    Check(unstable == 0, "live material and icons remain visible and ordered while idle");
    return 0;
}
// Explicit live probe for the material renderer; inactive isolated desktops
// cannot reliably produce WGC frames. No Explorer or existing app is moved.
int LiveMaterial() {
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "initialize live probe COM");
    MONITORINFO info{}; info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info);
    RECT bounds{info.rcWork.left, info.rcWork.top, info.rcWork.left + 100, info.rcWork.top + 100};
    HWND manager = Window(L"LumeProbeLiveApplication", bounds);
    SetWindowPos(manager, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const std::vector<Item> items{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Lume, {}, "Lume", false}};
    DockWindow dock(GetModuleHandleW(nullptr), {});
    Check(dock.Show(items, true), "show live material Dock");
    Check(WaitFor([&] {
        HWND surface = Surface(dock.BarHandle());
        return surface && IsWindowVisible(surface) && dock.MaterialState() == WidgetMaterialState::Ready;
    }, 5000), "live real material becomes ready and visible");
    unsigned samples = 0;
    for (int cycle = 0; cycle < 30; ++cycle) {
        const HWND foreground = GetForegroundWindow();
        if (cycle % 3 == 0) {
            ShowWindow(dock.Handle(), SW_HIDE);
            SendMessageW(dock.BarHandle(), desktop_level::Message(), 0, 0);
        } else Check(dock.Show(items, cycle % 2 == 0), "refresh live material");
        Check(GetForegroundWindow() == foreground, "live placement does not change foreground");
        BelowApplication(dock, manager, "live icons/bar stay below application");
        Pump(20);
        if (HWND surface = Surface(dock.BarHandle()); surface && IsWindowVisible(surface)) {
            ++samples;
            Check(desktop_level::Above(manager, surface) && desktop_level::Above(dock.BarHandle(), surface),
                  "visible rendered material stays below application and bar");
            Check(!(GetWindowLongPtrW(surface, GWL_EXSTYLE) & WS_EX_TOPMOST), "live glass never becomes topmost");
        }
    }
    Check(samples > 0, "visible live material was sampled");
    dock.Stop(); DestroyWindow(manager); CoUninitialize();
    std::printf("live Dock material layer passed: visible samples=%u\n", samples);
    return 0;
}
int TrayScenario() {
    using control_center::classic::MessengerIcon;
    Check(TrayIconHit({1532,1040,1556,1080},{1543,1060})&&
          !TrayIconHit({1532,1040,1556,1080},{877,985})&&
          !TrayIconHit({1532,1040,1556,1080},{1556,1060})&&
          !TrayIconHit({0,0,0,0},{0,0}),"only real own native icon click is accepted");
    Check(MessengerIcon(L"QQ (Online)")==2&&MessengerIcon(L"QQ音乐")==0&&MessengerIcon(L"微信 (2)")==1&&
        MessengerIcon(L"企业微信")==0,"tray matching separates messenger products");
    {
    using namespace control_center::classic;
    const HWND button=CreateWindowW(L"STATIC",L"",0,0,0,1,1,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    const HWND unrelated=CreateWindowW(L"STATIC",L"",0,0,0,1,1,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(button&&unrelated,"two independent mock tray callbacks");
    const UINT callback=WM_APP+17;
    TrayEndpoint endpoint{button,GetCurrentProcessId(),7,callback,0,{-10,500}};
    const auto verify=[&](UINT code){
        Check(DeliverCallback(endpoint,code),"post verified endpoint activation");
        MSG message{};
        Check(PeekMessageW(&message,button,callback,callback,PM_REMOVE)!=FALSE,"callback goes to intended window");
        const auto expected=EncodeCallback(endpoint,code);
        Check(message.wParam==expected.w&&message.lParam==expected.l,"callback has exact version-specific event and identity");
        Check(!PeekMessageW(&message,button,callback,callback,PM_REMOVE)&&
              !PeekMessageW(&message,unrelated,callback,callback,PM_REMOVE),"unrelated icon gets no events or duplicate activation");
    };
    verify(WM_LBUTTONDBLCLK);
    endpoint.version=NOTIFYICON_VERSION_4;
    verify(WM_LBUTTONDBLCLK);
    Check(LOWORD(EncodeCallback(endpoint,WM_LBUTTONDBLCLK).l)==WM_LBUTTONDBLCLK&&
          HIWORD(EncodeCallback(endpoint,WM_LBUTTONDBLCLK).l)==7,"version four embeds icon ID");
    auto invalid=endpoint;invalid.pid++;
    Check(!DeliverCallback(invalid,WM_LBUTTONDBLCLK),"wrong owner rejected");
    invalid=endpoint;invalid.version=99;
    Check(!DeliverCallback(invalid,WM_LBUTTONDBLCLK),"unknown notification layout rejected");
    Check(!ResolveEndpoint({unrelated,{0,0},L"微信",1}),"fake non-Explorer toolbar rejected");
    // The other explicit tray-menu gestures retain their previous sequence.
    const auto verifyLegacy=[&](bool right,bool twice,UINT down,UINT up){
        Check(PostActivation(button,MAKELPARAM(10,10),right,twice),"post existing mock toolbar activation");
        MSG message{};
        const UINT sequence[]={WM_MOUSEMOVE,down,WM_MOUSEMOVE,up,WM_MOUSELEAVE};
        for(auto code:sequence)Check(PeekMessageW(&message,button,WM_MOUSEFIRST,WM_MOUSELEAVE,PM_REMOVE)&&message.message==code,
            "existing explicit tray menu keeps its button sequence");
    };
    verifyLegacy(false,false,WM_LBUTTONDOWN,WM_LBUTTONUP);
    verifyLegacy(false,true,WM_LBUTTONDBLCLK,WM_LBUTTONUP);
    verifyLegacy(true,true,WM_RBUTTONDOWN,WM_RBUTTONUP);
    DestroyWindow(button);DestroyWindow(unrelated);
    }
    using control_center::tray_handoff::ClassifyMenuAnchor;
    using control_center::tray_handoff::MenuAnchor;
    const auto origin=control_center::tray_handoff::MenuOrigin({-30,850},{-1920,0,0,900},220,320);
    Check(origin.x==-252&&origin.y==528,"menu flips at bottom right on a negative-coordinate monitor");
    Check(ClassifyMenuAnchor({1410,560,1600,1040},{1688,1060},{1410,849},44)==MenuAnchor::Reposition,
          "a tall menu midway across the selected row still needs to be anchored");
    Check(ClassifyMenuAnchor({1690,560,1875,831},{1688,1060},{1410,849},44)==MenuAnchor::Reposition,
          "mixed Explorer X and visible tray row Y are recognized");
    Check(ClassifyMenuAnchor({1410,580,1595,849},{1688,1060},{1410,849},44)==MenuAnchor::AlreadyThere,
          "correctly positioned tray app menu is not moved");
    Check(ClassifyMenuAnchor({500,240,680,510},{1688,1060},{1410,849},44)==MenuAnchor::Unrelated,
          "unrelated foreground menu is never pulled to the tray");
    std::puts("PASS tray callback identity, gestures and safe anchors");
    return 0;
}
int HiddenTaskbarScenario() {
    using lume::taskbar::DockOwner;
    Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize hidden taskbar fixture");
    MONITORINFO info{sizeof(info)};
    Check(GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info),"monitor for hidden taskbar fixture");
    const auto host=Window(L"LumeHiddenModeDesktop",info.rcMonitor,WS_POPUP|WS_VISIBLE);
    Window(L"SHELLDLL_DefView",{0,0,1,1},WS_CHILD,host);
    desktop_level::MarkFixtureDesktopHost(host);
    const auto app=Window(L"LumeHiddenModeApp",info.rcWork,WS_OVERLAPPEDWINDOW);
    window_layer::Context policy{}; policy.foreground=host;
    window_layer::contextReader=[&]{return policy;};
    window_layer::Start();
    lume::taskbar::dockOwner=DockOwner::Dock;
    DockWindow dock(GetModuleHandleW(nullptr),{});
    DockAppearance look{};look.transparent=true;look.followTaskbarOwner=true;look.keepDesktopDock=true;
    Check(dock.Show({Item{Kind::Launchpad}},look),"initial large Dock is visible");
    const auto icons=dock.Handle(),bar=dock.BarHandle();
    const auto desktopRect=dock.ScreenBounds();
    Check(!IsRectEmpty(&desktopRect),"desktop starts with nonempty geometry");
    ShowWindow(app,SW_SHOWMAXIMIZED);
    policy.foreground=app;policy.foreignForeground=true;policy.foregroundBounds=info.rcWork;
    window_layer::balancedIdle=true;
    window_layer::Update(policy);
    dock.RefreshDesktopLayer();
    const auto maxRect=dock.ScreenBounds();
    Check(IsWindowVisible(icons)&&IsWindowVisible(bar)&&EqualRect(&maxRect,&desktopRect),
          "maximization neither hides nor resizes the resident large Dock");
    BelowApplication(dock,app,"maximized application covers resident Dock");
    Check(!dock.SummonTemporarily(true),"resident mode does not raise a dock over applications");
    lume::taskbar::dockOwner=DockOwner::Fullscreen;
    dock.SyncTaskbarOwner();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar),"real fullscreen still suppresses Dock");
    ShowWindow(app,SW_HIDE);
    policy={};policy.foreground=host;
    window_layer::balancedIdle=false;window_layer::Update(policy);
    lume::taskbar::dockOwner=DockOwner::Dock;
    dock.SyncTaskbarOwner();dock.RefreshDesktopLayer();
    const auto backRect=dock.ScreenBounds();
    Check(dock.Handle()==icons&&dock.BarHandle()==bar&&IsWindowVisible(icons)&&IsWindowVisible(bar)&&EqualRect(&backRect,&desktopRect),
          "returning to desktop reveals the same large Dock HWNDs and geometry");
    // Production native preference still uses this large Dock while it
    // owns the slot; an ordinary window must cover it before maximization.
    look.keepDesktopDock=false;look.nativeHandoff=true;
    RECT normal{info.rcWork.left+24,info.rcWork.top+24,info.rcWork.right-24,info.rcWork.bottom};
    ShowWindow(app,SW_RESTORE);
    SetWindowPos(app, HWND_TOP, normal.left,normal.top,normal.right-normal.left,normal.bottom-normal.top,SWP_NOACTIVATE);
    policy.foreground=app;policy.foreignForeground=true;policy.foregroundBounds=normal;
    window_layer::Update(policy);
    Item previewItem{Kind::Window,"fixture.exe","Fixture",true};
    previewItem.window=reinterpret_cast<std::uint64_t>(app);
    const std::vector<Item> nativeItems{{Kind::Launchpad},previewItem};
    Check(dock.Show(nativeItems,look),"native preference displays the large Dock behind ordinary windows");
    BelowApplication(dock,app,"native preference does not elevate the large Dock over an ordinary app");
    Check(desktop_level::Above(bar,host),"large native-mode Dock stays above its desktop host");
    Check(dock.SummonTemporarily(false)&&
          (GetWindowLongPtrW(icons,GWL_EXSTYLE)&WS_EX_TOPMOST)&&desktop_level::Above(icons,app),
          "native preference preserves an explicitly configured temporary summon");
    dock.RestoreDesktopLayer();
    BelowApplication(dock,app,"ending an explicit native-mode summon restores the normal desktop layer");
    // A real fullscreen owner hides the native-mode Dock by default, but a
    // deliberate keyboard summon should temporarily override that suppression.
    lume::taskbar::dockOwner=DockOwner::Fullscreen;
    dock.SyncTaskbarOwner();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar),"native-mode fullscreen owner hides both Dock layers");
    Check(!dock.SummonTemporarily(false),"edge summon cannot override fullscreen owner");
    Check(dock.SummonTemporarily(true)&&IsWindowVisible(icons)&&IsWindowVisible(bar),"keyboard summon overrides fullscreen owner");
    dock.RefreshDesktopLayer();
    Check(dock.IsTemporarilySummoned()&&IsWindowVisible(icons)&&IsWindowVisible(bar),"explicit fullscreen summon survives restack");
    dock.RestoreDesktopLayer();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar),"ending keyboard summon restores fullscreen suppression");
    Check(dock.SummonTemporarily(true),"fullscreen keyboard summon can be repeated");
    lume::taskbar::dockOwner=DockOwner::Windows;
    dock.SyncTaskbarOwner();
    Check(!dock.IsTemporarilySummoned()&&!IsWindowVisible(icons)&&!IsWindowVisible(bar),
          "Windows ownership dismisses the explicit fullscreen summon");
    lume::taskbar::dockOwner=DockOwner::Fullscreen;
    dock.SyncTaskbarOwner();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar),"return to fullscreen does not resurrect dismissed Dock");
    lume::taskbar::dockOwner=DockOwner::Dock;
    dock.SyncTaskbarOwner();
    const UINT order=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE;
    desktop_level::foregroundDesktop=host;
    SetWindowPos(host,HWND_TOP,0,0,0,0,order);
    dock.RefreshDesktopLayer();
    BelowApplication(dock,app,"stale desktop peek does not override a real application ceiling");
    desktop_level::foregroundDesktop=nullptr;
    SetWindowPos(host,HWND_BOTTOM,0,0,0,0,order);
    dock.RefreshDesktopLayer();
    HWND preview=nullptr;
    Check(WaitFor([&]{
        const auto hoverIcon=dock.IconBounds(1);
        POINT hoverPoint{(hoverIcon.left+hoverIcon.right)/2,(hoverIcon.top+hoverIcon.bottom)/2};
        ScreenToClient(icons,&hoverPoint);
        SendMessageW(icons,WM_MOUSEMOVE,0,MAKELPARAM(hoverPoint.x,hoverPoint.y));
        // The isolated desktop's real cursor is not over the simulated point.
        // Dispatch the actual deferred preview before its synthetic mouse leave.
        SendMessageW(icons,WM_TIMER,0x7c3,0);
        preview=FindWindowW(L"LumeNativeDockPreview",nullptr);
        return preview&&IsWindowVisible(preview);
    },1500),"native preference still opens window previews");
    Check(desktop_level::Above(preview,app)&&desktop_level::Above(preview,icons)&&
          (GetWindowLongPtrW(preview,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
          (GetWindowLongPtrW(preview,GWL_EXSTYLE)&WS_EX_NOACTIVATE)&&GetWindow(preview,GW_OWNER)==nullptr,
          "transient preview independently rises above ordinary applications without activation");
    BelowApplication(dock,app,"opening preview must not lift the resident Dock");
    dock.RefreshDesktopLayer();
    Check(IsWindowVisible(preview)&&desktop_level::Above(preview,app),"resident restack keeps the transient gallery above the application");
    BelowApplication(dock,app,"preview restack still preserves Dock layer");
    lume::taskbar::dockOwner=DockOwner::Windows;
    dock.SyncTaskbarOwner();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar)&&!IsWindowVisible(preview)&&
          !(GetWindowLongPtrW(preview,GWL_EXSTYLE)&WS_EX_TOPMOST),
          "native maximized handoff still hides the large Dock and preview and clears the preview topmost band");
    lume::taskbar::dockOwner=DockOwner::Dock;
    dock.SyncTaskbarOwner();
    BelowApplication(dock,app,"return from native taskbar handoff restores resident layer");
    const auto nativeGeometry=dock.ScreenBounds();
    const auto flyout=Window(L"QingyuTrayMenu117",{0,0,1,1},WS_POPUP);
    control_center::tray_handoff::Start(flyout);
    policy.foreground=flyout;policy.foregroundBounds={};
    dock.RefreshDesktopLayer();
    const auto duringMenu=dock.ScreenBounds();
    Check(IsWindowVisible(icons)&&IsWindowVisible(bar)&&EqualRect(&nativeGeometry,&duringMenu)&&
          !(GetWindowLongPtrW(icons,GWL_EXSTYLE)&WS_EX_TOPMOST),
          "tray foreground keeps the native large Dock geometry and normal layer");
    control_center::tray_handoff::Stop(flyout);DestroyWindow(flyout);
    policy.foreground=app;policy.foregroundBounds=normal;
    dock.RefreshDesktopLayer();
    BelowApplication(dock,app,"after tray dismissal resident Dock remains below app");
    // Selecting native-only while the Dock owns the desktop hides it even before owner polling.
    using lume::taskbar::MaximizedTaskbarMode;
    lume::taskbar::maximizedTaskbarMode=MaximizedTaskbarMode::NativeOnly;
    look.nativeHandoff=false;
    dock.SyncTaskbarOwner();
    Check(!IsWindowVisible(icons)&&!IsWindowVisible(bar)&&!dock.SummonTemporarily(),
          "native-only selection immediately hides both Dock HWNDs and prevents summoning");
    Check(dock.Show(nativeItems,look)&&!IsWindowVisible(icons)&&!IsWindowVisible(bar),
          "native-only refresh cannot revive the large Dock");
    DockWindow startup(GetModuleHandleW(nullptr),{});
    Check(startup.Show(nativeItems,look)&&!IsWindowVisible(startup.Handle())&&!IsWindowVisible(startup.BarHandle()),
          "native-only startup cannot flash the large Dock before taskbar owner polling");
    startup.Stop();
    lume::taskbar::maximizedTaskbarMode=MaximizedTaskbarMode::Native;
    look.nativeHandoff=true;
    Check(dock.Show(nativeItems,look),"switch back to smart mode");
    BelowApplication(dock,app,"smart mode restores the existing large Dock beneath ordinary windows");
    dock.Stop();window_layer::Stop();window_layer::contextReader={};
    lume::taskbar::dockOwner=DockOwner::Inactive;
    DestroyWindow(app);DestroyWindow(host);CoUninitialize();return 0;
}
int NativeTaskbarScenario(bool isolatedLock=false) {
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "start isolated real native lock fixture");
    MONITORINFO info{sizeof(info)};
    Check(GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info), "read fixture display");
    const auto app=Window(L"LumeNativeLockFixtureApp",info.rcWork,WS_OVERLAPPEDWINDOW|WS_VISIBLE|WS_MAXIMIZE);
    window_layer::Context context{};
    context.foreground=app; context.foreignForeground=true; context.foregroundBounds=info.rcWork;
    window_layer::contextReader=[&]{return context;};
    window_layer::Start();
    // The explicit manual probe still reads Explorer's real lock setting.
    // Automated verification injects only that read through the existing port.
    bool simulatedUnlock=false;
    unsigned lockReads=0;
    DockWindowPorts ports{};
    if(isolatedLock)ports.nativeTaskbarUnlocked=[&]{++lockReads;return simulatedUnlock;};
    DockWindow standard(GetModuleHandleW(nullptr),std::move(ports));
    DockAppearance look;
    look.hideWhenNativeTaskbarUnlocked=look.transparent=true;
    const std::vector<Item> items{{Kind::Launchpad}};
    Check(standard.Show(items,look), "show regular Dock fixture");
    const auto visible=[](const DockWindow& w){return IsWindowVisible(w.Handle()) && IsWindowVisible(w.BarHandle());};
    const auto hidden=[](const DockWindow& w){return !IsWindowVisible(w.Handle()) && !IsWindowVisible(w.BarHandle());};
    Check(visible(standard), "both large Dock layers initially visible with native taskbar locked");
    if(isolatedLock){
        const HWND icons=standard.Handle(),bar=standard.BarHandle(),foreground=GetForegroundWindow();
        const RECT bounds=standard.ScreenBounds();
        Check(!IsRectEmpty(&bounds),"isolated lock starts with nonempty geometry");
        for(unsigned cycle=0;cycle<12;++cycle){
            const auto before=lockReads;
            simulatedUnlock=true;
            Check(WaitFor([&]{return hidden(standard);},1200)&&lockReads>before,
                  "native lock watcher observes unlock and hides both large Dock layers");
            // A normal desktop-layer recovery request cannot reopen either
            // window while the native bar intentionally owns the slot.
            SendMessageW(icons,desktop_level::Message(),0,0);
            SendMessageW(bar,desktop_level::Message(),0,0);
            Check(hidden(standard),"native unlock survives desktop restack");
            const auto hiddenReads=lockReads;
            simulatedUnlock=false;
            Check(WaitFor([&]{return visible(standard);},1200)&&lockReads>hiddenReads,
                  "native lock watcher observes relock and restores both large Dock layers");
            const RECT restored=standard.ScreenBounds();
            Check(standard.Handle()==icons&&standard.BarHandle()==bar&&EqualRect(&bounds,&restored),
                  "native relock preserves original Dock HWNDs and geometry");
            BelowApplication(standard,app,"native relock remains below the ordinary application");
            Check(GetForegroundWindow()==foreground,"native lock watcher never activates the Dock");
        }
        std::puts("PASS isolated native lock watcher: 12 unlock/relock cycles, same HWNDs and geometry");
    }else{
        std::puts("NATIVE_LOCK_READY"); std::fflush(stdout);
        Check(WaitFor([&]{return hidden(standard);},8400), "native Explorer unlock hides both large Dock layers");
        std::puts("NATIVE_LOCK_BOTH_HIDDEN"); std::fflush(stdout);
        Check(WaitFor([&]{return visible(standard);},8400), "native Explorer relock restores both large Dock layers");
        std::puts("PASS real Windows taskbar unlock and relock for both large Dock layers");
    }
    standard.Stop();window_layer::Stop();window_layer::contextReader={};
    DestroyWindow(app);CoUninitialize();return 0;
}
int Scenario() {
    wchar_t checkpointName[100]{};
    GetEnvironmentVariableW(L"LUME_TEST_LAYER_CHECKPOINT",checkpointName,100);
    HANDLE checkpointMap=*checkpointName?OpenFileMappingW(FILE_MAP_WRITE,FALSE,checkpointName):nullptr;
    if(checkpointMap)checkpoint=static_cast<char*>(MapViewOfFile(checkpointMap,FILE_MAP_WRITE,0,0,512));
    Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "initialize isolated COM");
    // Match production's OS-specific material route without loading user settings.
    wchar_t build[24]{}; DWORD buildBytes=sizeof(build);
    Check(RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",L"CurrentBuildNumber",
        RRF_RT_REG_SZ,nullptr,build,&buildBytes)==ERROR_SUCCESS,"read production material OS build");
    const unsigned long buildNumber=wcstoul(build,nullptr,10);
    Check(buildNumber>0,"valid production OS build");
    lume::edition::compat=buildNumber<22000;
    const bool frostedGpu=!lume::edition::DrawnGlass(true);
    MONITORINFO info{}; info.cbSize = sizeof(info);
    Check(GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &info), "read monitor");
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    HWND host = Window(L"LumeDockApplicationHost", info.rcMonitor);
    HWND view = Window(L"SHELLDLL_DefView", {0, 0, 1, 1}, WS_CHILD, host);
    desktop_level::MarkFixtureDesktopHost(host);
    ShowWindow(host, SW_SHOWNOACTIVATE);
    HWND browser = Window(L"LumeProbeBrowser", info.rcWork, WS_OVERLAPPEDWINDOW);
    ShowWindow(browser, SW_SHOWMAXIMIZED);
    SetWindowPos(host, HWND_TOP, 0, 0, 0, 0, flags);
    Check(desktop_level::Host() == host, "scenario uses its own desktop host");
    window_layer::desktopForeground=[] { return desktop_level::DesktopForeground(); };
    const std::vector<Item> items{{Kind::Launchpad, {}, "Launchpad", false}, {Kind::Lume, {}, "Lume", true},
                                  {Kind::Pinned, "C:\\fixture.exe", "Fixture", false}};
    DockWindow dock(GetModuleHandleW(nullptr), {});
    const HWND foreground = GetForegroundWindow();
    Check(dock.Show(items, true), "show Dock with raised desktop host");
    BelowApplication(dock, browser, "Dock stays below maximized browser despite raised desktop host");
    Check(dock.SummonTemporarily(), "configured summon temporarily raises the Dock");
    Check((GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) &&
          (GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TOPMOST),
          "temporary summon raises both Dock layers together");
    dock.RestoreDesktopLayer();
    Check(WaitFor([&] { return !(GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) &&
                              !(GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TOPMOST) &&
                              desktop_level::Above(browser, dock.Handle()); }),
          "dismissing summon restores the Dock below the foreground application");
    Check(GetForegroundWindow() == foreground, "initial placement preserves foreground");
    HWND settings=Window(L"LumeProbeWindowedSettings",{100,100,700,600},WS_OVERLAPPEDWINDOW);
    ShowWindow(settings,SW_SHOW);SetForegroundWindow(settings);
    desktop_level::Watcher::ForegroundChanged(settings);
    SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
    Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),
          "windowed foreground with a maximized browser in background never hides Dock");
    BelowApplication(dock,settings,"exposed desktop Dock stays beneath windowed settings");
    ShowWindow(settings,SW_HIDE);DestroyWindow(settings);
    ShowWindow(browser, SW_HIDE);  // The external application below is the ceiling now.

    // A genuine different-process application exercises the same policy.
    Child external(L"--application", DesktopName());
    HWND app = nullptr;
    Check(WaitFor([&] { app = FindWindowW(L"LumeProbeExternalApplication", nullptr); return app != nullptr; }),
          "wait for different-process application");
    DWORD appPid = 0; GetWindowThreadProcessId(app, &appPid);
    Check(appPid == external.process.dwProcessId && appPid != GetCurrentProcessId(), "fixture is a separate process");
    const auto listed = [&] {
        for (const auto& window : dock_sources::ProgramWindows())
            if (window.handle == reinterpret_cast<std::uint64_t>(app)) return true;
        return false;
    };
    // The HWND can be found while CreateWindowEx is still completing its
    // initial show. Wait for the actual taskbar provider to observe it.
    Check(WaitFor(listed), "open taskbar application is enumerated");
    SetWindowLongPtrW(app, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(host));
    Check(!listed(), "ordinary owned popup is excluded");
    SetWindowLongPtrW(app, GWL_EXSTYLE, WS_EX_APPWINDOW | WS_EX_NOACTIVATE);
    Check(listed(), "explicit taskbar window is included despite owner and noactivate");
    SetWindowLongPtrW(app, GWL_EXSTYLE, WS_EX_TOOLWINDOW);
    Check(!listed(), "tool window remains excluded");
    SetWindowLongPtrW(app, GWL_EXSTYLE, 0);
    SetWindowLongPtrW(app, GWLP_HWNDPARENT, 0);
    ShowWindow(app, SW_HIDE);
    Check(!listed(), "hidden application has no running entry");
    ShowWindow(app, SW_SHOWMINNOACTIVE);
    Check(listed(), "minimized application retains its running entry");
    ShowWindow(app, SW_RESTORE);
    SetWindowPos(app, HWND_BOTTOM, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
    // No Dock.Show or manual restack: WinEvents must repair this order.
    Check(WaitFor([&] { return desktop_level::Above(app, dock.Handle()); }), "application event repairs layer without refresh");
    BelowApplication(dock, app, "Dock follows external application ceiling");

    // Use an ordinary application above the desktop, before the later
    // Show Desktop scenarios deliberately raise the host over applications.
    SetWindowPos(host,HWND_BOTTOM,0,0,0,0,flags|SWP_SHOWWINDOW);
    SetWindowPos(app,HWND_TOP,0,0,0,0,flags|SWP_SHOWWINDOW);
    desktop_level::Watcher::ForegroundChanged(app);
    SendMessageW(dock.Handle(),DockDesktopLayer::Message,0,0);
    BelowApplication(dock,app,"navigation fixture begins below the real application");
    Check(desktop_level::Above(dock.BarHandle(),host),"navigation fixture begins above the desktop host");
    // Explorer's navigation sink can briefly be visible and nonempty below
    // the desktop. Old ceiling scans selected it as the last application.
    HWND sink=Window(L"CtrlNotifySink",{10,10,110,110},WS_POPUP|WS_VISIBLE);
    SetWindowPos(sink,HWND_BOTTOM,0,0,0,0,flags|SWP_SHOWWINDOW);
    RECT sinkBounds{};
    Check(IsWindowVisible(sink)&&GetWindowRect(sink,&sinkBounds)&&!IsRectEmpty(&sinkBounds)&&
          desktop_level::Above(app,host)&&desktop_level::Above(host,sink),
          "navigation sink is visible and nonempty below both the real app and desktop");
    Check(desktop_level::ApplicationCeiling(host)==app,"shared ceiling ignores navigation sink and retains the real application");
    SendMessageW(dock.Handle(),DockDesktopLayer::Message,0,0);
    BelowApplication(dock,app,"navigation sink cannot move Dock above the real application");
    Check(desktop_level::Above(dock.BarHandle(),host)&&GetWindow(dock.Handle(),GW_HWNDNEXT)==dock.BarHandle(),
          "navigation sink cannot move Dock below desktop or split its pair");
    DestroyWindow(sink);
    // What a navigating folder window does on a real desktop (probe of
    // 2026-11-30): for 20-35 ms a sink is a hidden top-level window at the top
    // of the z-order and parents a SHELLDLL_DefView. Taken for the desktop
    // host, it lifted the Dock above every application until it went away.
    HWND navigating=Window(L"CtrlNotifySink",{268,0,1172,429});
    HWND navigatingView=Window(L"SHELLDLL_DefView",{0,0,1,1},WS_CHILD,navigating);
    HWND aboveApp=GetWindow(app,GW_HWNDPREV);
    while(aboveApp&&(GetWindowLongPtrW(aboveApp,GWL_EXSTYLE)&WS_EX_TOPMOST))aboveApp=GetWindow(aboveApp,GW_HWNDPREV);
    SetWindowPos(navigating,aboveApp?aboveApp:HWND_TOP,0,0,0,0,flags);
    Check(!IsWindowVisible(navigating),"navigating folder sink is hidden");
    Check(desktop_level::Above(navigating,app),"navigating folder sink is above the application");
    Check(FindWindowExW(navigating,nullptr,L"SHELLDLL_DefView",nullptr)==navigatingView,
          "navigating folder sink parents an icon view");
    Check(desktop_level::Host()==host,"a navigating folder window's sink is not the desktop host");
    SendMessageW(dock.Handle(),DockDesktopLayer::Message,0,0);
    BelowApplication(dock,app,"navigating folder sink cannot lift the Dock above the application");
    Check(desktop_level::Above(dock.BarHandle(),host)&&GetWindow(dock.Handle(),GW_HWNDNEXT)==dock.BarHandle(),
          "navigating folder sink cannot move Dock below desktop or split its pair");
    DestroyWindow(navigating);

    if (frostedGpu)
        Check(WaitFor([&] { return Surface(dock.BarHandle()) != nullptr; }, 3000), "real asynchronous frosted surface exists on test desktop");
    else {
        Check(Surface(dock.BarHandle())==nullptr,"compatible frosted glass does not create a GPU surface");
        BelowApplication(dock,app,"compatible frosted pair stays below the application");
    }
    bool currentFrosted=true;
    unsigned materialSamples = 0, visibleMaterialSamples = 0;
    for (int cycle = 0; cycle < 40; ++cycle) {
        ShowWindow(app, SW_RESTORE);
        if (cycle % 2 == 0) {
            SetWindowLongPtrW(app, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(app, HWND_TOP, info.rcMonitor.left, info.rcMonitor.top,
                info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top,
                SWP_NOACTIVATE | SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(app, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            ShowWindow(app, SW_SHOWMAXIMIZED);
        }
        SetWindowPos(host, cycle % 3 ? HWND_TOP : HWND_BOTTOM, 0, 0, 0, 0, flags);
        if (cycle % 4 == 0) {
            ShowWindow(dock.Handle(), SW_HIDE);
            // A message to the remaining bar must restore the whole pair.
            SendMessageW(dock.BarHandle(), desktop_level::Message(), 0, 0);
        } else {
            const HWND before = GetForegroundWindow();
            currentFrosted=cycle%2!=0;
            Check(dock.Show(items, currentFrosted), "background Dock refresh");
            Check(GetForegroundWindow() == before, "refresh never steals foreground");
        }
        BelowApplication(dock, app, "refresh/recovery stays below fullscreen/maximized external app");
        Pump(20);
        BelowApplication(dock, app, "asynchronous events preserve fullscreen ceiling");
        if (!frostedGpu||!currentFrosted) {
            Check(Surface(dock.BarHandle())==nullptr,
                  "drawn compatible frosted or transparent liquid keeps no GPU surface");
        } else if (HWND glass = Surface(dock.BarHandle())) {
            ++materialSamples;
            Check(!(GetWindowLongPtrW(glass, GWL_EXSTYLE) & WS_EX_TOPMOST), "real glass is not topmost");
            if (IsWindowVisible(glass)) {
                ++visibleMaterialSamples;
                Check(desktop_level::Above(app, glass) && desktop_level::Above(dock.BarHandle(), glass),
                      "asynchronous real glass stays below bar and application");
            }
        }
    }
    // Existing implicit-raise guards must cover both windows.
    for (HWND window : {dock.Handle(), dock.BarHandle()}) {
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, flags);
        BelowApplication(dock, app, "implicit raise is rejected");
    }
    HWND manager = Window(L"LumeOriginalPageWindow", info.rcMonitor);
    ShowWindow(manager, SW_SHOWNOACTIVATE);
    HWND managerGlass = Window(L"LumeProbeManagerGlass", info.rcMonitor);
    SetPropW(managerGlass, L"LumeGlassSurfaceOwner", manager);
    SetWindowPos(managerGlass, manager, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
    ShowWindow(browser, SW_HIDE);
    ShowWindow(app, SW_HIDE);
    SetWindowPos(host, HWND_TOP, 0, 0, 0, 0, flags);
    Check(dock.Show(items, false), "refresh below own fullscreen music/manager window");
    BelowApplication(dock, managerGlass, "same-process manager and its glass are ceilings too");
    // Win+D may raise Explorer without minimizing every visible application.
    // Only desktop activation permits ignoring those covered app ceilings.
    SetWindowPos(host, HWND_TOP, 0, 0, 0, 0, flags);
    desktop_level::Watcher::ForegroundChanged(host);
    Check(desktop_level::DesktopForeground(host), "receive isolated Show Desktop foreground event");
    Check(WaitFor([&] { return IsWindowVisible(dock.Handle()) && desktop_level::Above(dock.BarHandle(), host); }),
          "desktop activation restores both Dock layers above raised host");
    Check(desktop_level::Above(dock.Handle(), dock.BarHandle()), "Show Desktop preserves Dock pair order");
    // Simulate Show Desktop's own minimization on this isolated desktop. A
    // normal application must not restore the pair; a desktop transition does.
    desktop_level::Watcher::ForegroundChanged(manager);
    ShowWindow(dock.Handle(),SW_MINIMIZE);ShowWindow(dock.BarHandle(),SW_MINIMIZE);
    SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
    Check(IsIconic(dock.Handle())&&IsIconic(dock.BarHandle()),
          "ordinary application foreground does not unminimize desktop Dock layers");
    SetWindowPos(host,HWND_TOP,0,0,0,0,flags);
    desktop_level::Watcher::ForegroundChanged(host);
    Check(WaitFor([&] { return dock.LayersVisible()&&!IsIconic(dock.Handle())&&!IsIconic(dock.BarHandle()); }),
          "desktop activation unminimizes both Dock layers without toggling the component");
    Check(desktop_level::Above(dock.Handle(),dock.BarHandle())&&desktop_level::Above(dock.BarHandle(),host),
          "unminimized Dock retains pair order above the desktop host");
    ShowWindow(dock.Handle(),SW_HIDE);ShowWindow(dock.BarHandle(),SW_HIDE);
    desktop_level::RequestAll();
    Check(WaitFor([&] { return dock.LayersVisible(); }),
          "desktop restack restores a system-hidden Dock pair even when both layers were hidden");
    Check(!(GetWindowLongPtrW(dock.Handle(),GWL_EXSTYLE)&WS_EX_TOPMOST)&&
          !(GetWindowLongPtrW(dock.BarHandle(),GWL_EXSTYLE)&WS_EX_TOPMOST),
          "minimized and hidden recovery never promotes Dock to topmost");
    // A taskbar/overlay can be the first non-Lume window above the desktop.
    // Inserting after its HWND would silently promote the Dock to topmost;
    // the next idle sweep demotes each layer separately and exposes glass.
    HWND topmost = Window(L"LumeProbeTopmostOverlay", {0, 0, 100, 40});
    SetWindowPos(topmost, HWND_TOPMOST, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
    IdleOrder idle{dock.Handle(), dock.BarHandle()};
    SetWindowSubclass(idle.icons, IdleOrder::Observe, 1, reinterpret_cast<DWORD_PTR>(&idle));
    SetWindowSubclass(idle.bar, IdleOrder::Observe, 1, reinterpret_cast<DWORD_PTR>(&idle));
    // Settle the new overlay's band once before measuring redundant requests.
    // No message pumping in this loop: genuine app/animation transitions are
    // tested separately below and must not be mistaken for no-op restacks.
    SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
    Check(IsWindowVisible(idle.icons)&&IsWindowVisible(idle.bar)&&
          GetWindow(idle.icons,GW_HWNDNEXT)==idle.bar&&desktop_level::Above(idle.bar,host),
          "repeated restack fixture begins visible and correctly ordered above desktop");
    const HWND stableAbove=GetWindow(idle.icons,GW_HWNDPREV);
    const HWND stableBelow=GetWindow(idle.bar,GW_HWNDNEXT);
    idle.changes=idle.iconChanges=idle.barChanges=0;
    for (int cycle = 0; cycle < 20; ++cycle) {
        SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
        SendMessageW(dock.Handle(), DockDesktopLayer::Message, 0, 0);
        Check(!(GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) &&
              !(GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TOPMOST),
              "idle desktop restack never inherits overlay topmost band");
        Check(desktop_level::Above(dock.BarHandle(), host), "idle Dock stays above desktop");
        Check(IsWindowVisible(idle.icons)&&IsWindowVisible(idle.bar)&&
              GetWindow(idle.icons,GW_HWNDNEXT)==idle.bar&&
              GetWindow(idle.icons,GW_HWNDPREV)==stableAbove&&GetWindow(idle.bar,GW_HWNDNEXT)==stableBelow,
              "repeated desktop and event restacks preserve the visible pair and surrounding order");
    }
    if(idle.iconChanges||idle.barChanges)
        std::printf("redundant restack position messages: icons=%u bar=%u\n",idle.iconChanges,idle.barChanges);
    Check(idle.iconChanges==0&&idle.barChanges==0,
          "correctly ordered repeated restacks send no unnecessary icon or bar WM_WINDOWPOSCHANGED");
    DestroyWindow(topmost);
    // The following case tests a normal application's ceiling, not the
    // fullscreen manager (which covers the Dock in the normal application band).
    ShowWindow(manager,SW_HIDE);ShowWindow(managerGlass,SW_HIDE);
    // Also exercise a downward repair: an application can reinsert itself
    // below the entire Dock group without activating or moving the pointer.
    HWND lower = Window(L"LumeProbeLoweredApplication", {0, 0, 100, 40});
    for (int cycle = 0; cycle < 10; ++cycle) {
        SetWindowPos(lower, HWND_BOTTOM, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
        desktop_level::Watcher::ForegroundChanged(lower);
        SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
        Check(desktop_level::Above(lower, dock.Handle()), "lowered application remains a ceiling");
        ShowWindow(lower, SW_HIDE);
        desktop_level::Watcher::ForegroundChanged(host);
        SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
    }
    DestroyWindow(lower);
    RemoveWindowSubclass(idle.icons, IdleOrder::Observe, 1);
    RemoveWindowSubclass(idle.bar, IdleOrder::Observe, 1);
    Check(idle.inversions == 0, "idle and downward restacks never cross icon and glass layers");
    ShowWindow(browser, SW_SHOWMAXIMIZED);
    SetWindowPos(browser, host, 0, 0, 0, 0, flags);
    SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
    Check(IsWindowVisible(dock.Handle()) && desktop_level::Above(dock.BarHandle(), host),
          "maximized window behind active desktop does not hide Dock");
    ShowWindow(browser, SW_HIDE);
    // Full-monitor passive layered tools (GPU HUD/cursor overlays) are not
    // fullscreen applications. Their bounds may span every display.
    MONITORINFO overlayMonitor{sizeof(overlayMonitor)};
    Check(GetMonitorInfoW(MonitorFromWindow(dock.BarHandle(),MONITOR_DEFAULTTOPRIMARY),&overlayMonitor),"read overlay monitor");
    HWND passive=Window(L"LumeProbePassiveOverlay",overlayMonitor.rcMonitor);
    for(const DWORD extra:{DWORD{0},DWORD{WS_EX_TRANSPARENT}}){
        SetWindowLongPtrW(passive,GWL_EXSTYLE,WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|extra);
        SetLayeredWindowAttributes(passive,0,1,LWA_ALPHA);
        SetWindowPos(passive,HWND_TOP,0,0,0,0,flags|SWP_SHOWWINDOW);
        SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),
              "passive full-monitor overlay must not hide Dock");
    }
    ShowWindow(passive,SW_HIDE);DestroyWindow(passive);
    SetForegroundWindow(manager);
    desktop_level::Watcher::ForegroundChanged(manager);
    SetWindowPos(manager, HWND_TOP, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
    SendMessageW(dock.Handle(), desktop_level::Message(), 0, 0);
    Check(IsWindowVisible(dock.Handle()) && IsWindowVisible(dock.BarHandle()), "own manager covers but never hides the Dock pair");
    BelowApplication(dock, manager, "switching back to application restores Dock ceiling");
    ShowWindow(manager, SW_HIDE); ShowWindow(managerGlass, SW_HIDE);

    SetWindowPos(host, HWND_BOTTOM, 0, 0, 0, 0, flags);
    ShowWindow(browser, SW_SHOWMAXIMIZED);
    Check(dock.Show(items, true), "show below maximized browser");
    ShowWindow(browser, SW_MINIMIZE);
    Check(WaitFor([&] { return desktop_level::Above(dock.Handle(), host); }), "minimize returns Dock to desktop");
    ShowWindow(browser, SW_RESTORE);
    SetWindowPos(browser, HWND_BOTTOM, 0, 0, 0, 0, flags);
    // Maximized or restored, ordinary applications stay above a visible Dock.
    Check(WaitFor([&] { return IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&desktop_level::Above(browser, dock.Handle()); }),
          "restore event reapplies application ceiling");
    ShowWindow(browser, SW_HIDE);
    ShowWindow(app, SW_SHOWNOACTIVATE);
    SetWindowPos(app, HWND_TOPMOST, 0, 0, 0, 0, flags);
    Check(dock.Show(items, false), "refresh with topmost application");
    BelowApplication(dock, app, "topmost application never makes Dock topmost");
    ShowWindow(app, SW_HIDE);

    HWND launchpad = Window(L"LumeDockLaunchpad", info.rcWork);
    SetWindowPos(launchpad, HWND_TOP, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
    HWND search = Window(L"LumeProbeLaunchpadSearch", {0, 0, 200, 40}, WS_POPUP | WS_VISIBLE, launchpad);
    SetPropW(search,L"LumeLaunchpadSearch",reinterpret_cast<HANDLE>(1));
    Check(dock.Show(items, true), "show during launchpad interaction");
    Check(desktop_level::Above(dock.Handle(), launchpad) && desktop_level::Above(dock.Handle(), search),
          "launchpad and its owned search do not suppress Dock interaction");
    ShowWindow(browser, SW_SHOWNOACTIVATE);
    SetWindowPos(host, HWND_TOP, 0, 0, 0, 0, flags);
    desktop_level::Watcher::ForegroundChanged(host);
    SendMessageW(dock.Handle(), DockDesktopLayer::Message, 0, 0);
    Check(desktop_level::Above(host, browser) && desktop_level::Above(dock.BarHandle(), host),
          "raised desktop covers browser and keeps Dock above it");
    SetWindowPos(launchpad, HWND_TOP, 0, 0, 0, 0, flags);
    for (const HWND launchpadForeground : {launchpad, search}) {
        desktop_level::Watcher::ForegroundChanged(launchpadForeground);
        SendMessageW(dock.Handle(), DockDesktopLayer::Message, 0, 0);
        Check(desktop_level::Above(dock.Handle(), dock.BarHandle()) && desktop_level::Above(dock.BarHandle(), host),
              "launchpad and its search keep both Dock layers above the raised desktop");
    }
    SetWindowPos(browser, HWND_TOP, 0, 0, 0, 0, flags);
    desktop_level::Watcher::ForegroundChanged(browser);
    SendMessageW(dock.Handle(), DockDesktopLayer::Message, 0, 0);
    BelowApplication(dock, browser, "returning to a browser restores the normal Dock ceiling");
    DestroyWindow(search); DestroyWindow(launchpad);
    DestroyWindow(view); DestroyWindow(host);
    ShowWindow(browser, SW_SHOWNOACTIVATE);
    Check(dock.Show(items, false), "refresh while desktop host is missing");
    BelowApplication(dock, browser, "missing host cannot raise Dock over application");
    host = Window(L"LumeDockApplicationHost", info.rcMonitor);
    view = Window(L"SHELLDLL_DefView", {0, 0, 1, 1}, WS_CHILD, host);
    desktop_level::MarkFixtureDesktopHost(host);
    ShowWindow(host, SW_SHOWNOACTIVATE);
    SetWindowPos(host, HWND_BOTTOM, 0, 0, 0, 0, flags);
    ShowWindow(browser, SW_HIDE);
    Check(WaitFor([&] { return desktop_level::Above(dock.Handle(), host); }), "recreated desktop host restores Dock");
    Check(dock.LayersVisible(), "Dock remains available on desktop");
    {
        using namespace window_layer;
        Context policy;contextReader=[&]{return policy;};Start();
        // The last Show above selected liquid, which is always painted transparently.
        Check(Surface(dock.BarHandle())==nullptr&&dock.LayersVisible()&&
              IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&
              desktop_level::Above(dock.Handle(),dock.BarHandle())&&desktop_level::Above(dock.BarHandle(),host),
              "transparent liquid preserves the desktop pair without a GPU surface");
        // Exercise real asynchronous worker identity on the OS where frosted uses it.
        Check(dock.Show(items,true),"select frosted material for shell transition fixture");
        if(frostedGpu)
            Check(WaitFor([&]{return Surface(dock.BarHandle())!=nullptr;},3000),
                  "shell transition fixture waits for its asynchronous frosted worker");
        const HWND retainedGlass=Surface(dock.BarHandle());
        Check((retainedGlass!=nullptr)==frostedGpu,"shell transition fixture matches the production frosted route");
        for(unsigned cycle=0;cycle<12;++cycle){
            // Grouped taskbar previews can cover a monitor and inherit a
            // notification state from the previously active game. Neither
            // opening the preview nor selecting a window may retire the Dock
            // pair or its asynchronous material worker.
            policy={};policy.foreignForeground=true;policy.fullscreen={info.rcMonitor};
            ApplyForegroundProtection(policy,true,cycle%2?QUNS_RUNNING_D3D_FULL_SCREEN:QUNS_PRESENTATION_MODE);
            Update(policy);SendMessageW(dock.Handle(),desktop_level::Message(),0,0);Pump(20);
            Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&
                  !Suppressed(dock.Handle())&&Surface(dock.BarHandle())==retainedGlass&&
                  desktop_level::Above(dock.Handle(),dock.BarHandle()),
                  "grouped taskbar preview preserves the ordered Dock pair and its material route");
            policy={};policy.foreignForeground=true;Update(policy);
            SendMessageW(dock.Handle(),desktop_level::Message(),0,0);Pump(20);
            Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&
                  Surface(dock.BarHandle())==retainedGlass&&desktop_level::Above(dock.Handle(),dock.BarHandle()),
                  "selecting a window preserves the ordered pair without recreating material");
        }
        policy.foreignForeground=true;policy.fullscreen={info.rcMonitor};Update(policy);
        SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(!IsWindowVisible(dock.Handle())&&!IsWindowVisible(dock.BarHandle()),
              "foreground fullscreen protection still hides the Dock pair");
        SetWindowLongPtrW(browser,GWL_STYLE,WS_POPUP);
        SetWindowPos(browser,HWND_TOP,info.rcMonitor.left,info.rcMonitor.top,
            info.rcMonitor.right-info.rcMonitor.left,info.rcMonitor.bottom-info.rcMonitor.top,
            SWP_FRAMECHANGED|SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
        Check(!dock.SummonTemporarily(false) && !IsWindowVisible(dock.Handle()) && !IsWindowVisible(dock.BarHandle()),
              "mouse-edge summon leaves fullscreen protection active for both Dock layers");
        Check(dock.SummonTemporarily(),"temporary summon bypasses fullscreen protection");
        Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&
              (GetWindowLongPtrW(dock.Handle(),GWL_EXSTYLE)&WS_EX_TOPMOST)&&
              (GetWindowLongPtrW(dock.BarHandle(),GWL_EXSTYLE)&WS_EX_TOPMOST)&&
              !Suppressed(dock.Handle())&&!Suppressed(dock.BarHandle())&&
              desktop_level::Above(dock.Handle(),browser)&&desktop_level::Above(dock.BarHandle(),browser),
              "summoned Dock layers rise above the fullscreen browser");
        dock.RestoreDesktopLayer();SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(!IsWindowVisible(dock.Handle())&&!IsWindowVisible(dock.BarHandle()),
              "dismissing summon restores fullscreen protection");
        ShowWindow(browser,SW_HIDE);
        policy={};Update(policy);
        SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),
              "returning from fullscreen restores Dock without toggling its preference");
        Check(dock.SummonTemporarily(false) &&
              (GetWindowLongPtrW(dock.Handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) &&
              (GetWindowLongPtrW(dock.BarHandle(), GWL_EXSTYLE) & WS_EX_TOPMOST),
              "mouse-edge summon raises both Dock layers outside fullscreen");
        dock.RestoreDesktopLayer();
        policy.exclusive=true;policy.allDisplays=true;Update(policy);
        SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(!IsWindowVisible(dock.Handle())&&!IsWindowVisible(dock.BarHandle()),"exclusive fullscreen protection remains active");
        policy={};Update(policy);SendMessageW(dock.Handle(),desktop_level::Message(),0,0);
        Check(IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle()),"exclusive protection exit restores Dock");
        Stop();contextReader={};
    }
    if(frostedGpu)
        Check(WaitFor([&] { return Surface(dock.BarHandle())!=nullptr; },3000),
              "real frosted glass is recreated after fullscreen suppression");
    else
        Check(Surface(dock.BarHandle())==nullptr&&dock.LayersVisible()&&
              IsWindowVisible(dock.Handle())&&IsWindowVisible(dock.BarHandle())&&
              desktop_level::Above(dock.Handle(),dock.BarHandle()),
              "compatible frosted route restores the visible ordered pair without a GPU surface");
    dock.Stop();
    Check(!dock.Visible() && !IsWindow(dock.Handle()), "stop retires windows and event hooks");
    Check(dock.Show(items, true), "restart reattaches layer watcher");
    dock.Stop();
    const auto ownedPopup=Window(L"LumeActivationOwnedPopup",{40,40,260,170},WS_POPUP|WS_VISIBLE,app);
    Check(dock_sources::OwnsForegroundWindow(app,app)&&dock_sources::OwnsForegroundWindow(app,ownedPopup)&&
          !dock_sources::OwnsForegroundWindow(app,browser)&&!dock_sources::OwnsForegroundWindow(app,nullptr),
          "Dock recognizes its target's owned dialog but not unrelated foreground windows");
    DestroyWindow(ownedPopup);
    ShowWindow(app, SW_MINIMIZE);
    Check(WaitFor([&]{return IsIconic(app)!=FALSE;},700),"external window is minimized before testing preview");
    // FocusWindow may return false while the single asynchronous restore is
    // pending. The user-visible result, not an immediate cross-thread snapshot,
    // is the success condition; do not send a second restore.
    dock_sources::FocusWindow(reinterpret_cast<std::uint64_t>(app));
    Check(WaitFor([&]{return IsWindowVisible(app)&&!IsIconic(app);},1200),
          "preview selection restores the selected external window");
    Check(dock_sources::FocusWindow(reinterpret_cast<std::uint64_t>(app)), "select the same preview again");
    Pump(150);
    Check(!IsIconic(app),"selecting the same preview again never minimizes it");
    std::string executable;
    for (const auto& window : dock_sources::ProgramWindows())
        if (window.handle == reinterpret_cast<std::uint64_t>(app)) executable = window.executable;
    Check(!executable.empty() && dock_sources::ProgramWindowsFor(executable).size() == 1,
          "preview provider enumerates the external program window");
    Check(dock_sources::CloseProgram(executable), "close-window posts WM_CLOSE to the external application");
    Check(WaitForSingleObject(external.process.hProcess, 1500) == WAIT_OBJECT_0, "fixture exits cleanly");
    Check(true,"cleanup browser");DestroyWindow(browser);
    Check(true,"cleanup manager glass");DestroyWindow(managerGlass);
    Check(true,"cleanup manager");DestroyWindow(manager);
    Check(true,"cleanup desktop view");DestroyWindow(view);
    Check(true,"cleanup desktop host");DestroyWindow(host);
    Check(true,"cleanup COM apartment");CoUninitialize();
    // Inactive desktops may not produce WGC frames. Live glass visibility is
    // also covered by the existing material/widget layer packaging probes.
    std::printf("dock application layer passed: 40 fullscreen/maximized cycles, real surface samples=%u, visible=%u\n",
                materialSamples, visibleMaterialSamples);
    if(checkpoint){UnmapViewOfFile(checkpoint);checkpoint=nullptr;}if(checkpointMap)CloseHandle(checkpointMap);
    return 0;
}
int LiveDockActivation() {
    Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize Dock activation fixture");
    const HWND previous=GetForegroundWindow();
    const auto app=Window(L"LumeDockActivationApp",{80,80,500,360},WS_OVERLAPPEDWINDOW|WS_VISIBLE);
    const auto other=Window(L"LumeDockActivationOther",{115,115,535,395},WS_OVERLAPPEDWINDOW|WS_VISIBLE);
    const auto popup=Window(L"LumeDockActivationDialog",{125,125,430,315},WS_POPUP|WS_CAPTION,app);
    const auto focus=[&](HWND window){
        ShowWindow(window,SW_SHOW);
        SetActiveWindow(window);SetForegroundWindow(window);
        return WaitFor([&]{return GetForegroundWindow()==window;},700);
    };
    DockWindowPorts ports{};
    std::size_t activated=0;
    ports.activate=[&](std::size_t){++activated;dock_sources::ActivateWindow(reinterpret_cast<std::uint64_t>(app));};
    DockWindow dock(GetModuleHandleW(nullptr),ports);
    DockAppearance look{};look.transparent=true;
    Item icon{Kind::Window,"C:\\Fixture\\OnlyOne.exe","Fixture App",true};
    icon.window=reinterpret_cast<std::uint64_t>(app);
    Check(dock.Show({icon},look),"load the actual Dock input window with one running item");
    const auto click=[&] {
        const auto bounds=dock.IconBounds(0);
        Check(!IsRectEmpty(&bounds),"get actual Dock hit rectangle");
        POINT p{(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
        ScreenToClient(dock.Handle(),&p);
        SendMessageW(dock.Handle(),WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(p.x,p.y));
        SendMessageW(dock.Handle(),WM_LBUTTONUP,0,MAKELPARAM(p.x,p.y));
    };
    Check(focus(app),"put fixture app in foreground");
    click();
    Check(WaitFor([&]{return IsIconic(app)!=FALSE;},700),"first Dock click minimizes foreground app");
    click();
    Check(WaitFor([&]{return !IsIconic(app)&&dock_sources::OwnsForegroundWindow(app,GetForegroundWindow());},700),
          "next Dock click restores, including within double-click delay");
    Check(focus(other),"put independent window in front");
    click();
    Check(WaitFor([&]{return !IsIconic(app)&&dock_sources::OwnsForegroundWindow(app,GetForegroundWindow());},700),
          "click on a background app raises it instead of minimizing it");
    Check(focus(popup),"put the controlled owned dialog in foreground");
    click();
    Check(activated==4&&WaitFor([&]{return IsIconic(app)!=FALSE;},700),
          "click with owned dialog open minimizes its taskbar window");
    Check(dock_sources::FocusWindow(reinterpret_cast<std::uint64_t>(app))&&
          WaitFor([&]{return !IsIconic(app);},700),"preview selection restores the app");
    Check(dock_sources::FocusWindow(reinterpret_cast<std::uint64_t>(app))&&!IsIconic(app),
          "selecting a preview twice never toggles it down");
    dock.Stop();DestroyWindow(popup);DestroyWindow(other);DestroyWindow(app);
    if(previous&&IsWindow(previous))SetForegroundWindow(previous);
    CoUninitialize();
    return 0;
}
}  // namespace
// Explicit opt-in live fixture. Uses production sessions with separate state
// files; refuses to run while the installed host owns the desktop.
int LiveClassicAccentMatrix(const wchar_t* payload) {
    using namespace lume::taskbar;
    using namespace lume::platform::windows;
    if(FindWindowW(lume::window_ids::TrayClass,nullptr)){
        std::fprintf(stderr,"Installed host must exit cleanly before live fixture\n");return 2;
    }
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    const auto root=std::filesystem::temp_directory_path()/(L"AyuClassicMatrix-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if(!std::filesystem::create_directory(root)){CoUninitialize();return 2;}
    const auto instance=GetModuleHandleW(nullptr);
    const HWND oldFocus=GetForegroundWindow();
    MONITORINFO info{sizeof(info)};GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&info);
    const RECT ordinary{80,80,900,600};
    const HWND app=CreateWindowExW(WS_EX_APPWINDOW,L"STATIC",L"Ayu test - maximized window",WS_OVERLAPPEDWINDOW,
        ordinary.left,ordinary.top,ordinary.right-ordinary.left,ordinary.bottom-ordinary.top,nullptr,nullptr,instance,nullptr);
    const HWND game=CreateWindowExW(WS_EX_APPWINDOW,L"STATIC",L"Ayu test - borderless fullscreen",WS_POPUP,
        info.rcMonitor.left,info.rcMonitor.top,info.rcMonitor.right-info.rcMonitor.left,
        info.rcMonitor.bottom-info.rcMonitor.top,nullptr,nullptr,instance,nullptr);
    unsigned failures=0;
    auto expect=[&](bool ok,const char* label){std::printf("%s %s\n",ok?"PASS":"FAIL",label);std::fflush(stdout);if(!ok)++failures;return ok;};
    if(!app||!game){if(app)DestroyWindow(app);if(game)DestroyWindow(game);CoUninitialize();return 2;}
    const auto focus=[&](HWND h,int show){
        ShowWindow(h,show);SetActiveWindow(h);SetForegroundWindow(h);
        return WaitFor([&]{return GetForegroundWindow()==h;},800);
    };
    HWND tray=FindWindowW(L"Shell_TrayWnd",nullptr);
    const auto shown=[&]{return tray&&IsWindowVisible(tray)&&!taskbar_visibility::LooksHidden(tray);};
    const auto start=[&]{return lume::window_ids::IsClass(GetForegroundWindow(),L"Windows.UI.Core.CoreWindow");};
    const auto tapWin=[]{
        INPUT input[2]{};input[0].type=input[1].type=INPUT_KEYBOARD;
        input[0].ki.wVk=input[1].ki.wVk=VK_LWIN;input[1].ki.dwFlags=KEYEVENTF_KEYUP;
        return SendInput(2,input,sizeof(INPUT))==2;
    };
    const auto winD=[]{
        INPUT input[4]{};for(auto& e:input)e.type=INPUT_KEYBOARD;
        input[0].ki.wVk=VK_LWIN;input[1].ki.wVk='D';input[2].ki.wVk='D';input[3].ki.wVk=VK_LWIN;
        input[2].ki.dwFlags=input[3].ki.dwFlags=KEYEVENTF_KEYUP;return SendInput(4,input,sizeof(INPUT))==4;
    };
    struct Scanline {
        HDC screen=nullptr,mem=nullptr;HBITMAP bitmap=nullptr;HGDIOBJ prior=nullptr;DWORD* pixels=nullptr;
        RECT r{};int width=0;unsigned errors=0;
        explicit Scanline(HWND tray){
            GetWindowRect(tray,&r);width=r.right-r.left;
            screen=GetDC(nullptr);mem=CreateCompatibleDC(screen);
            BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-1;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
            if(bitmap)prior=SelectObject(mem,bitmap);
        }
        bool Gray(){
            if(!pixels||width<16||!BitBlt(mem,0,0,width,1,screen,r.left,(r.top+r.bottom)/2,SRCCOPY)){++errors;return false;}
            for(int n:{16,23,68,75})if((pixels[width*n/100]&0xffffff)==0x262626)return true;
            return false;
        }
        ~Scanline(){if(prior)SelectObject(mem,prior);if(bitmap)DeleteObject(bitmap);if(mem)DeleteDC(mem);if(screen)ReleaseDC(nullptr,screen);}
    } scan(tray);
    expect(scan.pixels&&scan.width>100,"pixel sampler initialized");
    auto sampleTransition=[&](const char* label,const std::function<bool()>& settled,DWORD delay=750){
        unsigned gray=0,samples=0;
        const auto until=GetTickCount64()+delay;
        do{Pump();if(shown()&&scan.Gray())++gray;++samples;Sleep(2);}while(GetTickCount64()<until);
        const bool ok=WaitFor(settled,1800);
        std::printf("TRANSITION %s samples=%u gray=%u\n",label,samples,gray);
        return expect(ok&&gray==0,label);
    };
    auto cycle=[&](const char* label,int count){
        unsigned gray=0,samples=0,changed=0;
        for(int i=0;i<count*2;++i){
            const bool before=start();if(!tapWin()){++failures;break;}
            const auto until=GetTickCount64()+330;
            do{Pump();if(shown()&&scan.Gray())++gray;++samples;Sleep(2);}while(GetTickCount64()<until);
            if(start()!=before)++changed;
        }
        if(start()){tapWin();Pump(200);}
        std::printf("PIXELS %s transitions=%u/%d samples=%u gray=%u\n",label,changed,count*2,samples,gray);
        return expect(gray==0&&changed==static_cast<unsigned>(count*2),label);
    };
    bool clean=false;
    {
        lume::shell::DockSessionOptions dockOptions;
        dockOptions.preferencesPath=(root/L"dock.json").u8string();
        lume::shell::DockSession dock(instance,dockOptions,{},[]{},[]{},[]{return false;});
        lume::shell::TaskbarSession taskbar(instance,{(root/L"taskbar.json").u8string(),std::filesystem::path(payload),root/L"cache",true},{});
        taskbar.WatchDock([&]{return dock.Running();},[&]{return dock.SyncTaskbarOwner();});
        taskbar.Restore();dock.Restore();
        dock.HandlePage(lume::ui::PageCommand::DockNoMaterial);
        auto prefs=taskbar.Preferences();prefs.enabled=true;prefs.transparentTaskbar=true;prefs.autoHideTaskbar=false;taskbar.Apply(prefs);
        dock.HandlePage(lume::ui::PageCommand::DockEnable);
        maximizedTaskbarMode=MaximizedTaskbarMode::Native;editionUnlocked=false;
        focus(app,SW_MAXIMIZE);
        const bool setup=expect(WaitFor([&]{return taskbar.Running()&&dock.Running()&&shown()&&dockOwner.load()==DockOwner::Windows;},4000),"real taskbar + Dock startup");
        const auto protectedWindow=FindWindowW(L"TTB_WorkerWindow",L"TTB_WorkerWindow");
        DWORD guardPid=0;GetWindowThreadProcessId(protectedWindow,&guardPid);
        if(setup&&expect(guardPid==GetCurrentProcessId(),"production accent guard bound to fixture")){
            Pump(200);cycle("locked / maximized Win",6);
            expect(winD(),"send locked Win+D");
            sampleTransition("locked Win+D shows large Dock and hides native",[&]{return dockOwner.load()==DockOwner::Dock&&!shown();});
            expect(winD(),"send Win+D restore");
            sampleTransition("Win+D restores maximized native",[&]{return dockOwner.load()==DockOwner::Windows&&shown();});
            ShowWindow(app,SW_RESTORE);
            sampleTransition("restore ordinary window",[&]{return !IsZoomed(app);});
            focus(app,SW_MAXIMIZE);
            sampleTransition("normal window maximizes again",[&]{return dockOwner.load()==DockOwner::Windows&&shown();});
            ShowWindow(app,SW_MINIMIZE);
            sampleTransition("minimize maximized window",[&]{return IsIconic(app)!=FALSE;});
            focus(app,SW_MAXIMIZE);
            sampleTransition("restore minimized maximized window",[&]{return !IsIconic(app)&&dockOwner.load()==DockOwner::Windows&&shown();});
            focus(app,SW_MAXIMIZE);editionUnlocked=true;Pump(300);cycle("unlocked / maximized Win",6);
            expect(winD()&&WaitFor([&]{return dockOwner.load()==DockOwner::Windows&&shown();},2000),"unlocked Win+D native stays visible");
            cycle("unlocked / desktop Win",3);if(!start())winD();Pump(200);
            for(bool unlocked:{false,true}){
                editionUnlocked=unlocked;maximizedTaskbarMode=MaximizedTaskbarMode::Native;
                focus(game,SW_SHOW);
                sampleTransition(unlocked?"unlocked fullscreen hides taskbars":"locked fullscreen hides taskbars",[&]{return dockOwner.load()==DockOwner::Fullscreen&&!shown();});
                if(unlocked){cycle("unlocked fullscreen Win open/close",3);}
                focus(app,SW_MAXIMIZE);ShowWindow(game,SW_HIDE);
                sampleTransition(unlocked?"unlocked fullscreen to max restores native":"locked fullscreen to max restores native",[&]{return dockOwner.load()==DockOwner::Windows&&shown();});
                cycle(unlocked?"unlocked post-fullscreen Win":"locked post-fullscreen Win",3);
            }
            editionUnlocked=false;maximizedTaskbarMode=MaximizedTaskbarMode::Hidden;
            ShowWindow(app,SW_RESTORE);Pump(150);focus(app,SW_MAXIMIZE);
            sampleTransition("hidden maximized suppresses native",[&]{return dockOwner.load()==DockOwner::Dock&&!shown();});
            cycle("hidden Win open/close",4);
            expect(winD()&&WaitFor([&]{return dockOwner.load()==DockOwner::Dock;},2000),"hidden Win+D desktop");
            expect(winD()&&WaitFor([&]{return dockOwner.load()==DockOwner::Dock&&!shown();},2000),"hidden Win+D restores");
            focus(game,SW_SHOW);sampleTransition("hidden fullscreen suppression",[&]{return dockOwner.load()==DockOwner::Fullscreen&&!shown();});
            focus(app,SW_MAXIMIZE);ShowWindow(game,SW_HIDE);
            sampleTransition("hidden fullscreen returns",[&]{return dockOwner.load()==DockOwner::Dock&&!shown();});
        }
        if(start())tapWin();
        dock.Shutdown();
        clean=taskbar.Shutdown();
        expect(clean,"test shutdown restores native settings");
        expect(!FindWindowW(L"TTB_WorkerWindow",L"TTB_WorkerWindow"),"proof worker disappears on shutdown");
    }
    DestroyWindow(game);DestroyWindow(app);
    if(oldFocus&&IsWindow(oldFocus))SetForegroundWindow(oldFocus);
    CoUninitialize();
    expect(scan.errors==0,"screen capture remained reliable during all samples");
    std::printf("LIVE CLASSIC MATRIX %s failures=%u\n",failures?"FAIL":"PASS",failures);
    return failures?1:0;
}
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(argc==3&&wcscmp(argv[1],L"--live-classic-accent-matrix")==0)return LiveClassicAccentMatrix(argv[2]);
    if(argc>1&&wcscmp(argv[1],L"--probe-tray-endpoints")==0){
        Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM tray probe");
        namespace classic=control_center::classic;
        unsigned verified=0,unresolved=0,messenger=0;
        for(const auto& item:classic::Read()){
            const auto target=classic::ResolveEndpoint(item);
            const auto kind=classic::MessengerIcon(item.label);
            if(target){
                ++verified;
                if(kind){Check(classic::ProcessMatchesMessenger(target->pid,kind),"messenger belongs to correct process");++messenger;}
            }else ++unresolved;
        }
        std::printf("Classic tray endpoints verified=%u unresolved=%u messenger=%u\n",verified,unresolved,messenger);
        CoUninitialize();return 0;
    }
    if(argc==3&&wcscmp(argv[1],L"--verify-live-messenger")==0){
        // Exercise the real pinned activation path, only when the requested
        // messaging app is already running but its main window is hidden.
        Check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"initialize live messenger test");
        const std::wstring file=argv[2];
        const auto image=OrganizerUtf8(file);
        const auto managerVisible=[]{
            auto h=FindWindowW(L"QingyuPageWindow",nullptr);return h&&IsWindowVisible(h);
        };
        const auto mainVisible=[&]{
            struct Search {const std::wstring& image;bool visible=false;} state{file};
            EnumWindows([](HWND h,LPARAM raw)->BOOL{
                auto& search=*reinterpret_cast<Search*>(raw);
                if(!IsWindowVisible(h)||GetWindow(h,GW_OWNER))return TRUE;
                RECT r{};if(!GetWindowRect(h,&r)||r.right-r.left<540||r.bottom-r.top<420)return TRUE;
                DWORD pid=0;GetWindowThreadProcessId(h,&pid);
                HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!p)return TRUE;
                wchar_t path[32768]{};DWORD size=ARRAYSIZE(path);
                const bool match=QueryFullProcessImageNameW(p,0,path,&size)&&!_wcsicmp(path,search.image.c_str());
                CloseHandle(p);if(match){search.visible=true;return FALSE;}return TRUE;
            },reinterpret_cast<LPARAM>(&state));
            return state.visible;
        };
        if(managerVisible()||mainVisible()){std::printf("SKIP: close existing messenger/manager window first\n");CoUninitialize();return 0;}
        Check(dock_sources::ActivatePinnedProgram(image,image,false),"activate verified existing messenger through pinned route");
        Check(WaitFor(mainVisible,2500),"messenger main window becomes visible");
        Check(!managerVisible(),"unrelated Ayu manager remains hidden");
        std::printf("PASS live pinned messenger wakes; unrelated manager remains hidden\n");
        CoUninitialize();return 0;
    }
    if (argc > 1 && wcscmp(argv[1], L"--live-material") == 0) return LiveMaterial();
    if (argc > 1 && wcscmp(argv[1], L"--live-dock-activation") == 0) return LiveDockActivation();
    if (argc > 1 && wcscmp(argv[1], L"--live-idle") == 0) return LiveIdle(false);
    if (argc > 1 && wcscmp(argv[1], L"--live-idle-fixture") == 0) return LiveIdle(true);
    if (argc > 1 && wcscmp(argv[1], L"--live-idle-frosted") == 0) return LiveIdle(true, true);
    if (argc > 1 && wcscmp(argv[1], L"--application") == 0) {
        Window(L"LumeProbeExternalApplication", {0, 0, 800, 600}, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) { TranslateMessage(&message); DispatchMessageW(&message); }
        return 0;
    }
    if (argc > 1 && wcscmp(argv[1], L"--scenario") == 0) return Scenario();
    if (argc > 1 && wcscmp(argv[1], L"--tray-scenario") == 0) return TrayScenario();
    if (argc > 1 && wcscmp(argv[1], L"--handoff-recovery-scenario") == 0) return HandoffRecoveryScenario();
    if (argc > 1 && wcscmp(argv[1], L"--handoff-recovery") == 0) {
        const auto name=L"LumeHandoffRecovery-"+std::to_wstring(GetCurrentProcessId());
        const auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        Check(desktop!=nullptr,"create isolated taskbar recovery desktop");
        DWORD code=1;
        {
            Child child(L"--handoff-recovery-scenario",std::wstring(L"WinSta0\\")+name);
            Check(WaitForSingleObject(child.process.hProcess,15000)==WAIT_OBJECT_0,"recovery fixture completes");
            Check(GetExitCodeProcess(child.process.hProcess,&code),"read recovery fixture result");
        }
        CloseDesktop(desktop);return static_cast<int>(code);
    }
    if (argc > 1 && wcscmp(argv[1], L"--native-lock-scenario") == 0) return NativeTaskbarScenario();
    if (argc > 1 && wcscmp(argv[1], L"--native-lock-isolated-scenario") == 0) return NativeTaskbarScenario(true);
    if (argc > 1 && wcscmp(argv[1], L"--hidden-taskbar-scenario") == 0) return HiddenTaskbarScenario();
    const bool hiddenTaskbar = argc > 1 && wcscmp(argv[1], L"--hidden-taskbar") == 0;
    const bool isolatedNativeLock = argc > 1 && wcscmp(argv[1], L"--native-lock-isolated") == 0;
    const bool nativeLock = isolatedNativeLock || (argc > 1 && wcscmp(argv[1], L"--native-lock") == 0);
    const bool tray=argc>1&&wcscmp(argv[1],L"--tray")==0;
    if (nativeLock || hiddenTaskbar || tray) {
        const std::wstring name = L"LumeDockModeTest-" + std::to_wstring(GetCurrentProcessId());
        HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        Check(desktop != nullptr, "create distinct Dock test desktop");
        DWORD code = 1;
        {
            Child scenario(isolatedNativeLock ? L"--native-lock-isolated-scenario" : nativeLock ? L"--native-lock-scenario" :
                hiddenTaskbar ? L"--hidden-taskbar-scenario" : L"--tray-scenario", std::wstring(L"WinSta0\\") + name);
            Check(WaitForSingleObject(scenario.process.hProcess, nativeLock ? 20000 : 12000) == WAIT_OBJECT_0, "Dock mode/tray fixture completes");
            Check(GetExitCodeProcess(scenario.process.hProcess, &code), "read Dock mode/tray fixture result");
        }
        CloseDesktop(desktop);
        return static_cast<int>(code);
    }
    const std::wstring name = L"LumeDockApplicationTest-" + std::to_wstring(GetCurrentProcessId());
    HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    Check(desktop != nullptr, "create isolated desktop");
    DWORD code = 1;
    {
        const auto checkpointName=L"Local\\LumeLayerCheckpoint-"+std::to_wstring(GetCurrentProcessId());
        HANDLE map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,512,checkpointName.c_str());
        char* last=map?static_cast<char*>(MapViewOfFile(map,FILE_MAP_READ,0,0,512)):nullptr;
        SetEnvironmentVariableW(L"LUME_TEST_LAYER_CHECKPOINT",checkpointName.c_str());
        Child scenario(L"--scenario", std::wstring(L"WinSta0\\") + name);
        SetEnvironmentVariableW(L"LUME_TEST_LAYER_CHECKPOINT",nullptr);
        const bool finished=WaitForSingleObject(scenario.process.hProcess, 25000) == WAIT_OBJECT_0;
        if(!finished&&last)std::fprintf(stderr,"last scenario checkpoint: %s\n",last);
        if(last)UnmapViewOfFile(last);if(map)CloseHandle(map);
        Check(finished, "scenario finishes within timeout");
        Check(GetExitCodeProcess(scenario.process.hProcess, &code), "read scenario result");
    }
    CloseDesktop(desktop);
    return static_cast<int>(code);
}
