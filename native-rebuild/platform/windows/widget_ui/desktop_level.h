#pragma once
#include <windows.h>
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include <cwchar>
#include <algorithm>
#include <vector>
#include <unordered_map>

namespace lume::platform::windows::desktop_level {
// Optional diagnostic sink installed only by the isolated live preview.
// No clocks, I/O, allocation or window queries when no sink is installed.
using TraceSink=void(*)(const char*,HWND,HWND,DWORD,DWORD,LONG,LONG,ULONG_PTR);
inline TraceSink traceSink=nullptr;
inline void Trace(const char* stage,HWND first=nullptr,HWND second=nullptr,DWORD event=0,
                  DWORD generated=0,LONG object=0,LONG child=0,ULONG_PTR detail=0) {
    if(traceSink)traceSink(stage,first,second,event,generated,object,child,detail);
}
struct TraceExit {
    const char* stage; HWND first; HWND second;
    ~TraceExit(){Trace(stage,first,second);}
};
// Desktop widgets sit directly above Explorer's desktop host. That host can
// change after a widget was shown: a late desktop during boot, a wallpaper's
// 0x052C WorkerW split on Win10/early Win11, or an Explorer restart. Widgets
// restack themselves when they receive Message().
inline UINT Message() {
    static const UINT message = RegisterWindowMessageW(L"Lume.DesktopLevel.v1");
    return message;
}
// Explorer's control-message sink. Folder windows and file dialogs parent
// their icon view to one, and while they navigate it is briefly a top-level
// window: hidden near the top of the z-order, or visible with nonempty bounds.
// It is neither the desktop nor an application, so it must never become an
// anchor for moving visible desktop content.
inline bool NotificationSink(HWND window) {
    wchar_t name[32]{};
    return GetClassNameW(window,name,32) && wcscmp(name,L"CtrlNotifySink")==0;
}
// Explorer keeps the desktop's icon view in Progman or a WorkerW. Any other
// top-level window that parents a SHELLDLL_DefView (a navigating folder
// window's sink, an old-style file dialog) is not the desktop: taken for it,
// widgets and the Dock restack above that window, over every application.
// A fixture may explicitly mark its own synthetic host. Never infer a
// desktop merely from this process owning a file chooser's icon view.
inline constexpr wchar_t FixtureDesktopHostProp[]=L"Lume.Test.DesktopHost";
inline bool FixtureDesktopHost(HWND window) {
    DWORD pid=0; GetWindowThreadProcessId(window,&pid);
    return pid==GetCurrentProcessId()&&GetPropW(window,FixtureDesktopHostProp);
}
inline void MarkFixtureDesktopHost(HWND window) {
    DWORD pid=0; GetWindowThreadProcessId(window,&pid);
    if(pid==GetCurrentProcessId())SetPropW(window,FixtureDesktopHostProp,reinterpret_cast<HANDLE>(1));
}
inline bool HostsDesktopIcons(HWND window) {
    if (!FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr) || NotificationSink(window)) return false;
    DWORD pid = 0, shell = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) return FixtureDesktopHost(window);
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    wchar_t name[16]{};
    return shell && pid == shell && GetClassNameW(window, name, 16) &&
        (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW"));
}
inline HWND Host() {
    HWND host = nullptr;
    EnumWindows([](HWND window, LPARAM out) -> BOOL {
        if (!HostsDesktopIcons(window)) return TRUE;
        *reinterpret_cast<HWND*>(out) = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&host));
    // Before the icon view exists, stay above the shell window: HWND_BOTTOM
    // would leave the widget behind Progman once Explorer finishes starting.
    return host ? host : GetShellWindow();
}
inline HWND ForegroundIconHost(HWND foreground,HWND fallback,bool testFixture=false) {
    const HWND root=foreground?GetAncestor(foreground,GA_ROOT):nullptr;
    if(!root||!IsWindowVisible(root)||!HostsDesktopIcons(root))return fallback;
    if(testFixture||FixtureDesktopHost(root))return root;
    DWORD shellPid=0,hostPid=0;
    GetWindowThreadProcessId(GetShellWindow(),&shellPid);
    GetWindowThreadProcessId(root,&hostPid);
    return shellPid&&hostPid==shellPid&&(lume::window_ids::IsClass(root,L"WorkerW")||
        lume::window_ids::IsClass(root,L"Progman"))?root:fallback;
}
inline bool IsDesktopWidget(HWND window) {
    if (GetPropW(window, lume::window_ids::DesktopWidgetProp)) return true;
    wchar_t name[64]{};
    return GetClassNameW(window, name, 64) && lume::window_ids::HasDesktopClassPrefix(name);
}
// The widget a glass surface or click-through display window draws for.
inline HWND SurfaceOwner(HWND window) {
    if (const auto owner = GetPropW(window, lume::window_ids::GlassSurfaceOwnerProp)) return reinterpret_cast<HWND>(owner);
    return reinterpret_cast<HWND>(GetPropW(window, lume::window_ids::DesktopCompanionOwnerProp));
}
// Lume's desktop layer: its widgets, their glass surfaces and display
// windows, which sit right below each owner. Hidden windows do not separate the layer.
inline bool InDesktopLayer(HWND window) {
    if (!IsWindowVisible(window)) return true;
    // Another Lume process counts too: taken for applications, two instances
    // would keep pushing their widgets below each other.
    if (IsDesktopWidget(window)) return true;
    const HWND owner = SurfaceOwner(window);
    return owner && IsDesktopWidget(owner);
}
inline bool AtBottom(HWND window) { return GetPropW(window, lume::window_ids::DesktopBottomProp) != nullptr; }
// Fixed bands inside the desktop layer, bottom to top: decorations that only
// show (the spectrum), ordinary widgets, the icon organizer, the Dock. A click
// reorders windows within a band only, so a widget never covers the icons or
// the Dock it happens to overlap. Surfaces share their owner's band.
enum class Band { Bottom = 0, Widget = 1, Shelf = 2, Dock = 3 };
inline Band BandOf(HWND window) {
    if (const HWND owner = SurfaceOwner(window)) window = owner;
    if (AtBottom(window)) return Band::Bottom;
    if (lume::window_ids::IsClass(window, lume::window_ids::DockIconsClass) ||
        lume::window_ids::IsClass(window, lume::window_ids::DockBarClass)) return Band::Dock;
    if (GetPropW(window, lume::window_ids::DesktopShelfProp)) return Band::Shelf;
    return Band::Widget;
}
// The window itself or one of its own surfaces.
inline bool SameFamily(HWND window, HWND other) { return other == window || SurfaceOwner(other) == window; }
// The lowest visible window of a higher band in the layer above `host`: a
// window of `window`'s band belongs directly below it (and its surfaces).
inline HWND BandCeiling(HWND window, HWND host) {
    if (!host) return nullptr;
    const auto band = BandOf(window);
    for (HWND above = GetWindow(host, GW_HWNDPREV); above && InDesktopLayer(above); above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above) || SameFamily(window, above)) continue;
        if (BandOf(above) > band) return above;
    }
    return nullptr;
}
// A window of a higher band lies below `window` inside the layer.
inline bool BandViolated(HWND window, HWND host) {
    if (!host) return false;
    const auto band = BandOf(window);
    for (HWND above = GetWindow(host, GW_HWNDPREV); above && above != window && InDesktopLayer(above);
         above = GetWindow(above, GW_HWNDPREV))
        if (IsWindowVisible(above) && !SameFamily(window, above) && BandOf(above) > band) return true;
    return false;
}
// An application window (Lume's manager included) lies over part of `window`.
inline bool CoveredByApplication(HWND window) {
    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) return false;
    for (HWND above = GetWindow(window, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above) || IsIconic(above) || InDesktopLayer(above)) continue;
        if (GetWindowLongW(above, GWL_EXSTYLE) & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(above, &pid);
        // A widget's own popups (menu, editor) and glass do not cover it.
        if (pid == GetCurrentProcessId() && (GetWindow(above, GW_OWNER) == window || SurfaceOwner(above))) continue;
        RECT other{}, overlap{};
        if (GetWindowRect(above, &other) && IntersectRect(&overlap, &bounds, &other)) return true;
    }
    return false;
}
inline bool Above(HWND window, HWND other) {
    if (!window || !other) return false;
    for (HWND below = GetWindow(window, GW_HWNDNEXT); below; below = GetWindow(below, GW_HWNDNEXT))
        if (below == other) return true;
    return false;
}
inline thread_local HWND foregroundDesktop = nullptr;
inline thread_local HWND verifiedInteractionDesktop = nullptr;
inline thread_local HWND passiveDesktopHost=nullptr;
inline thread_local ULONGLONG passiveDesktopUntil=0;
inline HWND PassiveDesktopHost(HWND active,bool fixture=false){
    if(active)return nullptr;
    // Explorer can temporarily report no foreground after a widget click or
    // menu dismissal, even for several seconds. A still-verified desktop
    // interaction remains the desktop until a real foreground invalidates it.
    // A newly verified Explorer host takes precedence over an older lease.
    // Never fall back to an older WorkerW after that provenance changes.
    HWND held=foregroundDesktop&&foregroundDesktop==verifiedInteractionDesktop?foregroundDesktop:nullptr;
    if(!held&&passiveDesktopHost&&GetTickCount64()<passiveDesktopUntil)held=passiveDesktopHost;
    return held&&ForegroundIconHost(held,nullptr,fixture)==held?held:nullptr;
}
inline bool IsDesktopForegroundWindow(HWND window, HWND host) {
    if (!window || !host) return false;
    if (window == host || GetAncestor(window, GA_ROOT) == host) return true;
    DWORD shellPid = 0, hostPid = 0, windowPid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shellPid);
    GetWindowThreadProcessId(host, &hostPid);
    GetWindowThreadProcessId(window, &windowPid);
    wchar_t name[32]{};
    return shellPid && shellPid == hostPid && shellPid == windowPid &&
        GetClassNameW(window, name, 32) && (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW"));
}
inline bool OwnDesktopInteraction(HWND window) {
    window=GetAncestor(window,GA_ROOT);
    for(unsigned depth=0;window&&depth<16;++depth) {
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        if(pid!=GetCurrentProcessId())return false;
        const auto found=window_layer::windows.find(window);
        if(found!=window_layer::windows.end()) {
            if(window_layer::ResidentDesktop(found->second))return true;
            if(found->second.kind==window_layer::Kind::ExplicitTool)return false;
            if(found->second.owner){window=found->second.owner;continue;}
        }
        if(IsDesktopWidget(window))return true;
        wchar_t name[64]{};
        if (GetClassNameW(window, name, 64) && wcscmp(name, lume::window_ids::LaunchpadClass) == 0) return true;
        const HWND surfaceOwner=SurfaceOwner(window);
        if(surfaceOwner){window=surfaceOwner;continue;}
        // Native system menus may borrow a widget's owner. Arbitrary dialog
        // windows (IFileDialog, settings, etc.) must not inherit desktop intent.
        if(lume::window_ids::IsClass(window,L"#32768")||
           lume::window_ids::IsClass(window,lume::window_ids::WidgetMenuClass)||
           GetPropW(window,L"LumeLaunchpadSearch")){
            window=GetWindow(window,GW_OWNER);continue;
        }
        return false;
    }
    return false;
}
inline bool IsDesktopInteractionForeground(HWND window,HWND host) {
    // Widget menus and the launchpad keep an existing desktop interaction
    // without bringing back applications that Explorer covered with Win+D.
    // They can also open while an application covers the desktop.
    return IsDesktopForegroundWindow(window,host)||
        (host&&(PassiveDesktopHost(window)==host||(foregroundDesktop==host&&OwnDesktopInteraction(window))));
}
inline HWND VerifiedInteractionHost(HWND foreground,HWND held,bool fixture=false){
    if(const HWND exact=ForegroundIconHost(foreground,nullptr,fixture))return exact;
    if(const HWND passive=PassiveDesktopHost(foreground,fixture))return passive;
    if(held&&ForegroundIconHost(held,nullptr,fixture)==held&&
        (OwnDesktopInteraction(foreground)||IsDesktopForegroundWindow(foreground,held)))return held;
    return nullptr;
}
inline bool DesktopForeground(HWND host = Host()) {
    const HWND foreground = GetForegroundWindow();
    if (!host) return false;
    if(FixtureDesktopHost(host))return foregroundDesktop==host||IsDesktopForegroundWindow(foreground,host);
    // A queued old foreground event must not override an ordinary app that
    // has already become the actual foreground.
    return IsDesktopInteractionForeground(foreground,host);
}
// Explorer can temporarily rise above the manager during desktop transitions.
// The manager remains a ceiling even when it is below the selected host.
inline HWND ManagerCeiling() {
    HWND result = nullptr;
    EnumWindows([](HWND window, LPARAM out) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId() || !IsWindowVisible(window) || IsIconic(window)) return TRUE;
        wchar_t name[64]{};
        if (GetClassNameW(window, name, 64) && wcscmp(name, lume::window_ids::ManagerClass) == 0)
            *reinterpret_cast<HWND*>(out) = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    if (!result) return nullptr;
    const HWND manager = result;
    for (HWND below = GetWindow(manager, GW_HWNDNEXT); below; below = GetWindow(below, GW_HWNDNEXT))
        if (IsWindowVisible(below) && GetPropW(below, lume::window_ids::GlassSurfaceOwnerProp) == manager) result = below;
    return result;
}
// Every normal application is a ceiling, including one Explorer temporarily
// moved below the desktop host. Never exempt an entire process: manager windows
// in this process must still cover its desktop widgets.
inline HWND ApplicationCeiling(HWND host,bool verifiedDesktop=false,HWND excluded=nullptr) {
    struct Scan { HWND host,last,excluded; bool desktop,verified; } scan{host,nullptr,excluded,verifiedDesktop||DesktopForeground(host),verifiedDesktop};
    const auto consider=[](HWND window, LPARAM data) -> BOOL {
        auto& s = *reinterpret_cast<Scan*>(data);
        if (s.desktop && window == s.host) return FALSE;
        if (window == s.host || window==s.excluded || !IsWindowVisible(window) || IsIconic(window) || InDesktopLayer(window) ||
            window_layer::DesktopFamily(window) || window_layer::ShellDesktop(window) || NotificationSink(window) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST)) return TRUE;
        // A known owned desktop menu is never its own application ceiling,
        // even if its subclass registration was unavailable on a private test
        // desktop. Ordinary dialogs still remain ceilings.
        if(s.verified&&lume::window_ids::IsClass(window,lume::window_ids::WidgetMenuClass)&&OwnDesktopInteraction(window))
            return TRUE;
        // Native CS_DROPSHADOW creates a separate same-thread SysShadow
        // immediately under its menu. It is transparent decoration, not an
        // ordinary application ceiling. Require the verified menu scan, exact
        // class/thread and passive uncaptioned popup styles; all real app and
        // file-dialog ceilings remain unchanged.
        if(s.verified&&s.excluded&&lume::window_ids::IsClass(s.excluded,lume::window_ids::WidgetMenuClass)&&
            lume::window_ids::IsClass(window,L"SysShadow")&&!GetWindow(window,GW_OWNER)&&
            GetWindowThreadProcessId(window,nullptr)==GetWindowThreadProcessId(s.excluded,nullptr)){
            const auto style=GetWindowLongPtrW(window,GWL_STYLE),ex=GetWindowLongPtrW(window,GWL_EXSTYLE);
            constexpr LONG_PTR shadow=WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW;
            if((style&WS_POPUP)&&!(style&WS_CAPTION)&&(ex&shadow)==shadow)return TRUE;
        }
        // Explorer may put the default (uncaptioned) IME infrastructure
        // window immediately above its desktop. It isn't an application.
        if(s.verified && !(GetWindowLongPtrW(window,GWL_STYLE)&WS_CAPTION) &&
            lume::window_ids::IsClass(window,L"IME"))return TRUE;
        DWORD cloak = 0; RECT bounds{};
        if (!GetWindowRect(window, &bounds) || IsRectEmpty(&bounds) ||
            (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak, sizeof(cloak))) && cloak)) return TRUE;
        s.last = window; return TRUE;
    };
    if(verifiedDesktop){
        // The verified foreground WorkerW can be absent from an EnumWindows
        // API snapshot. Walk its actual preceding siblings, nearest first.
        for(HWND above=GetWindow(host,GW_HWNDPREV);above;above=GetWindow(above,GW_HWNDPREV)){
            consider(above,reinterpret_cast<LPARAM>(&scan));
            if(scan.last)break;
        }
    }else EnumWindows(consider,reinterpret_cast<LPARAM>(&scan));
    return scan.last;
}
// Directly below a widget: its display window, then its glass.
inline void KeepOwnedGlassBelow(HWND owner) {
    struct Search { HWND owner, glass, display; } search{owner, nullptr, nullptr};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId()) return TRUE;
        if (!result.glass && GetPropW(window, lume::window_ids::GlassSurfaceOwnerProp) == result.owner) result.glass = window;
        if (!result.display && GetPropW(window, lume::window_ids::DesktopCompanionOwnerProp) == result.owner)
            result.display = window;
        return !(result.glass && result.display);
    }, reinterpret_cast<LPARAM>(&search));
    HWND above = owner;
    for (const HWND surface : {search.display, search.glass}) {
        if (!surface || !IsWindowVisible(surface)) continue;
        if (GetWindow(above, GW_HWNDNEXT) != surface) {
            const bool otherThread = GetWindowThreadProcessId(surface, nullptr) != GetCurrentThreadId();
            if (surface == search.glass && otherThread) {
                // WGC can block this worker in a compositor RPC. Waiting for
                // its window procedure here freezes every desktop component.
                // The worker resolves its current family order when it resumes;
                // repeated Explorer events leave at most one request queued.
                if (!GetPropW(surface, lume::window_ids::GlassRestackPendingProp)) {
                    const bool marked = SetPropW(surface, lume::window_ids::GlassRestackPendingProp,
                        reinterpret_cast<HANDLE>(1)) != FALSE;
                    if (!PostMessageW(surface, lume::window_ids::GlassRestackMessage, 0, 0) && marked)
                        RemovePropW(surface, lume::window_ids::GlassRestackPendingProp);
                }
            } else {
                SetWindowPos(surface, above, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                    (otherThread ? SWP_ASYNCWINDOWPOS : 0));
            }
        }
        above = surface;
    }
}
// Set while Place() restacks, so Changing() lets that move through.
inline thread_local HWND placingWindow = nullptr;
inline thread_local HWND pairedPlacementWindow = nullptr;
// A single same-thread deferred transaction may authorize exactly its
// verified desktop participants, never unrelated or newly activated HWNDs.
struct DesktopBatchPlacement {
    HWND host;
    HWND (WINAPI* foreground)();
    const std::vector<HWND>& members;
};
inline thread_local const DesktopBatchPlacement* activeDesktopBatch=nullptr;
inline bool BatchPlacementMember(HWND window) {
    return activeDesktopBatch&&std::find(activeDesktopBatch->members.begin(),activeDesktopBatch->members.end(),window)!=
        activeDesktopBatch->members.end();
}
inline bool IsPlacing(HWND window) {
    return window==placingWindow||window==pairedPlacementWindow||BatchPlacementMember(window);
}
// Retained for existing callers; selection never grants cross-application order.
inline thread_local HWND selectedWidget = nullptr;
inline void RequestAll(bool immediate = false);
// Ignore implicit activation/owned-popup reorders. Place() and a direct
// Select() authorize only their own HWND, including during nested messages.
inline void Changing(LPARAM l) {
    auto* position = reinterpret_cast<WINDOWPOS*>(l);
    if(!position||(position->flags&SWP_NOZORDER))return;
    if(BatchPlacementMember(position->hwnd)){
        const auto& batch=*activeDesktopBatch;
        const HWND active=batch.foreground();
        const bool fixture=batch.foreground!=&GetForegroundWindow;
        if(!IsWindowVisible(batch.host)||window_layer::Suppressed(position->hwnd)||
            (VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)!=batch.host&&
             !IsDesktopForegroundWindow(active,batch.host)))position->flags|=SWP_NOZORDER;
    }else if(!IsPlacing(position->hwnd))position->flags|=SWP_NOZORDER;
}
// An owned popup (search box, title editor) sits directly above its owner,
// not at the top of the Z-order where it would float over other programs.
inline void KeepAbove(HWND popup, HWND owner) {
    const HWND above = GetWindow(owner, GW_HWNDPREV);
    if (above != popup)
        SetWindowPos(popup, above ? above : HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
struct PlacementScope {
    HWND previous, previousPair;
    explicit PlacementScope(HWND current) : previous(placingWindow), previousPair(pairedPlacementWindow) {
        placingWindow=current;pairedPlacementWindow=nullptr;
    }
    ~PlacementScope(){placingWindow=previous;pairedPlacementWindow=previousPair;}
};
// Authorize only the matching pair during one deferred z-order transaction.
struct PlacementPairScope {
    PlacementScope scope;
    PlacementPairScope(HWND first,HWND second):scope(first){pairedPlacementWindow=second;}
};
// raise: move to the top of the window's band even when it already sits in it.
struct VerifiedDesktopOrder {
    HWND host;
    HWND (WINAPI* foreground)();
    decltype(&SetWindowPos) position=&SetWindowPos;
};
namespace detail {
inline bool TryBatchForActualDesktop(HWND host,HWND (WINAPI* foreground)()=&GetForegroundWindow);
}
inline void Place(HWND window,bool show,bool raise=false,bool hideOnFailure=true,const VerifiedDesktopOrder* verified=nullptr);
// A click only changes order inside the desktop band, never above applications.
inline void Select(HWND window) {
    if (!IsDesktopWidget(window) || !IsWindowVisible(window) || AtBottom(window)) return;
    selectedWidget = window;
    Place(window, false, true);
}
// A click on a Lume desktop surface that is not a widget (the Dock): a widget
// lifted over an application returns to the desktop layer.
inline void Deselect() {
    if (!selectedWidget) return;
    selectedWidget = nullptr;
    RequestAll();
}
inline void ManagerSelected() {
    selectedWidget = nullptr;
    // The manager's own WM_MOUSEACTIVATE/WM_ACTIVATE precedes the asynchronous
    // shell WinEvent: end the desktop exemption immediately.
    foregroundDesktop=nullptr;verifiedInteractionDesktop=nullptr;
    passiveDesktopHost=nullptr;passiveDesktopUntil=0;
    RequestAll();
}
inline void Forget(HWND window) {
    if (selectedWidget == window) selectedWidget = nullptr;
}
// A hidden, unowned normal window gives desktop restorations a concrete
// insert-after sibling even when Explorer is the highest non-topmost window.
// Creation places a top-level window at the top of its normal band without
// showing or activating it. Keep it until Explorer moves above it; recreating
// it after every placement would feed the Dock's create/destroy event hooks.
class DesktopPlacementAnchor {
public:
    ~DesktopPlacementAnchor() { Reset(); }
    HWND Get() const { return window_; }
    void Reset() {
        const HWND old = window_; window_ = nullptr;
        if (old && IsWindow(old) && GetWindowThreadProcessId(old, nullptr) == GetCurrentThreadId())
            DestroyWindow(old);
    }
    HWND AboveHost(HWND host) {
        if (!host || !IsWindow(host)) return nullptr;
        if (Valid(host)) return window_;
        if (!Owned()) {
            Reset();
            window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                L"ayu desktop placement anchor", WS_POPUP | WS_DISABLED,
                0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        }
        // Show Desktop (Win+D) raises Explorer to the top of the normal band,
        // and a window this background process creates or raises with
        // HWND_TOP stays below it. Leaving the topmost band is always honoured
        // and lands at the top of the normal band: above the raised desktop.
        if (Owned() && !Valid(host)) {
            constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
            SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, flags);
            SetWindowPos(window_, HWND_NOTOPMOST, 0, 0, 0, 0, flags);
        }
        if (!Valid(host)) Reset();
        return window_;
    }
private:
    bool Owned() const {
        return window_ && IsWindow(window_) && GetWindowThreadProcessId(window_, nullptr) == GetCurrentThreadId();
    }
    bool Valid(HWND host) const {
        return window_ && IsWindow(window_) &&
            GetWindowThreadProcessId(window_, nullptr) == GetCurrentThreadId() &&
            !IsWindowVisible(window_) && !GetWindow(window_, GW_OWNER) &&
            !(GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST) && Above(window_, host);
    }
    HWND window_ = nullptr;
};
inline thread_local DesktopPlacementAnchor desktopPlacementAnchor;
// Placement is a z-order request. Windows refuses it when the insert-after
// window belongs to a higher-integrity or protected process (a system overlay
// sitting right above the desktop), and the refusal covers the whole call --
// including its show -- with ERROR_ACCESS_DENIED. Fall back to the desktop
// host only. If that also fails, hide instead of trying higher applications.
inline bool FailedPlacementMayRemainVisible(HWND window,HWND host,HWND active,bool fixture=false) {
    if(!IsWindowVisible(window)||!IsDesktopWidget(window)||BandOf(window)==Band::Dock||
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    const bool verified=host&&VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==host;
    const HWND ceiling=ApplicationCeiling(host,verified);
    // A real ordinary foreground must remain above the widget even if its
    // appearance changed while EnumWindows was gathering the ceiling.
    if(!verified&&active&&!OwnDesktopInteraction(active)){
        const HWND root=GetAncestor(active,GA_ROOT);
        if(root&&IsWindowVisible(root)&&!IsIconic(root)&&!Above(root,window))return false;
    }
    // Keep a visible widget eligible for the next desktop repair, but never
    // leave it above a known normal application or exempt an unverified host.
    return ceiling?Above(ceiling,window):verified;
}
inline bool RequestPlacement(HWND window, HWND anchor, UINT flags, HWND host, bool hideOnFailure = true,
    decltype(&SetWindowPos) position=&SetWindowPos,HWND (WINAPI* foreground)()=&GetForegroundWindow) {
    if(anchor&&anchor!=HWND_BOTTOM&&anchor!=HWND_TOPMOST&&anchor!=HWND_NOTOPMOST&&
       (GetWindowLongPtrW(anchor,GWL_EXSTYLE)&WS_EX_TOPMOST)) {
        const HWND ceiling=ApplicationCeiling(host);
        anchor=ceiling?ceiling:HWND_TOP;
    }
    if (!(flags & SWP_NOZORDER) && anchor == HWND_TOP && host && DesktopForeground(host)) {
        if (const HWND ceiling = ApplicationCeiling(host)) anchor = ceiling;
        else if (const HWND sibling = desktopPlacementAnchor.AboveHost(host)) {
            // Creating the sibling can dispatch messages. A newly raised app
            // remains the upper boundary even if desktop state changed meanwhile.
            const HWND currentCeiling = ApplicationCeiling(host);
            anchor = currentCeiling ? currentCeiling : sibling;
        }
    }
    if (position(window, anchor, 0, 0, 0, 0, flags)) return true;
    // The desktop host keeps the window in its own layer (below applications),
    // so it is the correct fallback; walking up would insert the widget under
    // some application and leave it above the ones below that.
    if (host && host != anchor && position(window, host, 0, 0, 0, 0, flags)) return true;
    // Failure cannot grant permission to rise above a protected/system anchor.
    // Only an already-safe widget may wait visibly for the next placement.
    if(hideOnFailure&&!FailedPlacementMayRemainVisible(window,host,foreground(),foreground!=&GetForegroundWindow))
        position(window, HWND_BOTTOM, 0, 0, 0, 0, (flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW);
    return false;
}
inline HWND VerifiedDesktopCeiling(HWND window,HWND host) {
    HWND limit=ApplicationCeiling(host,true);
    if(const HWND band=BandCeiling(window,host);band&&(!limit||Above(limit,band)))limit=band;
    return limit;
}
inline bool MoveAboveVerifiedDesktop(HWND window,HWND preferred,UINT flags,const VerifiedDesktopOrder& verified) {
    const HWND host=verified.host;
    const auto valid=[&]{
        const auto active=verified.foreground();
        const bool fixture=verified.foreground!=&GetForegroundWindow;
        return IsWindowVisible(window)&&!IsIconic(window)&&!window_layer::Suppressed(window)&&
            IsWindowVisible(host)&&(VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==host||
            (fixture&&IsDesktopForegroundWindow(active,host)));
    };
    const auto correct=[&]{
        const HWND limit=VerifiedDesktopCeiling(window,host);
        return Above(window,host)&&(!limit||Above(limit,window));
    };
    if(!valid())return false;
    const HWND initialLimit=VerifiedDesktopCeiling(window,host);
    if(preferred&&Above(preferred,host)&&(!initialLimit||preferred==initialLimit||Above(initialLimit,preferred))&&
        !(GetWindowLongPtrW(preferred,GWL_EXSTYLE)&WS_EX_TOPMOST)){
        if(verified.position(window,preferred,0,0,0,0,flags)&&valid()&&correct())return true;
    }
    if(!valid())return false;
    const HWND sibling=desktopPlacementAnchor.AboveHost(host);
    if(!sibling||!valid())return false;
    HWND limit=VerifiedDesktopCeiling(window,host);
    if(limit&&!Above(limit,sibling)){
        // Move only the unowned hidden sibling here, never raise the widget
        // through a normal application or a higher desktop widget's band.
        verified.position(sibling,limit,0,0,0,0,flags);
    }
    if(!valid()||!Above(sibling,host)||(GetWindowLongPtrW(sibling,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    limit=VerifiedDesktopCeiling(window,host);
    if(limit&&!Above(limit,sibling))return false;
    return verified.position(window,sibling,0,0,0,0,flags)&&valid()&&correct();
}
inline HWND OrdinaryVerifiedDesktopHost(HWND window,bool show,bool raise,HWND foreground,bool testFixture=false){
    (void)raise; // selection changes only the verified desktop band, never the app ceiling
    if(show||!IsWindowVisible(window)||IsIconic(window)||!IsDesktopWidget(window)||
        !window_layer::WantsShowDesktopRecovery(window)||window_layer::Suppressed(window)||
        (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))return nullptr;
    return VerifiedInteractionHost(foreground,verifiedInteractionDesktop,testFixture);
}
inline void Place(HWND window,bool show,bool raise,bool hideOnFailure,const VerifiedDesktopOrder* verified) {
    Trace("widget.place.begin",window,verified?verified->host:nullptr,0,0,0,0,
        (show?1u:0u)|(raise?2u:0u)|(hideOnFailure?4u:0u));
    TraceExit widgetExit{"widget.place.end",window,nullptr};
    // A later ordinary module restack must not undo the fast correction by
    // slipping below a different fallback host from an incomplete enumeration.
    const VerifiedDesktopOrder ordinary{verified?nullptr:OrdinaryVerifiedDesktopHost(window,show,raise,GetForegroundWindow()),
                                        &GetForegroundWindow};
    // A queued ordinary restack can run after Explorer really took the
    // foreground but before its delayed EVENT_SYSTEM_FOREGROUND notification.
    // Batch only the already-visible covered roots; no nested fallback sends.
    if(ordinary.host&&!raise&&Above(ordinary.host,window)&&
        detail::TryBatchForActualDesktop(ordinary.host)&&Above(window,ordinary.host))return;
    if(ordinary.host)verified=&ordinary;
    PlacementScope scope(window);
    if(show&&window_layer::Suppressed(window))window_layer::WantVisible(window);
    if (window_layer::Suppressed(window)) return;
    // Calendar/weather own even-hidden topmost tooltip windows. Windows must
    // not reorder that owner group as a side effect of moving a glass/widget.
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                       (show ? SWP_SHOWWINDOW : 0);
    const HWND host=verified?verified->host:Host();
    const auto placeAfter=[&](HWND anchor,UINT placementFlags){
        return verified?MoveAboveVerifiedDesktop(window,anchor,placementFlags,*verified):
            RequestPlacement(window,anchor,placementFlags,host,hideOnFailure);
    };
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST)
        SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, flags & ~SWP_SHOWWINDOW);
    HWND ceiling=ApplicationCeiling(host,verified!=nullptr);
    if(selectedWidget && selectedWidget!=window && IsWindowVisible(selectedWidget) &&
       (!verified||Above(selectedWidget,host)) &&
       BandOf(selectedWidget)==BandOf(window) && (!ceiling || !Above(selectedWidget,ceiling)))ceiling=selectedWidget;
    // Show Desktop raises Explorer above still-visible application windows.
    // Those covered windows are no longer a ceiling until an app is restored.
    if (DesktopForeground(host) && Above(host, ceiling)) ceiling = nullptr;
    if (!host) { placeAfter(HWND_BOTTOM,flags); KeepOwnedGlassBelow(window); return; }
    if (AtBottom(window)) {
        // Right below the lowest of Lume's other desktop windows (Dock, widgets,
        // their glass), found walking up from the host. Inserting after one of
        // our own windows cannot be refused; inserting after a foreign window
        // above the host (a wallpaper or overlay) can be, and the usual
        // walk-up fallback would then lift this clear window over the Dock and
        // even over applications. Stop at the first application window.
        HWND anchor = nullptr, first = nullptr;
        for (HWND above = GetWindow(host, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
            if (SameFamily(window, above)) continue;
            if (!IsWindowVisible(above)) continue;
            if (!first) first = above;
            DWORD pid = 0;
            GetWindowThreadProcessId(above, &pid);
            if (pid == GetCurrentProcessId()) {
                if (InDesktopLayer(above)) { anchor = above; break; }
                continue;
            }
            if ((GetWindowLongW(above, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) break;
        }
        if (!anchor) anchor = first;
        if (ceiling && (!anchor || Above(anchor, ceiling))) anchor = ceiling;
        // Already directly below the anchor: leave the order alone.
        HWND below = anchor ? GetWindow(anchor, GW_HWNDNEXT) : nullptr;
        while (below && below != window && !IsWindowVisible(below)) below = GetWindow(below, GW_HWNDNEXT);
        if (!anchor || below == window) {
            if (show) placeAfter(nullptr,flags | SWP_NOZORDER);
            KeepOwnedGlassBelow(window);
            return;
        }
        // Never fall back to a higher anchor: keep the order rather than rise.
        placeAfter(anchor,flags);
        KeepOwnedGlassBelow(window);
        return;
    }
    // Already in the layer directly above the host, under every window of a
    // higher band: leave the order alone. Inserting after the window above
    // the host would put the widget below its own glass surface, and the
    // surface would then jump back (flicker).
    const bool reorder = (raise&&!(verified&&BandOf(window)==Band::Shelf)) || BandViolated(window, host);
    HWND after = GetWindow(host, GW_HWNDPREV);
    for (; after && InDesktopLayer(after); after = GetWindow(after, GW_HWNDPREV)) {
        if (after != window || Above(window, ceiling) || reorder) continue;
        if (show && !IsWindowVisible(window)) {
            // ShowWindow(SW_SHOWNA) raises a hidden top-level window to the
            // top of the normal band. That would put a recovered Dock above
            // the manager even though its layer slot was below it. Show it
            // explicitly below the ceiling (or its previous upper neighbor)
            // instead, so a recovery never changes the layer.
            const HWND anchor = ceiling ? ceiling : GetWindow(window, GW_HWNDPREV);
            placeAfter(anchor,flags | SWP_SHOWWINDOW);
        } else if (show) {
            placeAfter(nullptr,flags | SWP_NOZORDER);
        }
        KeepOwnedGlassBelow(window);
        return;
    }
    // Below a higher band (the organizer, the Dock): directly under its
    // lowest window. Inserting after one of our own windows cannot be refused.
    if (const HWND upper = BandCeiling(window, host); upper && (!ceiling || !Above(upper, ceiling))) {
        placeAfter(upper,flags);
        KeepOwnedGlassBelow(window);
        return;
    }
    // Otherwise join the top of that layer, above every glass surface in it.
    // A non-topmost window cannot be inserted after a topmost one (Windows
    // ignores that); the top of the normal band is the same place.
    if (ceiling && (!after || Above(after, ceiling))) after = ceiling;
    const bool band = !after || (GetWindowLongW(after, GWL_EXSTYLE) & WS_EX_TOPMOST);
    // While the desktop is shown (Win+D, taskbar corner) Explorer holds the
    // foreground and Windows ignores HWND_TOP from a background process, so
    // the widget would stay under the raised desktop. Inserting after the
    // window directly above the host is still honoured.
    placeAfter(band ? HWND_TOP : after,flags);
    KeepOwnedGlassBelow(window);
}
inline thread_local bool restackingDesktop = false;
namespace detail {
// When Explorer raises WorkerW over the entire resident layer, moving each
// HWND separately exposes partially repaired frames. Use one native z-order
// transaction for the wholly covered same-thread root families only. Mixed
// order, foreign/owned surfaces and worker-thread glass retain the existing
// conservative per-widget fallback.
inline bool VerifiedDockPreview(HWND window,HWND icons){
    if(!window||!icons||!lume::window_ids::IsClass(window,L"LumeNativeDockPreview")||
        !lume::window_ids::IsClass(icons,lume::window_ids::DockIconsClass)||
        GetWindow(window,GW_OWNER)!=icons||GetWindowThreadProcessId(window,nullptr)!=GetCurrentThreadId()||
        GetWindowThreadProcessId(icons,nullptr)!=GetCurrentThreadId()||
        !IsWindowVisible(window)||IsIconic(window)||window_layer::Suppressed(window))return false;
    const auto found=window_layer::windows.find(window);
    if(found==window_layer::windows.end()||found->second.kind!=window_layer::Kind::Popup||found->second.owner!=icons)return false;
    const auto style=GetWindowLongPtrW(window,GWL_STYLE),ex=GetWindowLongPtrW(window,GWL_EXSTYLE);
    constexpr LONG_PTR required=WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE;
    return (style&WS_POPUP)&&!(style&(WS_CHILD|WS_CAPTION))&&
        (ex&required)==required&&!(ex&WS_EX_TOPMOST);
}
inline HWND NextVisibleSibling(HWND window){
    for(window=GetWindow(window,GW_HWNDNEXT);window&&!IsWindowVisible(window);window=GetWindow(window,GW_HWNDNEXT)){}
    return window;
}
// Take one real sibling-list snapshot per validation stage; EnumWindows can
// temporarily omit the actual foreground WorkerW. Repeated Above() walks
// were taking 2.8-15.7ms during real Explorer transitions with hundreds
// of ordinary HWNDs. Snapshot candidates only; live recheck before commit.
struct ZOrderSnapshot {
    std::vector<HWND> order;
    std::unordered_map<HWND,std::size_t> rank;
    explicit ZOrderSnapshot(HWND host){
        if(!host)return;
        constexpr std::size_t limit=8192;
        std::vector<HWND> above;
        for(HWND window=GetWindow(host,GW_HWNDPREV);window&&above.size()<limit;
            window=GetWindow(window,GW_HWNDPREV))above.push_back(window);
        if(above.size()==limit)return;
        order.assign(above.rbegin(),above.rend());
        order.push_back(host);
        for(HWND window=GetWindow(host,GW_HWNDNEXT);window&&order.size()<limit;
            window=GetWindow(window,GW_HWNDNEXT))order.push_back(window);
        if(order.size()==limit){order.clear();return;}
        rank.reserve(order.size());
        for(std::size_t i=0;i<order.size();++i)if(!rank.emplace(order[i],i).second){rank.clear();order.clear();return;}
    }
    bool Contains(HWND window)const{return rank.find(window)!=rank.end();}
    bool Above(HWND window,HWND other)const{
        const auto a=rank.find(window),b=rank.find(other);
        return a!=rank.end()&&b!=rank.end()&&a->second<b->second;
    }
};
inline bool BatchCoveredDesktop(HWND host,HWND (WINAPI* foreground)(),const std::vector<HWND>& covered,bool dockBelowHost){
    Trace("batch.begin",host,nullptr,0,0,0,0,covered.size());
    TraceExit batchExit{"batch.end",host,nullptr};
    const auto veto=[&](const char* reason,HWND culprit=nullptr){
        Trace(reason,host,culprit);return false;
    };
    if(covered.size()<2)return veto("batch.veto.count");
    const bool fixture=foreground!=&GetForegroundWindow;
    const auto permitted=[&]{
        const HWND active=foreground();
        return IsWindowVisible(host)&&(VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==host||
            IsDesktopForegroundWindow(active,host));
    };
    if(!permitted())return veto("batch.veto.host");
    const ZOrderSnapshot initial(host);
    Trace("batch.snapshot.initial",host,nullptr,0,0,0,0,initial.order.size());
    if(!initial.Contains(host))return veto("batch.veto.snapshot");
    std::vector<HWND> roots=covered;
    const auto eligible=[&](HWND window,const ZOrderSnapshot& snapshot){
        return window&&GetWindowThreadProcessId(window,nullptr)==GetCurrentThreadId()&&
            IsWindowVisible(window)&&!IsIconic(window)&&!window_layer::Suppressed(window)&&
            !GetWindow(window,GW_OWNER)&&!(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
            snapshot.Contains(window)&&window!=host;
    };
    // No separate Dock placement: include both covered normal layers or
    // neither. If the Dock's own watcher already repaired its whole pair,
    // keep it fixed as the upper band while batching the covered widgets.
    HWND fixedDockIcons=nullptr,fixedDockBar=nullptr;
    const HWND icons=FindWindowW(lume::window_ids::DockIconsClass,nullptr);
    const HWND bar=FindWindowW(lume::window_ids::DockBarClass,nullptr);
    if(dockBelowHost){
        if(!eligible(icons,initial)||!initial.Above(host,icons))return veto("batch.veto.dock-pair",icons);
        if(!eligible(bar,initial)||!initial.Above(host,bar))return veto("batch.veto.dock-pair",bar);
        roots.push_back(icons);roots.push_back(bar);
    }else if(icons&&bar&&GetWindowThreadProcessId(icons,nullptr)==GetCurrentThreadId()&&
        GetWindowThreadProcessId(bar,nullptr)==GetCurrentThreadId()&&
        IsWindowVisible(icons)&&IsWindowVisible(bar)&&!IsIconic(icons)&&!IsIconic(bar)&&
        !window_layer::Suppressed(icons)&&!window_layer::Suppressed(bar)&&
        !(GetWindowLongPtrW(icons,GWL_EXSTYLE)&WS_EX_TOPMOST)&&
        !(GetWindowLongPtrW(bar,GWL_EXSTYLE)&WS_EX_TOPMOST)&&initial.Above(icons,host)&&initial.Above(bar,host)){
        HWND next=GetWindow(icons,GW_HWNDNEXT);
        while(next&&!IsWindowVisible(next))next=GetWindow(next,GW_HWNDNEXT);
        if(next==bar){fixedDockIcons=icons;fixedDockBar=bar;}
    }
    // A queued widget restack may have repaired one resident root already.
    // Include only independently opted-in, unowned normal roots above the
    // exact host; keep their existing relative order ahead of covered peers
    // within each band. Foreign/nonopted roots and arbitrary popups still veto.
    std::vector<HWND> alreadyAbove;
    for(HWND window:initial.order){
        if(window==host)break;
        if(BandOf(window)!=Band::Dock&&IsDesktopWidget(window)&&!SurfaceOwner(window)&&
            window_layer::WantsShowDesktopRecovery(window)&&eligible(window,initial)&&
            std::find(roots.begin(),roots.end(),window)==roots.end())alreadyAbove.push_back(window);
    }
    roots.insert(roots.begin(),alreadyAbove.begin(),alreadyAbove.end());
    for(HWND root:roots)if(!eligible(root,initial))return veto("batch.veto.root",root);
    struct Families {
        const std::vector<HWND>& roots;
        std::vector<std::pair<HWND,HWND>> companions;
        HWND fixedDockIcons,fixedDockBar,host,icons;
        const ZOrderSnapshot& snapshot;
        HWND movingPreview=nullptr,fixedPreview=nullptr;
        bool unsafe=false;
    } families{roots,{},fixedDockIcons,fixedDockBar,host,icons,initial};
    EnumWindows([](HWND window,LPARAM parameter)->BOOL{
        auto& f=*reinterpret_cast<Families*>(parameter);
        if(!IsWindowVisible(window)||IsIconic(window))return TRUE;
        if(f.fixedDockIcons&&(window==f.fixedDockIcons||window==f.fixedDockBar))return TRUE;
        const auto root=std::find(f.roots.begin(),f.roots.end(),window);
        if(root!=f.roots.end())return TRUE;
        const HWND owner=SurfaceOwner(window),popupOwner=GetWindow(window,GW_OWNER);
        const bool memberOwner=owner&&std::find(f.roots.begin(),f.roots.end(),owner)!=f.roots.end();
        const bool ownedPopup=popupOwner&&std::find(f.roots.begin(),f.roots.end(),popupOwner)!=f.roots.end();
        // This exact same-thread Dock hover gallery is a registered passive
        // owned family. Include it above its icon owner when both are covered,
        // or leave the already ordered preview/Dock family fixed. No arbitrary
        // native editor, menu, drag ghost, dialog or topmost surface qualifies.
        if(popupOwner==f.icons&&VerifiedDockPreview(window,f.icons)){
            if(f.fixedDockIcons&&!f.fixedPreview&&f.snapshot.Above(window,f.host)&&
                NextVisibleSibling(window)==f.fixedDockIcons){
                f.fixedPreview=window;return TRUE;
            }
            if(ownedPopup&&!f.movingPreview&&!f.fixedDockIcons&&f.snapshot.Above(f.host,window)){
                f.movingPreview=window;return TRUE;
            }
            Trace("batch.veto.preview-split",window,popupOwner);f.unsafe=true;return FALSE;
        }
        // Other Dock glass/companions and menus retain the full family
        // fallback; never move those across their owner's band.
        if(f.fixedDockIcons&&((owner&&(owner==f.fixedDockIcons||owner==f.fixedDockBar))||
            (popupOwner&&(popupOwner==f.fixedDockIcons||popupOwner==f.fixedDockBar)))){
            Trace("batch.veto.fixed-family",window,owner?owner:popupOwner);f.unsafe=true;return FALSE;
        }
        const auto ex=GetWindowLongPtrW(window,GWL_EXSTYLE);
        // An associated owned popup or topmost companion can make Windows
        // reorder its entire owner family. Never batch across it. Unrelated
        // topmost overlays remain outside the normal desktop band.
        if(ownedPopup||((ex&WS_EX_TOPMOST)&&memberOwner)){Trace("batch.veto.owned-or-topmost",window,owner?owner:popupOwner);f.unsafe=true;return FALSE;}
        if(ex&WS_EX_TOPMOST)return TRUE;
        if(memberOwner){
            // No cross-thread material RPC in the batch, and no independently
            // owned popup that might force Windows to reorder its root.
            if(GetWindowThreadProcessId(window,nullptr)!=GetCurrentThreadId()||
                GetWindow(window,GW_OWNER)||window_layer::Suppressed(window)||
                GetPropW(window,lume::window_ids::GlassSurfaceOwnerProp)){
                Trace("batch.veto.companion-thread-or-glass",window,owner?owner:popupOwner);f.unsafe=true;return FALSE;
            }
            f.companions.emplace_back(owner,window);return TRUE;
        }
        if(IsDesktopWidget(window)||(owner&&IsDesktopWidget(owner))||
            OwnDesktopInteraction(window)){
            // Another visible normal-band desktop family (including a menu)
            // must not be silently crossed by this all-covered fast path.
            Trace("batch.veto.mixed-family",window,owner?owner:popupOwner);f.unsafe=true;return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&families));
    if(families.unsafe)return veto("batch.veto.family");
    for(const auto& pair:families.companions)if(!eligible(pair.second,initial))return veto("batch.veto.companion",pair.second);
    // Preserve the pre-raise relative order within each normal band, with the
    // explicit Dock pair ordered icons then bar, and display directly below its root.
    std::stable_sort(roots.begin(),roots.end(),[](HWND a,HWND b){return BandOf(a)>BandOf(b);});
    std::vector<HWND> order;order.reserve(roots.size()+families.companions.size()+1);
    for(HWND root:roots){
        if(root==icons&&families.movingPreview)order.push_back(families.movingPreview);
        order.push_back(root);
        for(const auto& pair:families.companions)if(pair.first==root)order.push_back(pair.second);
    }
    if(order.size()>64||!permitted())return veto("batch.veto.order-or-host");
    Trace("batch.plan.complete",host,nullptr,0,0,0,0,order.size());
    HWND ceiling=ApplicationCeiling(host,true);
    if(fixedDockIcons&&ceiling&&(!Above(ceiling,fixedDockIcons)||
        (families.fixedPreview&&!Above(ceiling,families.fixedPreview))))return veto("batch.veto.fixed-ceiling",ceiling);
    HWND anchor=fixedDockBar?fixedDockBar:ceiling?ceiling:desktopPlacementAnchor.AboveHost(host);
    if(!anchor||!permitted()||!Above(anchor,host)||(GetWindowLongPtrW(anchor,GWL_EXSTYLE)&WS_EX_TOPMOST))return veto("batch.veto.anchor",anchor);
    ceiling=ApplicationCeiling(host,true);
    if(ceiling&&anchor!=ceiling&&!Above(ceiling,anchor))return veto("batch.veto.ceiling",ceiling);
    const ZOrderSnapshot beforeCommit(host);
    Trace("batch.snapshot.commit",host,ceiling,0,0,0,0,beforeCommit.order.size());
    if(!beforeCommit.Above(anchor,host)||(ceiling&&anchor!=ceiling&&!beforeCommit.Above(ceiling,anchor)))
        return veto("batch.veto.final-anchor",anchor);
    for(HWND window:order){
        const bool valid=window==families.movingPreview?
            VerifiedDockPreview(window,icons)&&beforeCommit.Above(host,window):eligible(window,beforeCommit);
        if(!valid)return veto("batch.veto.late-eligible",window);
    }
    if(families.fixedPreview&&(!VerifiedDockPreview(families.fixedPreview,icons)||
        NextVisibleSibling(families.fixedPreview)!=icons||!Above(families.fixedPreview,host)))
        return veto("batch.veto.fixed-preview",families.fixedPreview);
    HDWP batch=BeginDeferWindowPos(static_cast<int>(order.size()));
    if(!batch)return veto("batch.veto.defer");
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
    for(HWND window:order){
        batch=DeferWindowPos(batch,window,anchor,0,0,0,0,flags);
        if(!batch)return veto("batch.veto.defer"); // Windows retires a failed deferred handle.
        anchor=window;
    }
    Trace("batch.defer.begin",host,ceiling,0,0,0,0,order.size());
    const DesktopBatchPlacement placement{host,foreground,order};
    struct BatchScope {
        const DesktopBatchPlacement* old;
        explicit BatchScope(const DesktopBatchPlacement& current):old(activeDesktopBatch){activeDesktopBatch=&current;}
        ~BatchScope(){activeDesktopBatch=old;}
    } scope(placement);
    if(!EndDeferWindowPos(batch)||!permitted())return veto("batch.veto.commit");
    const HWND limit=ApplicationCeiling(host,true);
    const ZOrderSnapshot afterCommit(host);
    if(!afterCommit.Contains(host))return veto("batch.veto.post-snapshot");
    if(families.movingPreview&&(!VerifiedDockPreview(families.movingPreview,icons)||
        NextVisibleSibling(families.movingPreview)!=icons))
        return veto("batch.veto.move-preview",families.movingPreview);
    if(families.fixedPreview&&(!VerifiedDockPreview(families.fixedPreview,icons)||
        NextVisibleSibling(families.fixedPreview)!=icons||!afterCommit.Above(families.fixedPreview,host)||
        (limit&&!afterCommit.Above(limit,families.fixedPreview))))return veto("batch.veto.fixed-preview",families.fixedPreview);
    HWND previous=nullptr;
    for(HWND window:order){
        if(!IsWindowVisible(window)||IsIconic(window)||!afterCommit.Above(window,host)||
            (limit&&!afterCommit.Above(limit,window))||(fixedDockBar&&!afterCommit.Above(fixedDockBar,window))||
            (previous&&!afterCommit.Above(previous,window))||
            (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))return veto("batch.veto.verify",window);
        if(previous){
            HWND next=GetWindow(previous,GW_HWNDNEXT);
            while(next&&!IsWindowVisible(next))next=GetWindow(next,GW_HWNDNEXT);
            if(next!=window)return veto("batch.veto.adjacency",window);
        }
        previous=window;
    }
    Trace("batch.success",host,ceiling,0,0,0,0,order.size());
    return true;
}
struct CoveredRoots {
    std::vector<HWND> widgets;
    bool dock=false;
};
inline CoveredRoots CoveredDesktopRoots(HWND host){
    CoveredRoots result;
    for(HWND window=GetWindow(host,GW_HWNDNEXT);window;window=GetWindow(window,GW_HWNDNEXT)){
        if(GetWindowThreadProcessId(window,nullptr)!=GetCurrentThreadId()||!IsWindowVisible(window)||
            IsIconic(window)||window_layer::Suppressed(window)||
            (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))continue;
        if(BandOf(window)==Band::Dock){result.dock=true;continue;}
        if(IsDesktopWidget(window)&&window_layer::WantsShowDesktopRecovery(window))
            result.widgets.push_back(window);
    }
    return result;
}
// Called at existing UI work entry points where the foreground can already
// be Explorer even though its foreground notification has not been emitted.
// Unlike a full repair, failure is side-effect-free except for the batch's
// own verified native attempt; never send a Dock message or call Place here.
inline bool TryBatchForActualDesktop(HWND host,HWND (WINAPI* foreground)()){
    const bool fixture=foreground!=&GetForegroundWindow;
    if(restackingDesktop||!host||ForegroundIconHost(foreground(),nullptr,fixture)!=host)return false;
    const auto [covered,dockBelowHost]=CoveredDesktopRoots(host);
    if(covered.size()<2)return false;
    struct Guard { ~Guard(){restackingDesktop=false;} } guard;
    restackingDesktop=true;
    Trace("repair.entry-batch",host,nullptr,0,0,0,dockBelowHost,covered.size());
    return BatchCoveredDesktop(host,foreground,covered,dockBelowHost);
}
// A late Explorer reorder can cover visible windows without minimizing or
// hiding them. Do only z-order placement here, not content refresh, rendering,
// or cross-thread messages. The normal restack machinery remains unchanged.
inline bool RepairCoveredShowDesktopWidgets(HWND host,HWND (WINAPI* foreground)()) {
    const HWND initialForeground=foreground();
    const bool fixture=foreground!=&GetForegroundWindow;
    const HWND passive=PassiveDesktopHost(initialForeground,fixture);
    host=passive?passive:ForegroundIconHost(initialForeground,host,fixture);
    const auto permitted=[&]{const auto active=foreground();return IsDesktopForegroundWindow(active,host)||
        VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==host;};
    Trace("repair.begin",host,initialForeground);
    TraceExit repairExit{"repair.end",host,initialForeground};
    if(restackingDesktop||!host||!IsWindowVisible(host)||!permitted()){
        Trace("repair.veto",host,initialForeground,0,0,0,0,restackingDesktop);return false;
    }
    const VerifiedDesktopOrder verified{host,foreground};
    struct Guard { ~Guard(){restackingDesktop=false;} } guard;
    restackingDesktop=true;
    auto [covered,dockBelowHost]=CoveredDesktopRoots(host);
    Trace("repair.covered",host,nullptr,0,0,0,dockBelowHost,covered.size());
    if(BatchCoveredDesktop(host,foreground,covered,dockBelowHost))return true;
    for(const HWND window:covered){
        if(!permitted())break;
        if(IsWindowVisible(window)&&!IsIconic(window)&&!window_layer::Suppressed(window)){
            const HWND limit=VerifiedDesktopCeiling(window,host);
            if(Above(host,window)||(limit&&!Above(limit,window))||BandViolated(window,host))
                { Trace("repair.single.begin",window,host);
                  Place(window,false,false,false,&verified);
                  Trace("repair.single.end",window,host); }
        }
    }
    // The visible Dock pair has its own verified restacker. Send a single
    // request to the icon owner only if either layer is actually covered;
    // never show a deliberately hidden Dock (Windows/native/fullscreen owner).
    if(dockBelowHost&&permitted()){
        const HWND icons=FindWindowW(lume::window_ids::DockIconsClass,nullptr);
        const HWND bar=FindWindowW(lume::window_ids::DockBarClass,nullptr);
        if(icons&&bar&&GetWindowThreadProcessId(icons,nullptr)==GetCurrentThreadId()&&
           GetWindowThreadProcessId(bar,nullptr)==GetCurrentThreadId()&&
           IsWindowVisible(icons)&&IsWindowVisible(bar)&&!IsIconic(icons)&&!IsIconic(bar)&&
           !window_layer::Suppressed(icons)&&!window_layer::Suppressed(bar)&&
           (Above(host,icons)||Above(host,bar)||GetWindow(icons,GW_HWNDNEXT)!=bar))
            { Trace("repair.dock.begin",icons,bar);SendMessageW(icons,Message(),0,0);
              Trace("repair.dock.end",icons,bar); }
    }
    return !covered.empty()||dockBelowHost;
}
// A click between a verified desktop and one of its own windows is not
// an application-to-desktop transition. In particular it must not extend
// the late Explorer raise-recovery timer merely because the HWND changed.
inline bool SameVerifiedDesktopFocus(HWND verified,HWND host,HWND before,HWND after){
    if(!host||verified!=host||!after)return false;
    const auto within=[&](HWND window){return window&&(IsDesktopForegroundWindow(window,host)||OwnDesktopInteraction(window));};
    return within(before)&&within(after);
}
inline bool DesktopReturnPolicyUnchanged(const window_layer::Context& old,const window_layer::Context& now,bool oldIdle,bool newIdle){
    if(oldIdle!=newIdle||old.foreignForeground!=now.foreignForeground||old.allDisplays!=now.allDisplays||
       old.exclusive!=now.exclusive||old.screenshotCapture!=now.screenshotCapture||old.fullscreen.size()!=now.fullscreen.size())return false;
    for(std::size_t i=0;i<old.fullscreen.size();++i)
        if(!EqualRect(&old.fullscreen[i],&now.fullscreen[i]))return false;
    return true;
}
inline bool HasHiddenDesktopRecovery(){
    for(const auto& item:window_layer::windows){
        const HWND window=item.first;
        if(IsWindow(window)&&window_layer::WantsShowDesktopRecovery(window)&&!window_layer::Suppressed(window)&&
           (!IsWindowVisible(window)||IsIconic(window)))return true;
    }
    return false;
}
inline bool ShouldBroadcastDesktopFocus(bool sameDesktop,const window_layer::Context& old,const window_layer::Context& now,bool oldIdle,bool newIdle){
    return !sameDesktop||!DesktopReturnPolicyUnchanged(old,now,oldIdle,newIdle)||HasHiddenDesktopRecovery();
}
inline HWND CurrentForegroundEvent(HWND delivered,HWND actual) {
    return actual?actual:delivered;
}
inline bool DesktopHostReorder(HWND host,HWND target,DWORD event,LONG object,LONG child) {
    return host&&target&&event==EVENT_OBJECT_REORDER&&child==CHILDID_SELF&&(object==OBJID_WINDOW||object==OBJID_CLIENT)&&
        (target==host||target==GetAncestor(host,GA_PARENT));
}
// Explorer can emit the desktop-parent reorder before its delayed WorkerW
// foreground event. Only the real live foreground icon host (or an already
// verified desktop interaction) can establish this event's host proof.
inline HWND VerifiedReorderHost(HWND cached,HWND target,DWORD event,LONG object,LONG child,
                               HWND active,bool fixture=false){
    if(!target||event!=EVENT_OBJECT_REORDER||child!=CHILDID_SELF||
        (object!=OBJID_WINDOW&&object!=OBJID_CLIENT))return nullptr;
    const bool known=DesktopHostReorder(cached,target,event,object,child);
    if(!known&&target!=GetDesktopWindow()&&target!=active)return nullptr;
    const HWND exact=ForegroundIconHost(active,nullptr,fixture);
    if(DesktopHostReorder(exact,target,event,object,child))return exact;
    if(known&&ForegroundIconHost(cached,nullptr,fixture)==cached&&
        (VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==cached||
         IsDesktopForegroundWindow(active,cached)))return cached;
    return nullptr;
}
inline void RequestAllImpl(bool immediate, HWND (WINAPI* foreground)()) {
    Trace("request-all.begin",nullptr,nullptr,0,0,0,0,immediate);
    TraceExit requestExit{"request-all.end",nullptr,nullptr};
    if(!restackingDesktop){
        if(const HWND exact=ForegroundIconHost(foreground(),nullptr,foreground!=&GetForegroundWindow))
            TryBatchForActualDesktop(exact,foreground);
    }
    if(const HWND passive=PassiveDesktopHost(foreground(),foreground!=&GetForegroundWindow)){
        RepairCoveredShowDesktopWidgets(passive,foreground);return;
    }
    // Explorer may raise the desktop during Win+D before queued widget
    // messages or the fallback timer run. Our own UI-thread windows can
    // repair their order now; never wait on another window/render thread.
    const bool direct = immediate && !restackingDesktop;
    struct Scope {
        bool previous;
        explicit Scope(bool value) : previous(restackingDesktop) { if (value) restackingDesktop = true; }
        ~Scope() { restackingDesktop = previous; }
    } scope(direct);
    struct Request { bool direct; HWND (WINAPI* foreground)(); } request{direct, foreground};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        const auto& request = *reinterpret_cast<Request*>(data);
        DWORD pid = 0;
        const DWORD thread = GetWindowThreadProcessId(window, &pid);
        if(pid!=GetCurrentProcessId())return TRUE;
        const bool hidden=!IsWindowVisible(window);
        // A hidden island in its configured above-app layer needs the same
        // Show Desktop recovery, but never joins regular desktop restacking.
        const bool recover=(hidden||IsIconic(window))&&window_layer::WantsShowDesktopRecovery(window);
        if((hidden&&!window_layer::WantsDesktop(window)&&!recover)||(!IsDesktopWidget(window)&&!recover))return TRUE;
        if (request.direct && thread == GetCurrentThreadId() && IsDesktopInteractionForeground(request.foreground(), Host()))
            { Trace("request-all.send.begin",window);SendMessageW(window, Message(), 0, 0);
              Trace("request-all.send.end",window); }
        else { Trace("request-all.post",window);PostMessageW(window, Message(), 0, 0); }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&request));
}
} // namespace detail
inline void RequestAll(bool immediate) { detail::RequestAllImpl(immediate, &GetForegroundWindow); }

// Watches Explorer for desktop host changes and asks widgets to restack.
// Owned by the UI thread; it relies on that thread's message loop.
class Watcher {
public:
    Watcher() = default;
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;
    ~Watcher() { Stop(); }
    bool Start(HINSTANCE instance, bool protectFullscreen = true) {
        if (window_) return true;
        if (current_) return false;
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = instance;
        wc.lpfnWndProc = Procedure; wc.lpszClassName = L"LumeDesktopLevelWatch";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        // HWND_MESSAGE would not receive Explorer's TaskbarCreated broadcast.
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP,
                                  0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!window_) return false;
        current_ = this;
        // The watcher may start while Explorer is already foreground, with
        // no subsequent foreground event until the first widget click.
        lastActualForeground_=GetForegroundWindow();
        const HWND startupHost=ForegroundIconHost(lastActualForeground_,Host());
        if(startupHost&&ForegroundIconHost(startupHost,nullptr)==startupHost&&
           IsDesktopForegroundWindow(lastActualForeground_,startupHost)){
            foregroundDesktop=verifiedInteractionDesktop=verifiedDesktopHost_=startupHost;
            SetTimer(window_,DesktopTimer,DesktopMs,nullptr);
        }
        window_layer::applicationCeiling=[] { return ApplicationCeiling(Host()); };
        window_layer::desktopForeground=[] { return DesktopForeground(Host()); };
        window_layer::verifiedDesktopInteraction=[](HWND active){
            const HWND held=VerifiedInteractionHost(active,verifiedInteractionDesktop);
            return held&&IsDesktopInteractionForeground(active,held);
        };
        window_layer::Start(protectFullscreen);
        SetTimer(window_, PolicyTimer, 250, nullptr);
        Hook();
        // A top-level z-order notification may be attributed to the desktop
        // parent rather than Explorer's process. A dedicated exact-host filter
        // catches that case without a low-level input hook or any injection.
        desktopReorderHook_=SetWinEventHook(EVENT_OBJECT_REORDER,EVENT_OBJECT_REORDER,nullptr,
            DesktopReorder,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
        // A clicked widget is lifted above other windows. Once the user moves on
        // to anything else, it returns to the desktop layer; otherwise closing or
        // minimizing that other window would reveal the widget over the user's work.
        foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, Foreground, 0, 0,
                                          WINEVENT_OUTOFCONTEXT);
        locationHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, Location, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        Sweep();
        return true;
    }
    void Stop() {
        if (current_ == this) {
            window_layer::Stop();window_layer::verifiedDesktopInteraction={};
            desktopPlacementAnchor.Reset();
        }
        foregroundDesktop = nullptr;
        verifiedInteractionDesktop = nullptr;passiveDesktopHost=nullptr;passiveDesktopUntil=0;
        if (hook_) { UnhookWinEvent(hook_); hook_ = nullptr; }
        if (desktopReorderHook_) { UnhookWinEvent(desktopReorderHook_); desktopReorderHook_=nullptr; }
        if (foregroundHook_) { UnhookWinEvent(foregroundHook_); foregroundHook_ = nullptr; }
        if (locationHook_) { UnhookWinEvent(locationHook_); locationHook_ = nullptr; }
        if (window_) { StopDesktopRaise(); DestroyWindow(window_); window_ = nullptr; }
        verifiedDesktopHost_=nullptr;lastActualForeground_=nullptr;
        if (current_ == this) current_ = nullptr;
    }
private:
    static constexpr UINT_PTR SweepTimer = 1, SettleTimer = 2, DesktopTimer = 3, PolicyTimer = 4, RaiseTimer = 5;
    static constexpr UINT RaiseMs=16, RaiseDurationMs=420;
    void RepairDesktopRaise(HWND host,bool arm,bool foregroundTransition=false){
        const bool repaired=detail::RepairCoveredShowDesktopWidgets(host,&GetForegroundWindow);
        if(arm&&(foregroundTransition||repaired)&&(!raiseDeadline_||foregroundTransition)){
            // A new real desktop input transition may re-arm; repeated
            // restack/reorder notifications cannot extend the deadline.
            if(raiseDeadline_||SetTimer(window_,RaiseTimer,RaiseMs,nullptr))raiseDeadline_=GetTickCount64()+RaiseDurationMs;
        }
    }
    void StopDesktopRaise(){
        if(raiseDeadline_)KillTimer(window_,RaiseTimer);
        raiseDeadline_=0;
    }
    static constexpr UINT PolicyMessage = WM_APP + 0x7d1;
    static void CALLBACK Location(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD, DWORD) {
        if (current_ && !current_->policyPending_ && object == OBJID_WINDOW && window == GetForegroundWindow())
            current_->policyPending_=PostMessageW(current_->window_, PolicyMessage, 0, 0)!=FALSE;
    }
    // While the desktop is in front, Explorer raises it again without a new
    // foreground change: after Win+D's animation and on every click on the
    // desktop (any monitor). Widgets restack this often until it leaves.
    static constexpr UINT DesktopMs = 250;
    static constexpr UINT SweepMs = 2000, SettleMs = 300, SweepCount = 30;
    static DWORD ShellProcess() {
        DWORD pid = 0;
        if (const auto shell = GetShellWindow()) GetWindowThreadProcessId(shell, &pid);
        return pid;
    }
    void Hook() {
        if (hook_) { UnhookWinEvent(hook_); hook_ = nullptr; }
        hookProcess_ = ShellProcess();
        hook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_REORDER, nullptr, Event, hookProcess_, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
    // Startup and Explorer restarts: restack periodically for one minute in
    // case the desktop host appears without a visible top-level show event.
    void Sweep() {
        sweeps_ = 0;
        SetTimer(window_, SweepTimer, SweepMs, nullptr);
        RequestAll();
    }
    bool HandleDesktopReorder(DWORD event,HWND target,LONG object,LONG child,DWORD generated){
        const HWND active=GetForegroundWindow();
        const HWND host=detail::VerifiedReorderHost(verifiedDesktopHost_,target,event,object,child,active);
        if(!host)return false;
        Trace("watch.reorder.event",target,host,event,generated,object,child);
        const bool exact=ForegroundIconHost(active,nullptr)==host;
        const bool transition=exact&&(verifiedDesktopHost_!=host||lastActualForeground_!=active)&&
            !detail::SameVerifiedDesktopFocus(verifiedDesktopHost_,host,lastActualForeground_,active);
        if(exact){
            if(transition)selectedWidget=nullptr;
            verifiedDesktopHost_=foregroundDesktop=verifiedInteractionDesktop=host;
            lastActualForeground_=active;
            if(transition)SetTimer(window_,DesktopTimer,DesktopMs,nullptr);
        }
        RepairDesktopRaise(host,true,transition);
        return true;
    }
    static void CALLBACK DesktopReorder(HWINEVENTHOOK,DWORD event,HWND target,LONG object,LONG child,DWORD,DWORD generated) {
        if(current_)current_->HandleDesktopReorder(event,target,object,child,generated);
    }
    static void CALLBACK Event(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD generated) {
        if(traceSink&&current_&&window&&(object==OBJID_WINDOW||object==OBJID_CLIENT)&&child==CHILDID_SELF)
            Trace("watch.shell.event",window,current_->verifiedDesktopHost_,event,generated,object,child);
        if(!current_||child!=CHILDID_SELF||!window)return;
        // Explorer's own callback can be dispatched before the global exact
        // reorder listener. Keep this known-host event on the same immediate
        // z-order-only route; the normal settle pass still reconciles policy.
        if(current_->desktopReorderHook_&&current_->HandleDesktopReorder(event,window,object,child,generated)){
            SetTimer(current_->window_,SettleTimer,SettleMs,nullptr);
            return;
        }
        // If the narrowly filtered global reorder hook could not be installed,
        // retain the original Explorer-process recovery route.
        if(!current_->desktopReorderHook_&&event==EVENT_OBJECT_REORDER&&(object==OBJID_WINDOW||object==OBJID_CLIENT)){
            const HWND active=GetForegroundWindow();
            const HWND passive=PassiveDesktopHost(active);
            const HWND host=passive?passive:ForegroundIconHost(active,Host());
            // Reorder can be reported on the parent that owns the sibling
            // list, rather than on the WorkerW that moved in that list.
            if(detail::DesktopHostReorder(host,window,event,object,child))
                current_->RepairDesktopRaise(host,true);
        }
        if (object != OBJID_WINDOW || GetAncestor(window, GA_PARENT) != GetDesktopWindow()) return;
        wchar_t name[16]{};
        if (!GetClassNameW(window, name, 16) || (wcscmp(name, L"WorkerW") && wcscmp(name, L"Progman"))) return;
        if (IsDesktopInteractionForeground(GetForegroundWindow(), Host())) {
            window_layer::Refresh();
            RequestAll(true);
        }
        SetTimer(current_->window_, SettleTimer, SettleMs, nullptr);
    }
    static void CALLBACK Foreground(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD generated) {
        if (current_) {
            // OUTOFCONTEXT notifications can be stale by dispatch time. Never
            // set desktop intent from a previous foreground over an active app.
            const HWND active=GetForegroundWindow();
            Trace("watch.foreground.event",window,active,event,generated,object,child);
            // For actual verified desktop foreground, repair already-visible
            // covered roots before potentially expensive notification-state,
            // monitor and UI policy refresh. Hidden/suppressed roots are still
            // handled only by the established policy after this fast path.
            const HWND earlyHost=ForegroundIconHost(active,nullptr);
            Trace("watch.foreground.exact",earlyHost,current_->verifiedDesktopHost_);
            if(earlyHost){
                selectedWidget=nullptr;
                const bool same=detail::SameVerifiedDesktopFocus(current_->verifiedDesktopHost_,earlyHost,
                    current_->lastActualForeground_,active);
                current_->RepairDesktopRaise(earlyHost,!same,same?false:
                    (current_->verifiedDesktopHost_!=earlyHost||current_->lastActualForeground_!=active));
            }
            ForegroundChanged(detail::CurrentForegroundEvent(window,active),active,earlyHost);
        }
    }
public:
    // Called for every foreground change; public for tests.
    static void BeginPassiveDesktopInteraction(HWND shelf){
        if(!current_||BandOf(shelf)!=Band::Shelf||!IsWindowVisible(shelf)||IsIconic(shelf)||
            !window_layer::WantsShowDesktopRecovery(shelf)||window_layer::Suppressed(shelf))return;
        const HWND active=GetForegroundWindow();
        const HWND remembered=verifiedInteractionDesktop?verifiedInteractionDesktop:current_->verifiedDesktopHost_;
        const HWND held=ForegroundIconHost(active,remembered);
        if(!held||ForegroundIconHost(held,nullptr)!=held||(active&&!IsDesktopForegroundWindow(active,held)))return;
        verifiedInteractionDesktop=foregroundDesktop=passiveDesktopHost=held;
        passiveDesktopUntil=GetTickCount64()+10000;
        current_->RepairDesktopRaise(held,true,true);
        SetTimer(current_->window_,DesktopTimer,DesktopMs,nullptr);
    }
    static void ForegroundChanged(HWND window) { ForegroundChanged(window,GetForegroundWindow()); }
    // A single foreground snapshot avoids interpreting an older WinEvent as
    // live information and supports non-input-desktop HWND regression tests.
    static void ForegroundChanged(HWND window,HWND active,HWND earlyHost=nullptr) {
        Trace("watch.foreground.policy.begin",window,active);
        const auto previousPolicy=window_layer::context;
        const bool previousIdle=window_layer::balancedIdle;
        window_layer::Refresh();
        Trace("watch.foreground.policy.end",window,active);
        const HWND previousDesktop = foregroundDesktop;
        // Prefer the exact currently verified icon host, including a held
        // interaction host which Explorer's enumeration can transiently omit.
        const HWND held=VerifiedInteractionHost(active,verifiedInteractionDesktop);
        const HWND host=held?held:ForegroundIconHost(active,Host());
        const HWND previousActive=current_?current_->lastActualForeground_:nullptr;
        const bool sameDesktop=current_&&detail::SameVerifiedDesktopFocus(current_->verifiedDesktopHost_,host,previousActive,active);
        if(current_)current_->lastActualForeground_=active;
        if(active&&!IsDesktopForegroundWindow(active,host)&&!OwnDesktopInteraction(active)){
            passiveDesktopHost=nullptr;passiveDesktopUntil=0;
        }
        const HWND delivered=ForegroundIconHost(window,nullptr);
        const HWND prior=delivered&&active&&OwnDesktopInteraction(active)?delivered:verifiedInteractionDesktop;
        if(active){
            verifiedInteractionDesktop=VerifiedInteractionHost(active,prior);
            if(!verifiedInteractionDesktop&&IsDesktopForegroundWindow(active,host)&&
                ForegroundIconHost(host,nullptr)==host)verifiedInteractionDesktop=host;
        }
        if(!active){
            if(const HWND passive=PassiveDesktopHost(active)){
                foregroundDesktop=verifiedInteractionDesktop=passive;
                if(current_){
                    current_->RepairDesktopRaise(passive,true,previousActive!=nullptr);
                    SetTimer(current_->window_,DesktopTimer,DesktopMs,nullptr);
                }
                return;
            }
        }
        const HWND verifiedHost=ForegroundIconHost(window,host);
        const bool verifiedDesktop=IsDesktopForegroundWindow(window,verifiedHost);
        foregroundDesktop = IsDesktopInteractionForeground(window, host) ? host : nullptr;
        if(verifiedDesktop)selectedWidget=nullptr; // before repairing, not after anchoring peers to it
        if(current_&&verifiedDesktop){
            if(verifiedHost!=earlyHost)
                current_->RepairDesktopRaise(verifiedHost,!sameDesktop,!sameDesktop&&(current_->verifiedDesktopHost_!=verifiedHost||
                    (active&&previousActive!=active)));
            current_->verifiedDesktopHost_=verifiedHost;
        }
        if (foregroundDesktop) {
            if(!detail::ShouldBroadcastDesktopFocus(sameDesktop,previousPolicy,window_layer::context,previousIdle,window_layer::balancedIdle)){
                Trace("watch.foreground.same-desktop",window,active);
                // The early hook already repaired any covered roots. If this
                // was an own widget/popup activation, that hook may not have
                // had an exact host; do a precise repair instead of a broadcast.
                if(!verifiedDesktop)current_->RepairDesktopRaise(host,false);
                return;
            }
            RequestAll(true);
            if (current_) {
                SetTimer(current_->window_, SettleTimer, SettleMs, nullptr);
                SetTimer(current_->window_, DesktopTimer, DesktopMs, nullptr);
            }
            return;
        }
        if(current_){
            KillTimer(current_->window_,DesktopTimer);
            if(!verifiedDesktop){current_->verifiedDesktopHost_=nullptr;current_->StopDesktopRaise();}
        }
        if (previousDesktop) RequestAll();
        if (!selectedWidget || !window) return;
        // The selected widget itself, its glass and its popups (menus, editors) keep it selected.
        for (HWND w = window; w; w = GetWindow(w, GW_OWNER)) {
            if (w == selectedWidget || InDesktopLayer(w)) return;
            const HWND owner = SurfaceOwner(w);
            if (owner && (owner == selectedWidget || IsDesktopWidget(owner))) return;
        }
        selectedWidget = nullptr;
        RequestAll();
    }
private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Watcher*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Watcher*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window, message, w, l);
        if (message == PolicyMessage || (message == WM_TIMER && w == PolicyTimer)) {
            self->policyPending_=false;
            window_layer::Refresh();
            if(self->slowPolicy_!=window_layer::balancedPolicyIdle) {
                self->slowPolicy_=window_layer::balancedPolicyIdle;
                SetTimer(window,PolicyTimer,self->slowPolicy_ ? 1500 : 250,nullptr);
            }
            return 0;
        }
        if (message == self->taskbarCreated_ && self->taskbarCreated_) {
            self->Hook(); self->Sweep(); return 0;
        }
        if(message==WM_TIMER&&w==RaiseTimer){
            if(!self->raiseDeadline_)return 0;
            Trace("watch.raise.timer",self->verifiedDesktopHost_);
            const HWND active=GetForegroundWindow();
            const HWND passive=PassiveDesktopHost(active);
            const HWND host=passive?passive:ForegroundIconHost(active,Host());
            if(GetTickCount64()>=self->raiseDeadline_||(!passive&&!IsDesktopInteractionForeground(active,host)))
                self->StopDesktopRaise();
            else self->RepairDesktopRaise(host,false);
            return 0;
        }
        if (message == WM_TIMER && w == DesktopTimer) {
            // Stop if the foreground left the desktop without an event reaching us.
            const HWND active=GetForegroundWindow();
            if(const HWND host=PassiveDesktopHost(active)){
                const bool newNull=self->lastActualForeground_!=nullptr;
                self->lastActualForeground_=nullptr;
                self->RepairDesktopRaise(host,true,newNull);
            }else if (IsDesktopInteractionForeground(active, Host())) {
                self->lastActualForeground_=active;RequestAll();
            }else {
                // A missed real foreground event invalidates all provenance,
                // not just the transient desktop flag.
                foregroundDesktop=verifiedInteractionDesktop=passiveDesktopHost=nullptr;
                passiveDesktopUntil=0;self->verifiedDesktopHost_=nullptr;
                self->lastActualForeground_=active;self->StopDesktopRaise();
                KillTimer(window, DesktopTimer); RequestAll();
            }
            return 0;
        }
        if (message == WM_TIMER && w == SettleTimer) {
            KillTimer(window, SettleTimer); RequestAll(); return 0;
        }
        if (message == WM_TIMER && w == SweepTimer) {
            if (!self->hookProcess_ && ShellProcess()) self->Hook();
            RequestAll();
            if (++self->sweeps_ >= SweepCount) KillTimer(window, SweepTimer);
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }
    static inline Watcher* current_ = nullptr;
    HWND window_ = nullptr;
    HWINEVENTHOOK hook_ = nullptr, foregroundHook_ = nullptr, locationHook_ = nullptr,desktopReorderHook_=nullptr;
    DWORD hookProcess_ = 0;
    UINT taskbarCreated_ = 0;
    ULONGLONG raiseDeadline_=0;
    HWND verifiedDesktopHost_=nullptr,lastActualForeground_=nullptr;
    unsigned sweeps_ = 0;
    bool policyPending_ = false, slowPolicy_ = false;
};
inline void BeginPassiveDesktopInteraction(HWND shelf){Watcher::BeginPassiveDesktopInteraction(shelf);}
// Called from an actual registered desktop menu, immediately before opening
// and immediately before destruction/restoring focus. NULL foreground during
// native menu dismissal may retain only a still-verified Explorer icon host.
// Explicit read seam for private-desktop menu tests; production never
// substitutes the actual foreground.
inline thread_local HWND (WINAPI* menuForegroundReader)()=&GetForegroundWindow;
struct DesktopPopupPlacementTrace {
    unsigned stage=0,firstFlags=0,retryFlags=0;
    bool selected=false,firstAccepted=false,retryAccepted=false,registered=false;
};
inline thread_local DesktopPopupPlacementTrace desktopPopupPlacementTrace{};
inline bool KeepVerifiedDesktopMenuFocus(HWND owner,HWND active){
    const HWND root=owner?GetAncestor(owner,GA_ROOT):nullptr;
    if(!root||!active||!IsDesktopWidget(root)||BandOf(root)==Band::Dock||
        GetWindowThreadProcessId(active,nullptr)!=GetCurrentThreadId()||!OwnDesktopInteraction(active))return false;
    const HWND held=VerifiedInteractionHost(active,verifiedInteractionDesktop);
    return held&&IsDesktopInteractionForeground(active,held)&&OwnDesktopInteraction(owner);
}
inline bool ShowVerifiedDesktopPopup(HWND popup,HWND owner,HWND (WINAPI* foreground)()=&GetForegroundWindow){
    const bool fixture=foreground!=&GetForegroundWindow;
    const HWND root=GetAncestor(owner,GA_ROOT);
    const HWND host=VerifiedInteractionHost(foreground(),verifiedInteractionDesktop,fixture);
    if(!host||!root||!OwnDesktopInteraction(owner)||!Above(root,host)){
        if(fixture)desktopPopupPlacementTrace.stage=1;
        return false;
    }
    constexpr UINT flags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_SHOWWINDOW;
    const auto valid=[&]{
        const HWND active=foreground();
        return VerifiedInteractionHost(active,verifiedInteractionDesktop,fixture)==host&&
            IsDesktopInteractionForeground(active,host)&&IsWindowVisible(root)&&Above(root,host);
    };
    const auto orderFlags=[&]{
        const HWND ceiling=ApplicationCeiling(host,true,popup);
        return (valid()?1u:0u)|(IsWindowVisible(popup)?2u:0u)|(Above(popup,host)?4u:0u)|
            (Above(popup,root)?8u:0u)|(!(GetWindowLongPtrW(popup,GWL_EXSTYLE)&WS_EX_TOPMOST)?16u:0u)|
            (!ceiling||Above(ceiling,popup)?32u:0u);
    };
    constexpr unsigned correctFlags=63;
    if(!valid()){
        if(fixture)desktopPopupPlacementTrace.stage=2;
        return false;
    }
    HWND anchor=ApplicationCeiling(host,true,popup);
    if(anchor&&!Above(anchor,root)){
        if(fixture)desktopPopupPlacementTrace.stage=3;
        return false;
    }
    // Without a normal app ceiling, use the top of the normal band, or
    // the owner's existing normal-band predecessor. Verify Win32 acceptance
    // against the real order, not just SWP_SHOWWINDOW's result.
    if(!anchor){
        anchor=GetWindow(root,GW_HWNDPREV);
        if(!anchor||anchor==popup||(GetWindowLongPtrW(anchor,GWL_EXSTYLE)&WS_EX_TOPMOST))anchor=HWND_TOP;
    }
    const bool firstAccepted=SetWindowPos(popup,anchor,0,0,0,0,flags)!=FALSE;
    const unsigned firstFlags=orderFlags();
    if(fixture){desktopPopupPlacementTrace.stage=4;desktopPopupPlacementTrace.firstAccepted=firstAccepted;
        desktopPopupPlacementTrace.firstFlags=firstFlags;}
    if(firstAccepted&&firstFlags==correctFlags)return true;
    if(!valid())return false;
    // The shared hidden anchor may be correctly above WorkerW yet still
    // below this widget or its parent submenu. Require it above the actual
    // popup owner; this is a hidden normal-band anchor, not a raised widget.
    const HWND sibling=desktopPlacementAnchor.AboveHost(root);
    const HWND ceiling=ApplicationCeiling(host,true,popup);
    if(!valid()||!sibling||!Above(sibling,root)||(ceiling&&!Above(ceiling,sibling))){
        if(fixture)desktopPopupPlacementTrace.stage=5;
        return false;
    }
    const bool retryAccepted=SetWindowPos(popup,sibling,0,0,0,0,flags)!=FALSE;
    const unsigned retryFlags=orderFlags();
    if(fixture){desktopPopupPlacementTrace.stage=6;desktopPopupPlacementTrace.retryAccepted=retryAccepted;
        desktopPopupPlacementTrace.retryFlags=retryFlags;}
    return retryAccepted&&retryFlags==correctFlags;
}
inline void HoldDesktopMenuInteraction(HWND owner){
    if(!OwnDesktopInteraction(owner))return;
    const auto active=GetForegroundWindow();
    const auto held=VerifiedInteractionHost(active,verifiedInteractionDesktop);
    if(!held||!IsDesktopInteractionForeground(active,held))return;
    foregroundDesktop=verifiedInteractionDesktop=passiveDesktopHost=held;passiveDesktopUntil=GetTickCount64()+1000;
}
}  // namespace lume::platform::windows::desktop_level
