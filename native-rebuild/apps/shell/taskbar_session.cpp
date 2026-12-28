#include "apps/shell/taskbar_session.h"
#include "platform/windows/taskbar/taskbar_desktop_recovery.h"
#include "platform/windows/taskbar/foreground_windows.h"
#include "platform/windows/taskbar/taskbar_visibility.h"
#include "platform/windows/taskbar/taskbar_start_surface.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "vendor/nlohmann/json.hpp"
#include <atomic>
#include <dwmapi.h>
#include "core/taskbar/edition_lock.h"
#include "platform/windows/edition.h"

namespace lume::shell {
namespace {
constexpr UINT Changed = WM_APP + 141;
constexpr UINT RecoveryCheck = WM_APP + 142;
constexpr UINT DockOwnerCheck = WM_APP + 143;
constexpr UINT_PTR RecoveryTimer = 1;
constexpr UINT_PTR DockOwnerTimer = 2;
}
struct TaskbarSession::Impl {
    Impl(HINSTANCE instance, platform::windows::TaskbarPaths paths, Notify changed,
         settings::IFileStore* files, platform::windows::TaskbarRuntime::PortFactory factory)
        : notify(std::move(changed)), systemRecovery(paths.allowSystemEffects && !factory), runtime(std::move(paths), [this] {
            if (window && !posted.exchange(true) && !PostMessageW(window, Changed, 0, 0)) posted = false;
        }, files, std::move(factory)) {
        requested = runtime.Snapshot().state.preferences;
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = instance;
        wc.lpfnWndProc = WindowProc; wc.lpszClassName = L"LumeTaskbarSession";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                                 HWND_MESSAGE, nullptr, instance, this);
        if(window && systemRecovery){
            edition::Load();
            const auto storedMode=edition::Read(L"NativeTaskbarMode",1,3);
            const auto mode=taskbar::NormalizePublicTaskbarMode(storedMode);
            taskbar::maximizedTaskbarMode=mode;
            if(storedMode!=static_cast<unsigned>(mode))edition::Write(L"NativeTaskbarMode",static_cast<unsigned>(mode));
            const unsigned shortcut=edition::Read(L"Shortcut",(mods<<8)|vk,4095);
            mods=shortcut>>8;vk=shortcut&255;
            Bind(mods,vk,false);
        }
        if (window && systemRecovery && !recoveryOwner) {
            recoveryOwner = this;
            foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                RecoveryEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
            if (!foregroundHook) StopRecovery();
            else{
                locationHook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,
                    RecoveryEvent,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
                ArmRecovery();
            }
        }
    }
    ~Impl() { notify = {}; Shutdown(); }
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if(self && message==WM_HOTKEY && self->hotSlot && w==static_cast<WPARAM>(self->hotSlot) &&
           !self->stopped && self->mods==(LOWORD(l)&0xfu) && self->vk==HIWORD(l)){
            self->Toggle();
            if(self->notify)self->notify(self->State(),false);
            return 0;
        }
        if(self&&message==DockOwnerCheck){
            self->dockOwnerPosted=false;if(!self->stopped)self->UpdateDockOwner();return 0;
        }
        if(self && message==WM_TIMER && w==DockOwnerTimer){self->UpdateDockOwner();return 0;}
        if (self && message == Changed) {
            self->posted = false;
            if (!self->stopped) {
                const auto status = self->runtime.Snapshot();
                if (!status.applying) self->requested = status.state.preferences;
                if (self->foregroundHook) self->ArmRecovery();
                // Worker status arrives in the background (Explorer restarts, recovery):
                // the page shows the error, but the manager is never brought forward.
                if (self->notify) self->notify(self->State(), false);
            }
            return 0;
        }
        if (self && message == WM_TIMER && w == RecoveryTimer) {
            self->RecoveryTick(true); return 0;
        }
        if (self && message == RecoveryCheck) {
            self->recoveryPosted = false;
            self->RecoveryTick(false); return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }
    std::function<bool()> dockRunning, syncDock;
    bool preparing=false;
    ULONGLONG prepStart=0;
    void FastPoll(bool fast){
        if(preparing==fast)return;
        preparing=fast;SetTimer(window,DockOwnerTimer,fast?15:180,nullptr);
    }
    static bool NativeHidden(){
        namespace visibility=platform::windows::taskbar_visibility;
        std::vector<visibility::detail::Candidate> trays;
        // Failure, or a replaced HWND during discovery, is not confirmation
        // that Explorer has hidden its bar. Empty successful lookup still is.
        if(!visibility::detail::GatherTaskbarCandidates(trays))return false;
        for(const auto& tray:trays){
            wchar_t cls[64]{};
            if(!GetClassNameW(tray.window,cls,ARRAYSIZE(cls)) ||
                wcscmp(cls,tray.primary?L"Shell_TrayWnd":L"Shell_SecondaryTrayWnd"))return false;
            if(IsWindowVisible(tray.window)&&!visibility::LooksHidden(tray.window))return false;
        }
        return true;
    }
    taskbar::DockOwner ForegroundOwner(bool* startReveal=nullptr) {
        if(startReveal)*startReveal=false;
        using Owner = taskbar::DockOwner;
        if(!dockRunning || !dockRunning())return Owner::Inactive;
        const bool unlocked=taskbar::editionUnlocked.load();
        const auto previous=taskbar::dockOwner.load();
        const auto hold=taskbar::fullscreenStartReveal.load()?Owner::Fullscreen:
            (previous==Owner::Inactive||previous==Owner::PreparingDock)?Owner::Dock:previous;
        const auto active=GetForegroundWindow();
        const auto mode=taskbar::NormalizePublicTaskbarMode(static_cast<unsigned>(taskbar::maximizedTaskbarMode.load()));
        const bool native=taskbar::SelectsNativeTaskbar(mode);
        namespace foreground=platform::windows::foreground_windows;
        if(taskbar::FullscreenStartReveal(previous,taskbar::fullscreenStartReveal.load(),true)&&
           platform::windows::taskbar_start_surface::Active(active)){
            if(startReveal)*startReveal=true;
            return Owner::Windows;
        }
        // A real Start/Search surface can temporarily have a screen-sized
        // root owner. In explicitly unlocked Classic mode it should not be
        // mistaken for the game itself, or hide the bar just as it is opened.
        if((unlocked||taskbar::NativeOnly(mode))&&native&&edition::compat.load()&&requested.enabled&&requested.transparentTaskbar&&
           platform::windows::taskbar_start_surface::Active(active))return Owner::Windows;
        const auto detected=foreground::NativeHandoff(active,native,hold);
        return taskbar::ApplyTaskbarMode(detected,mode,unlocked);
    }
    void QueueDockOwnerCheck(){
        if(window&&!dockOwnerPosted)dockOwnerPosted=PostMessageW(window,DockOwnerCheck,0,0)!=FALSE;
    }
    bool TryManualFullscreenReveal(DWORD eventTime,DWORD eventKind){
        using Owner=taskbar::DockOwner;
        // Keep ordinary location/foreground events on the coalesced path.
        // Only a verified Start surface or a previous fullscreen owner needs
        // synchronous owner reconciliation before the Explorer handoff.
        if(taskbar::dockOwner.load()!=Owner::Fullscreen&&
           !platform::windows::taskbar_start_surface::Active(GetForegroundWindow()))return false;
        bool startReveal=false;
        if(ForegroundOwner(&startReveal)!=Owner::Windows)return false;
        if(startReveal){
            if(!taskbar::fullscreenStartReveal.load())UpdateDockOwner(eventTime,eventKind);
            return true;
        }
        if(taskbar::dockOwner.load()!=Owner::Fullscreen)return false;
        if(!startReveal&&(!taskbar::editionUnlocked.load()||!edition::compat.load()||
            !taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load())))return false;
        UpdateDockOwner(eventTime,eventKind);return true;
    }
    void UpdateDockOwner(DWORD eventTime=0,DWORD eventKind=0){
        using Owner=taskbar::DockOwner;
        bool startReveal=false;
        const auto next=ForegroundOwner(&startReveal);
        const auto old=taskbar::dockOwner.load();
        const bool oldStartReveal=taskbar::fullscreenStartReveal.load();
        const bool dismissPreview=syncDock && next==Owner::Dock && (old==Owner::Windows || old==Owner::PreparingDock) &&
            edition::compat.load() && taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load());
        if(next==Owner::Dock&&old==Owner::Windows&&syncDock&&!NativeHidden()){
            if(dismissPreview)platform::windows::taskbar_visibility::DismissClassicTaskbarPreview();
            taskbar::fullscreenStartReveal=false;
            taskbar::dockOwner=Owner::PreparingDock;
            syncDock();prepStart=GetTickCount64();FastPoll(true);
            if(!runtime.RequireAutoHide(true)){taskbar::dockOwner=old;taskbar::fullscreenStartReveal=oldStartReveal;FastPoll(false);syncDock();}
            return;
        }
        if(next==Owner::Dock&&old==Owner::PreparingDock&&!NativeHidden()){
            if(GetTickCount64()-prepStart>250)FastPoll(false);
            return;
        }
        if(old==next&&oldStartReveal==startReveal)return;
        if(dismissPreview)platform::windows::taskbar_visibility::DismissClassicTaskbarPreview();
        const bool nativeReveal=next==Owner::Windows &&
            (startReveal || taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load()) ||
             (!edition::compat.load()&&taskbar::editionUnlocked.load()));
        // The large Dock is already hidden during true fullscreen.
        // Restore Windows first on that direct handoff; avoid waiting for a
        // potentially expensive Dock restack. Ordinary Dock->Windows still
        // retires the Dock first so it cannot overlap the native bar.
        const bool revealFirst=nativeReveal && edition::compat.load() && old==Owner::Fullscreen;
        const bool manualFullscreenReveal=nativeReveal&&(startReveal||(revealFirst&&taskbar::editionUnlocked.load()));
        const auto decisionTick=GetTickCount64();
        taskbar::fullscreenStartReveal=startReveal;
        taskbar::dockOwner=next;FastPoll(false);
        if(!revealFirst && syncDock&&(next==Owner::Windows||next==Owner::Fullscreen||old==Owner::PreparingDock))syncDock();
        std::optional<platform::windows::TaskbarManualReveal> manualEvent;
        if(manualFullscreenReveal)manualEvent=platform::windows::TaskbarManualReveal{decisionTick,eventKind,
            eventTime?static_cast<DWORD>(decisionTick)-eventTime:0};
        const bool accepted=runtime.RequireAutoHide(taskbar::RequiresNativeTaskbarHide(next),nativeReveal,manualEvent);
        if(!accepted){
            taskbar::dockOwner=old;
            taskbar::fullscreenStartReveal=oldStartReveal;
            if(syncDock)syncDock();
        }else if(revealFirst && syncDock)syncDock();
    }
    int hotSlot = 0;
    unsigned mods = MOD_CONTROL|MOD_ALT, vk = 'T';
    std::string editionError;
    bool Bind(unsigned mod, unsigned key, bool save) {
        if(!window || !systemRecovery || !mod || mod>15 ||
           !((key>='A' && key<='Z') || (key>='0' && key<='9') || (key>=VK_F1 && key<=VK_F11))) {
            editionError="invalid"; return false;
        }
        if(hotSlot && mod==mods && key==vk) return true;
        const int slot=hotSlot==0x4260 ? 0x4261 : 0x4260;
        if(!RegisterHotKey(window,slot,mod|MOD_NOREPEAT,key)){
            editionError="busy"; return false;
        }
        if(save && !edition::Write(L"Shortcut",(mod<<8)|key)){
            UnregisterHotKey(window,slot); editionError="save"; return false;
        }
        if(hotSlot) UnregisterHotKey(window,hotSlot);
        hotSlot=slot; mods=mod; vk=key;
        return true;
    }
    void Toggle() {
        editionError.clear();
        // Native-only mode is a persistent choice, not a transient unlock.
        if(taskbar::NativeOnly(taskbar::maximizedTaskbarMode.load()))return;
        if(systemRecovery && dockRunning && dockRunning()){
            const auto old=taskbar::dockOwner.load();
            taskbar::editionUnlocked=!taskbar::editionUnlocked.load();
            UpdateDockOwner();
            // An explicit unlock is a reveal request even when a maximized
            // application already nominally owns Windows. Recover a lost
            // native surface without needing to toggle the settings switch.
            if(taskbar::editionUnlocked.load() && old==taskbar::DockOwner::Windows &&
                taskbar::dockOwner.load()==taskbar::DockOwner::Windows &&
                (!edition::compat.load()||taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load())))
                runtime.RequireAutoHide(false,true);
            return;
        }
        const bool locked=taskbar::editionLocked.load();
        if(!locked && !hotSlot){editionError="busy";return;}
        taskbar::editionLocked=!locked;
        if(!Apply(requested)){
            taskbar::editionLocked=locked;
            editionError="toggle";
        }else if(systemRecovery)taskbar::editionUnlocked=locked;
    }
    bool HandleEdition(std::wstring_view data) {
        if(data.size()>1024 || data.find(L"qy-command")==std::wstring_view::npos)return false;
        const auto msg=nlohmann::json::parse(data.begin(),data.end(),nullptr,false);
        if(!msg.is_object() || !msg.contains("type") || msg["type"]!="qy-command")return false;
        if(!systemRecovery || stopped || !msg.contains("action"))return true;
        editionError.clear();
        const auto number=[&](const char* field, unsigned max)->unsigned {
            if(!msg.contains(field)||!msg[field].is_number_unsigned()||msg[field]>max)return max+1;
            return msg[field].get<unsigned>();
        };
        if(msg["action"]=="toggle")Toggle();
        else if(msg["action"]=="taskbar-mode"){
            const auto legacy=number("native",1);
            const auto mode=msg.contains("mode")?number("mode",3):legacy>1?4u:legacy;
            if(mode>3)editionError="invalid";
            else {
                const auto supported=taskbar::NormalizePublicTaskbarMode(mode);
                if(!edition::Write(L"NativeTaskbarMode",static_cast<unsigned>(supported)))editionError="save";
                else {
                    const auto previous=taskbar::maximizedTaskbarMode.exchange(supported);
                    if(taskbar::NativeOnly(previous)!=taskbar::NativeOnly(supported)){
                        taskbar::editionUnlocked=false;
                        if(taskbar::editionLocked.exchange(false))Apply(requested);
                    }
                    const auto old=taskbar::dockOwner.load();
                    UpdateDockOwner();
                    if(previous!=supported&&taskbar::NativeOnly(supported)&&old==taskbar::DockOwner::Windows&&
                       taskbar::dockOwner.load()==taskbar::DockOwner::Windows)runtime.RequireAutoHide(false,true);
                }
            }
        }
        else if(msg["action"]=="bind")Bind(number("mods",15), number("vk",255),true);
        else if(msg["action"]=="style"){
            const auto launch=number("launch",1),widgets=number("widgets",1);
            const auto a=number("launchAlpha",100), b=number("widgetAlpha",100), blur=number("blur",100);
            if(launch>1||widgets>1||a<5||a>100||b<5||b>100||blur>100)editionError="invalid";
            else {
                if(!edition::Write(L"Launch",launch)||!edition::Write(L"Widgets",widgets)||
                   !edition::Write(L"LaunchAlpha",a)||!edition::Write(L"WidgetAlpha",b)||
                   !edition::Write(L"Blur",blur))editionError="save";
                edition::Load();
                edition::RefreshWindows();
            }
        }
        return true;
    }
    std::wstring State() const {
        const auto status = runtime.Snapshot();
        const auto& p = requested;
        const auto text = nlohmann::json{
            {"qy",{{"bound",hotSlot!=0},{"mods",mods},{"vk",vk},{"locked",!taskbar::NativeOnly(taskbar::maximizedTaskbarMode.load())&&(dockRunning&&dockRunning()?!taskbar::editionUnlocked.load():taskbar::editionLocked.load())},{"automatic",dockRunning&&dockRunning()},{"maximizedTaskbarMode",static_cast<unsigned>(taskbar::maximizedTaskbarMode.load())},{"nativeTaskbarMode",taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load())},{"dockOwns",taskbar::dockOwner.load()==taskbar::DockOwner::Dock},
                    {"error",editionError},{"launch",edition::launch.load()},{"widgets",edition::widgets.load()},
                    {"launchAlpha",edition::launchAlpha.load()},{"widgetAlpha",edition::widgetAlpha.load()},
                    {"blur",edition::blur.load()}}},
            {"version", 1}, {"type", "taskbar-state"}, {"enabled", p.enabled},
            {"transparentTaskbar", p.transparentTaskbar}, {"autoHideTaskbar", p.autoHideTaskbar},
            {"hideBehavior", p.hideBehavior == taskbar::HideBehavior::FullyHidden ? "fully-hidden" : "auto-hide"},
            {"running", status.state.running}, {"applying", status.applying},
            {"pendingRecovery", status.state.pendingRecovery}, {"taskbars", status.state.taskbars},
            {"hideApplied", status.state.hideApplied}, {"effectiveAutoHide", status.state.effectiveAutoHide},
            {"fullyHidden", status.state.fullyHidden}, {"autoHideDemand", status.state.autoHideDemand},
            {"effectStatus", status.transparency.effectStatus}, {"stage", status.transparency.stage},
            {"taskbarType", status.transparency.taskbarType},
            {"hresult", status.transparency.hresult},
            {"registeredTaskbars", status.transparency.registeredTaskbars},
            {"backgrounds", status.transparency.backgrounds},
            {"appliedTaskbars", status.transparency.appliedTaskbars},
            {"mode", taskbar::ModeName(status.state.mode)},
            {"error", window ? taskbar::ErrorName(status.state.error) : "runtime"},
            {"loadStatus", status.loaded == taskbar::LoadState::Loaded ? "loaded" :
                           status.loaded == taskbar::LoadState::Failed ? "failed" : "fresh"},
            {"revision", status.revision}
        }.dump();
        return std::wstring(text.begin(), text.end());
    }
    bool Apply(taskbar::Preferences value) {
        if (stopped || !window || !runtime.Apply(value)) return false;
        requested = value; return true;
    }
    bool Shutdown() {
        if(window && hotSlot) { UnregisterHotKey(window,hotSlot); hotSlot=0; }
        if(systemRecovery){if(window)KillTimer(window,DockOwnerTimer);taskbar::dockOwner=taskbar::DockOwner::Inactive;taskbar::fullscreenStartReveal=false;taskbar::editionLocked=false;taskbar::editionUnlocked=false;}
        stopped = true;
        StopRecovery();
        const bool ok = runtime.Shutdown();
        if (window) { DestroyWindow(window); window = nullptr; }
        return ok;
    }
    bool SuppressRecovery() const {
        const auto status = runtime.Snapshot();
        const auto& state = status.state;
        // Respect both committed runtime state and a newly accepted hide edit,
        // including an independent Dock demand before the worker applies it.
        return stopped || taskbar::dockOwner.load()!=taskbar::DockOwner::Inactive || taskbar::editionLocked.load() || status.applying || state.fullyHidden || state.effectiveAutoHide || state.autoHideDemand ||
            (requested.enabled && requested.autoHideTaskbar);
    }
    void StopRecovery() {
        if (foregroundHook) { UnhookWinEvent(foregroundHook); foregroundHook = nullptr; }
        if (locationHook) { UnhookWinEvent(locationHook); locationHook=nullptr; }
        if (trayHook) { UnhookWinEvent(trayHook); trayHook = nullptr; }
        if (window) KillTimer(window, RecoveryTimer);
        recoveryArmed = false; settledDesktop = nullptr;
        recoveryPosted = false;
        desktopRecovery.Reset();
        trayProcess = 0;
        if (recoveryOwner == this) recoveryOwner = nullptr;
    }
    void ArmRecovery(DWORD eventTime = 0, DWORD eventKind = 0) {
        namespace recovery = platform::windows::taskbar_desktop_recovery;
        DWORD shell = 0;
        GetWindowThreadProcessId(GetShellWindow(), &shell);
        if (shell != trayProcess) {
            if (trayHook) { UnhookWinEvent(trayHook); trayHook = nullptr; }
            trayProcess = shell;
            if (shell) trayHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                RecoveryEvent, shell, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        }
        const HWND desktop = SuppressRecovery() ? nullptr : recovery::CurrentDesktop();
        if (!desktop) {
            if (window) KillTimer(window, RecoveryTimer);
            desktopRecovery.Reset();
            recoveryArmed = false; recoveryPosted = false; settledDesktop = nullptr; return;
        }
        if (desktop != settledDesktop) {
            desktopRecovery.Reset();
            settledDesktop = desktop;
            KillTimer(window, RecoveryTimer); recoveryArmed = false;
        }
        // Coalesce foreground/tray events; Explorer's animation can emit many.
        if (!recoveryArmed) {
            recoveryChecks = 0;
            recoveryArmed = true;
        }
        // There is no intentional first-frame delay. A native event can arrive
        // after Explorer already obscured the tray; immediately re-read every
        // guard in the callback (or coalesce a non-event request). Our events do
        // not reset the bounded follow-up cadence.
        if (!recoveryPosted) {
            recoveryEventTime = eventTime; recoveryEventKind = eventKind;
            if (eventKind) {
                // WinEvent is already marshalled to this UI thread. Sampling
                // here avoids an extra queue turn; the Explorer write itself
                // remains asynchronous and only targets an observed occlusion.
                RecoveryTick(false);
            } else recoveryPosted = PostMessageW(window, RecoveryCheck, 0, 0) != FALSE;
            if (!recoveryPosted && !recoveryChecks) recoveryArmed = false;
        }
    }
    void RecoveryTick(bool timed) {
        namespace recovery = platform::windows::taskbar_desktop_recovery;
        if (recoveryChecking) return;
        if (!recoveryArmed || !settledDesktop || SuppressRecovery() || recovery::CurrentDesktop() != settledDesktop) {
            desktopRecovery.Reset();
            KillTimer(window, RecoveryTimer); recoveryArmed = false; settledDesktop = nullptr; return;
        }
        recoveryChecking = true;
        struct Finish { bool& active; ~Finish() { active = false; } } finish{recoveryChecking};
        const auto sampledAt = GetTickCount64();
        desktopRecovery.Tick(settledDesktop, SuppressRecovery());
        if (!recoveryChecks) platform::windows::diag::Log("taskbar-desktop",
            "first-check event=" + std::to_string(recoveryEventKind) +
            " eventTick=" + std::to_string(recoveryEventTime) +
            " sampledTick=" + std::to_string(sampledAt) +
            " finishedTick=" + std::to_string(GetTickCount64()));
        // A short bounded follow-up covers Explorer's delayed Win+D reorder.
        // No recurring timer remains when an application is in front or after
        // the transition; a later tray/foreground event arms a new check.
        if (!timed && recoveryChecks) return;
        if (++recoveryChecks >= 5) {
            KillTimer(window, RecoveryTimer); recoveryArmed = false;
        } else SetTimer(window, RecoveryTimer, recoveryChecks == 1 ? 300 : 500, nullptr);
    }
    static void CALLBACK RecoveryEvent(HWINEVENTHOOK hook, DWORD event, HWND target, LONG object, LONG child, DWORD, DWORD eventTime) {
        if (!recoveryOwner || recoveryOwner->stopped) return;
        if(hook==recoveryOwner->locationHook){
            if(object==OBJID_WINDOW&&child==CHILDID_SELF&&target){
                const auto active=GetForegroundWindow();
                if(active&&(target==active||target==GetAncestor(active,GA_ROOTOWNER))&&
                    !recoveryOwner->TryManualFullscreenReveal(eventTime,event))recoveryOwner->QueueDockOwnerCheck();
            }
            return;
        }
        if (event == EVENT_SYSTEM_FOREGROUND) {
            // WinEvent already runs on this UI thread. A confirmed classic
            // fullscreen->native transition should not wait for another posted
            // message behind a busy Dock render; ambiguous shell focus still
            // follows the original coalesced route.
            using Owner=taskbar::DockOwner;
            if(!recoveryOwner->TryManualFullscreenReveal(eventTime,event)){
                if(edition::compat.load() && taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load()) &&
                    taskbar::dockOwner.load()==Owner::Fullscreen && recoveryOwner->ForegroundOwner()==Owner::Windows)
                    recoveryOwner->UpdateDockOwner();
                else recoveryOwner->QueueDockOwnerCheck();
            }
            // Even the same Explorer HWND must settle again after an app exits.
            recoveryOwner->settledDesktop = nullptr;
            recoveryOwner->ArmRecovery(eventTime, event); return;
        }
        if (object != OBJID_WINDOW || child != CHILDID_SELF || !target) return;
        wchar_t name[64]{};
        DWORD targetProcess = 0; GetWindowThreadProcessId(target, &targetProcess);
        if (GetClassNameW(target, name, 64) &&
            (!wcscmp(name, L"Shell_TrayWnd") || !wcscmp(name, L"Shell_SecondaryTrayWnd")))
            recoveryOwner->ArmRecovery(eventTime, event);
        else if (targetProcess == recoveryOwner->trayProcess &&
            (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW")))
            recoveryOwner->ArmRecovery(eventTime, event);
    }
    Notify notify;
    HWND window = nullptr;
    std::atomic_bool posted{false};
    bool systemRecovery = false;
    platform::windows::TaskbarRuntime runtime;
    taskbar::Preferences requested;
    bool stopped = false;
    HWINEVENTHOOK foregroundHook = nullptr, trayHook = nullptr, locationHook=nullptr;
    bool dockOwnerPosted=false;
    DWORD trayProcess = 0;
    HWND settledDesktop = nullptr;
    unsigned recoveryChecks = 0;
    bool recoveryArmed = false, recoveryPosted = false, recoveryChecking = false;
    DWORD recoveryEventTime = 0, recoveryEventKind = 0;
    platform::windows::taskbar_desktop_recovery::Recovery desktopRecovery;
    static inline thread_local Impl* recoveryOwner = nullptr;
};
TaskbarSession::TaskbarSession(HINSTANCE i, platform::windows::TaskbarPaths p, Notify n,
                               settings::IFileStore* f, platform::windows::TaskbarRuntime::PortFactory factory)
    : impl_(std::make_unique<Impl>(i, std::move(p), std::move(n), f, std::move(factory))) {}
