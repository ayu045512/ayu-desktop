#include "platform/windows/taskbar/taskbar_visibility.h"
#include "platform/windows/taskbar/taskbar_desktop_recovery.h"
#include <cstdlib>
#include <iostream>

namespace {
void Check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; std::exit(1); }
}
LRESULT CALLBACK HoverWindow(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg==WM_CANCELMODE) SetWindowLongPtrW(hwnd,GWLP_USERDATA,1);
    return DefWindowProcW(hwnd,msg,w,l);
}
struct CandidateFixture {
    HWND primary=nullptr, secondary=nullptr, unrelated=nullptr;
    bool omit=false;
    unsigned lookups=0;
} discovery;
BOOL WINAPI EnumerateTrayFixture(WNDENUMPROC visit, LPARAM data) {
    if (discovery.unrelated && !visit(discovery.unrelated,data)) return FALSE;
    if (!discovery.omit && discovery.primary && !visit(discovery.primary,data)) return FALSE;
    if (discovery.secondary && (!visit(discovery.secondary,data) || !visit(discovery.secondary,data))) return FALSE;
    return TRUE;
}
HWND WINAPI FindTrayFixture(LPCWSTR cls, LPCWSTR title) {
    ++discovery.lookups;
    return cls && !wcscmp(cls,L"Shell_TrayWnd") && !title ? discovery.primary : nullptr;
}
void Pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
}
}
int main() {
    using namespace lume::platform::windows;
    {
        using namespace taskbar_desktop_recovery;
        const Candidate covered{true, true, true, false, false, false, true, true, false};
        Check(CanRepair(covered, false, false), "visible secondary tray below desktop can recover after settling");
        Check(!CanRepair(covered, true, false), "system auto-hide retains control");
        Check(CanRepairNativeReveal(covered,true,false,false),"verified non-topmost exposed native tray can recover");
        Check(!CanRepairNativeReveal(covered,false,false,false),"unverified foreground or tray not obscured cannot reorder");
        Check(!CanRepairNativeReveal(covered,true,true,false),"native order confirmation respects system auto-hide");
        Check(!CanRepairNativeReveal(covered,true,false,true),"native order confirmation never reveals a marked bar");
        for (auto field : {&Candidate::visible,&Candidate::opaque,&Candidate::explorerTray,&Candidate::exposedMonitorEdge}) {
            auto stale=covered;stale.*field=false;
            Check(!CanRepairNativeReveal(stale,true,false,false),"unknown/hidden/off-edge tray cannot reorder");
        }
        for (auto field : {&Candidate::iconic,&Candidate::cloaked,&Candidate::topmost,&Candidate::fullScreenAboveDesktop}) {
            auto stale=covered;stale.*field=true;
            Check(!CanRepairNativeReveal(stale,true,false,false),"fullscreen, minimized, cloaked or healthy tray is untouched");
        }
        Check(!CanRepair(covered, false, true), "Lume fully-hidden and Dock auto-hide demand retain control");
        auto c = covered; c.fullScreenAboveDesktop = true;
        Check(!CanRepair(c, false, false), "fullscreen app on secondary monitor prevents restoring its taskbar");
        c = covered; c.explorerTray = false;
        Check(!CanRepair(c, false, false), "same-class window in another process is rejected");
        c = covered; c.visible = false;
        Check(!CanRepair(c, false, false), "deliberately hidden tray is never shown");
        c = covered; c.opaque = false;
        Check(!CanRepair(c, false, false), "transparent hidden tray is never revived");
        c = covered; c.iconic = true;
        Check(!CanRepair(c, false, false), "minimized tray retains state");
        c = covered; c.cloaked = true;
        Check(!CanRepair(c, false, false), "cloaked or unknown-visibility tray retains state");
        c = covered; c.topmost = true;
        Check(!CanRepair(c, false, false), "healthy topmost primary tray requires no write");
        c = covered; c.belowDesktop = false;
        Check(!CanRepair(c, false, false), "healthy tray above desktop requires no write");
        c = covered; c.exposedMonitorEdge = false;
        Check(!CanRepair(c, false, false), "offscreen or undocked tray is left alone");
        Check(!CanRepair({}, false, false), "incomplete snapshot fails closed");
        Check(ExposedMonitorEdge({-2560, 1390, 0, 1440}, {-2560, 0, 0, 1440}),
              "left secondary monitor with negative coordinates has an exposed bottom tray");
        Check(ExposedMonitorEdge({2560, -1440, 2620, 0}, {2560, -1440, 5120, 0}),
              "vertical taskbar on above-right secondary monitor is supported");
        Check(!ExposedMonitorEdge({2560, 1438, 5120, 1480}, {2560, 0, 5120, 1440}),
              "partly offscreen auto-hide or disconnected tray is rejected");
        Check(!ExposedMonitorEdge({2800, 100, 4700, 160}, {2560, 0, 5120, 1440}),
              "floating third-party tray is not repositioned above desktop");
        Recovery recovery;
        Check(recovery.Tick(nullptr, false) == 0, "missing settled desktop cannot operate Explorer");
        recovery.Reset();
    }
    {
        const auto instance=GetModuleHandleW(nullptr);
        for (const wchar_t* name : {L"TaskListThumbnailWnd",L"TaskListThumbnailWndExtra",L"tooltips_class32"}) {
            WNDCLASSW cls{};
            cls.hInstance=instance;cls.lpszClassName=name;cls.lpfnWndProc=HoverWindow;
            Check(RegisterClassW(&cls)!=0,"register offscreen hover fixture");
        }
        const auto create=[&](const wchar_t* cls, HWND owner=nullptr) {
            const auto hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,cls,L"Offscreen hover fixture",WS_POPUP,
                -30000,-30000,140,100,owner,nullptr,instance,nullptr);
            Check(hwnd!=nullptr,"create offscreen hover fixture");
            ShowWindow(hwnd,SW_SHOWNA);return hwnd;
        };
        const auto thumb=create(L"TaskListThumbnailWnd");
        const auto tip=create(L"tooltips_class32",thumb);
        const auto unrelated=create(L"TaskListThumbnailWndExtra");
        const auto unrelatedTip=create(L"tooltips_class32",unrelated);
        taskbar_visibility::detail::DismissClassicTaskbarPreviewFor(~DWORD{0});Pump();
        Check(IsWindowVisible(thumb)&&IsWindowVisible(tip),"lookalike thumbnail in wrong process is untouched");
        taskbar_visibility::detail::DismissClassicTaskbarPreviewFor(GetCurrentProcessId());Pump();
        Check(!IsWindowVisible(thumb)&&!IsWindowVisible(tip),"known thumbnail and its tooltip dismiss");
        Check(GetWindowLongPtrW(thumb,GWLP_USERDATA)==1&&GetWindowLongPtrW(tip,GWLP_USERDATA)==1,
            "normal cancellation is delivered before hiding transient HWNDs");
        Check(IsWindowVisible(unrelated)&&IsWindowVisible(unrelatedTip),"unrelated and similarly named popups are untouched");
        ShowWindow(thumb,SW_SHOWNA);ShowWindow(tip,SW_SHOWNA);
        Check(IsWindowVisible(thumb)&&IsWindowVisible(tip),"normal hover can reuse the same unchanged windows");
        for (const auto hwnd : {tip,thumb,unrelatedTip,unrelated}) DestroyWindow(hwnd);
    }
    {
        const auto instance=GetModuleHandleW(nullptr);
        const auto create=[&](const wchar_t* name) {
            WNDCLASSW cls{};
            cls.hInstance=instance;cls.lpszClassName=name;cls.lpfnWndProc=HoverWindow;
            Check(RegisterClassW(&cls)!=0,"register offscreen taskbar discovery fixture");
            const auto hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,name,nullptr,WS_POPUP,
                -30000,-30000,140,40,nullptr,nullptr,instance,nullptr);
            Check(hwnd!=nullptr,"create non-visible taskbar discovery fixture");
            return hwnd;
        };
        discovery.primary=create(L"Shell_TrayWnd");
        discovery.secondary=create(L"Shell_SecondaryTrayWnd");
        discovery.unrelated=create(L"Shell_TrayWndExtra");
        std::vector<taskbar_visibility::detail::Candidate> found;
        const auto read=[&] {
            return taskbar_visibility::detail::GatherTaskbarCandidates(found,EnumerateTrayFixture,FindTrayFixture);
        };
        Check(read()&&found.size()==2&&found[0].window==discovery.primary&&found[0].primary&&
            found[1].window==discovery.secondary&&!found[1].primary&&discovery.lookups==0,
            "normal discovery keeps both exact classes, deduplicates and skips fallback");
        discovery.omit=true;
        Check(read()&&found.size()==2&&found[0].window==discovery.secondary&&
            found[1].window==discovery.primary&&found[1].primary&&discovery.lookups==1,
            "omitted primary recovers by class lookup alongside enumerated secondary");
        const auto primary=discovery.primary,secondary=discovery.secondary;
        discovery.secondary=nullptr;
        Check(read()&&found.size()==1&&found[0].window==primary&&found[0].primary,
            "empty taskbar enumeration can recover the sole primary");
        discovery.primary=nullptr;
        Check(read()&&found.empty(),"lookup cannot invent a missing primary");
        for (const auto hwnd : {primary,secondary,discovery.unrelated}) DestroyWindow(hwnd);
    }
    for (const bool layered : {false, true}) {
        const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (layered ? WS_EX_LAYERED : 0),
            L"STATIC", L"Isolated taskbar visibility fixture", WS_POPUP,
            -30000, -30000, 160, 40, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        Check(window != nullptr, "offscreen fixture created");
        if (layered) Check(SetLayeredWindowAttributes(window, RGB(1, 2, 3), 177, LWA_ALPHA | LWA_COLORKEY) != FALSE,
                           "preexisting layered attributes");
        ShowWindow(window, SW_SHOWNA);
        lume::taskbar::Visibility original;
        Check(taskbar_visibility::Capture(window, original) && original.visible, "capture original visibility");
        for (int i = 0; i < 3; ++i) {
            Check(taskbar_visibility::Hide(window), "full hiding applies repeatedly"); Pump();
            COLORREF key = 0; BYTE alpha = 255; DWORD flags = 0;
            Check(GetLayeredWindowAttributes(window, &key, &alpha, &flags) && alpha == 0 && flags == LWA_ALPHA,
                  "taskbar is fully transparent");
            Check((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0, "hidden taskbar is click-through");
            ShowWindow(window, SW_SHOWNA); // Simulate Explorer responding to the screen edge.
            Check(GetLayeredWindowAttributes(window, &key, &alpha, &flags) && alpha == 0,
                  "Explorer showing the window cannot reveal it");
        }
        Check(taskbar_visibility::Restore(window, original), "visibility restored"); Pump();
        // The Windows 10 native mode maintains an alpha-zero window rather
        // than asking Explorer to hide and rebuild the task-list descendants.
        Check(taskbar_visibility::Hide(window,false)&&IsWindowVisible(window)&&taskbar_visibility::LooksHidden(window),
              "in-place hide keeps HWND and children visible to Explorer");
        bool primed=false;
        Check(taskbar_visibility::Restore(window,original,[&]{
            Check(IsWindowVisible(window),"style update does not bounce the HWND");
            primed=true;
        })&&primed&&IsWindowVisible(window),"styled in-place reveal restores original visibility");
        Check(IsWindowVisible(window) && static_cast<std::uint32_t>(GetWindowLongPtrW(window, GWL_EXSTYLE)) == original.extendedStyle,
              "original visibility and styles restored");
        if (layered) {
            COLORREF key = 0; BYTE alpha = 0; DWORD flags = 0;
            Check(GetLayeredWindowAttributes(window, &key, &alpha, &flags) && key == RGB(1, 2, 3) &&
                  alpha == 177 && flags == (LWA_ALPHA | LWA_COLORKEY), "original layered attributes restored");
        }
        ShowWindow(window, SW_HIDE);
        Check(taskbar_visibility::Capture(window, original) && !original.visible &&
              taskbar_visibility::Hide(window) && taskbar_visibility::Restore(window, original), "initially hidden windows recover");
        Pump(); Check(!IsWindowVisible(window), "initial hidden state preserved");
        DestroyWindow(window);
    }
    {
        // A record lost while the window was hidden: capturing it again must
        // journal a visible original, so a later restore shows the taskbar.
        const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"Lost record fixture", WS_POPUP,
            -30000, -30000, 160, 40, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ShowWindow(window, SW_SHOWNA);
        Check(taskbar_visibility::Hide(window) && taskbar_visibility::LooksHidden(window), "fixture fully hidden"); Pump();
        ShowWindow(window, SW_SHOWNA);  // Explorer shows it again; our marks remain.
        lume::taskbar::Visibility recaptured;
        Check(taskbar_visibility::Capture(window, recaptured) && recaptured.visible &&
              !(recaptured.extendedStyle & (WS_EX_LAYERED | WS_EX_TRANSPARENT)), "hidden state is never journaled as original");
        Check(taskbar_visibility::Restore(window, recaptured) && !taskbar_visibility::LooksHidden(window), "restore from recapture shows it");
        Pump();
        Check(IsWindowVisible(window) && !(GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT)), "visible and opaque again");
        DestroyWindow(window);
    }
    Check(!taskbar_visibility::Hide(nullptr), "invalid target rejected");
    std::cout << "taskbar visibility passed; Explorer untouched\n";
}