TaskbarSession::~TaskbarSession() = default;
void TaskbarSession::WatchDock(std::function<bool()> running,std::function<bool()> syncDock){
    if(!impl_->systemRecovery||!impl_->window)return;
    impl_->dockRunning=std::move(running);
    impl_->syncDock=std::move(syncDock);
    SetTimer(impl_->window,DockOwnerTimer,180,nullptr);
}
bool TaskbarSession::Restore() { return impl_->window && !impl_->stopped && impl_->runtime.Restore(); }
bool TaskbarSession::Apply(taskbar::Preferences p) { return impl_->Apply(p); }
bool TaskbarSession::HandleEdition(std::wstring_view message){ return impl_->HandleEdition(message); }
bool TaskbarSession::RevealForTray() { return !taskbar::editionLocked.load() && impl_->window && !impl_->stopped && impl_->runtime.RevealForTray(); }
taskbar::Preferences TaskbarSession::Preferences() const { return impl_->requested; }
std::wstring TaskbarSession::State() const { return impl_->State(); }
bool TaskbarSession::Running() const { return impl_->runtime.Snapshot().state.running; }
bool TaskbarSession::HasWork() const {
    const auto snapshot = impl_->runtime.Snapshot();
    return snapshot.applying || snapshot.worker || snapshot.state.pendingRecovery || snapshot.state.running;
}
bool TaskbarSession::HasRecovery() const { return impl_->runtime.Snapshot().state.pendingRecovery; }
bool TaskbarSession::Shutdown() { return impl_->Shutdown(); }
}  // namespace lume::shell
