#include "platform/windows/taskbar/taskbar_runtime.h"
#include "core/taskbar/edition_lock.h"
#include "platform/windows/taskbar/taskbar_port.h"
#include "platform/windows/taskbar/taskbar_watch.h"
#include "platform/windows/taskbar/taskbar_start_surface.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <algorithm>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace lume::platform::windows {
namespace {
constexpr ULONGLONG ClassicMaintainMs = 100;
constexpr ULONGLONG NativeRevealSettleMs = 1000, NativeRevealPollMs = 25;
constexpr ULONGLONG ManualFullscreenPriorityMs = 200, ManualFullscreenPollMs = 16;
bool TransientNativeReveal(taskbar::Error error) {
    using E=taskbar::Error;
    return error==E::Discover || error==E::ReadAppearance || error==E::ApplyAppearance ||
        error==E::ReadVisibility || error==E::ApplyVisibility || error==E::Recovery;
}
bool UnlockedStartAccent(const taskbar::Status& s) {
    return s.mode==taskbar::Mode::Classic && s.preferences.enabled && s.preferences.transparentTaskbar &&
        (taskbar::fullscreenStartReveal.load()||(!s.preferences.autoHideTaskbar&&taskbar::editionUnlocked.load())) &&
        taskbar::dockOwner.load()==taskbar::DockOwner::Windows &&
        (taskbar::fullscreenStartReveal.load()||taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load())) &&
        taskbar_start_surface::Active(GetForegroundWindow());
}
bool StartAccentTransient(taskbar::Error error) {
    using E=taskbar::Error;
    return error==E::Discover || error==E::ReadAppearance || error==E::ApplyAppearance;
}
bool TrayInteractionActive() {
    const auto foreground = GetForegroundWindow();
    wchar_t name[96]{};
    if (!foreground || !GetClassNameW(foreground, name, 96)) return false;
    return wcscmp(name,L"Shell_TrayWnd")==0 || wcscmp(name,L"NotifyIconOverflowWindow")==0 ||
        wcscmp(name,L"TopLevelWindowForOverflowXamlIsland")==0;
}
bool Equal(const taskbar::Status& a, const taskbar::Status& b) {
    return a.preferences == b.preferences && a.mode == b.mode && a.error == b.error &&
        a.running == b.running && a.pendingRecovery == b.pendingRecovery && a.taskbars == b.taskbars &&
        a.active == b.active && a.hideApplied == b.hideApplied &&
        a.effectiveAutoHide == b.effectiveAutoHide && a.fullyHidden == b.fullyHidden &&
        a.autoHideDemand == b.autoHideDemand;
}
bool Equal(const taskbar::TransparencyStatus& a, const taskbar::TransparencyStatus& b) {
    return a.effectStatus == b.effectStatus && a.taskbarType == b.taskbarType && a.stage == b.stage && a.hresult == b.hresult &&
        a.registeredTaskbars == b.registeredTaskbars && a.backgrounds == b.backgrounds &&
        a.appliedTaskbars == b.appliedTaskbars;
}
}
struct TaskbarRuntime::Impl {
    Impl(TaskbarPaths paths, Notify changed, settings::IFileStore* files, PortFactory factory)
        : notify(std::move(changed)), store(files ? *files : localFiles),
          port(factory ? factory(paths, cancel) : paths.allowSystemEffects ? std::make_unique<WindowsTaskbarPort>(paths, cancel) : nullptr),
          controller(port ? std::make_unique<taskbar::Controller>(store, paths.stateFile, *port) : nullptr) {
        if (controller) { status.state = controller->Snapshot(); status.loaded = controller->Loaded(); }
        else { status.state.error = paths.allowSystemEffects ? taskbar::Error::Unsupported : taskbar::Error::SystemEffectsDisabled; status.loaded = taskbar::LoadState::Failed; }
    }
    ~Impl() { Shutdown(); }
    void Publish(bool exiting = false, std::optional<taskbar::Error> error = {}) {
        Notify callback;
        const auto nextState = controller->Snapshot();
        taskbar::TransparencyStatus transparency;
        if (nextState.preferences.enabled && nextState.preferences.transparentTaskbar) {
            if (nextState.mode == taskbar::Mode::Classic) {
                transparency.effectStatus = nextState.running && nextState.error == taskbar::Error::None ? "applied" : "pending";
                transparency.stage = "classic-accent";
                transparency.taskbarType = "classic";
                transparency.registeredTaskbars = static_cast<std::uint32_t>(nextState.taskbars);
                transparency.backgrounds = transparency.registeredTaskbars;
                transparency.appliedTaskbars = transparency.effectStatus == "applied" ? transparency.registeredTaskbars : 0;
            } else {
                transparency = port->Transparency();
                if (transparency.effectStatus == "inactive") transparency.effectStatus = "initializing";
            }
            if (nextState.error != taskbar::Error::None && !nextState.running && transparency.effectStatus != "applied")
                transparency.effectStatus = "failed";
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto next = controller->Snapshot(); if (error) next.error = *error;
            const bool applying = pending.has_value();
            if (!Equal(status.state, next) || !Equal(status.transparency, transparency) || status.applying != applying || exiting) {
                status.state = next; status.loaded = controller->Loaded();
                if (!Equal(status.transparency, transparency)) {
                    diag::Log("taskbar-effect", "status=" + transparency.effectStatus + " stage=" + transparency.stage +
                        " type=" + transparency.taskbarType +
                        " hr=" + std::to_string(transparency.hresult) +
                        " registered=" + std::to_string(transparency.registeredTaskbars) +
                        " backgrounds=" + std::to_string(transparency.backgrounds) +
                        " applied=" + std::to_string(transparency.appliedTaskbars));
                }
                status.transparency = std::move(transparency);
                status.applying = applying; ++status.revision; callback = notify;
            }
            if (exiting) status.worker = false;
        }
        if (callback) callback();
    }
    bool Start(std::optional<taskbar::Preferences> next, std::optional<bool> demand = {}, unsigned revealMs = 0, bool nativeReveal = false, std::optional<TaskbarManualReveal> manualEvent = {}) {
        std::lock_guard<std::mutex> operation(operationMutex);
        std::thread finished;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopped || !controller || status.loaded == taskbar::LoadState::Failed) return false;
            if (revealMs) revealUntil = GetTickCount64() + std::min(revealMs, 30000u);
            if ((demand && *demand) || (next && (!next->enabled || next->autoHideTaskbar))) {
                nativeRevealUntil=0;manualRevealAt=0;manualRevealEvent.reset();
            }
            if (nativeReveal && demand && !*demand) {
                const auto now=GetTickCount64();
                nativeRevealUntil=now+NativeRevealSettleMs;
                manualRevealAt=manualEvent?now:0;
                manualRevealEvent=manualEvent;
            }
            if (status.worker) {
                if (next) { pending = *next; accepted = *next; }
                if (demand) pendingDemand = *demand;
                cancel = true; status.applying = true;
                SetEvent(requestEvent); return true;
            }
            if (worker.joinable()) finished = std::move(worker);
        }
        if (finished.joinable()) finished.join();
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (next) pending = *next;
            if (demand) demandValue = *demand; // No worker runs, so the mutex owns it.
            const bool win11Reveal=nativeReveal&&
                (status.state.mode==taskbar::Mode::Windows11X64||status.state.mode==taskbar::Mode::Windows11Arm64);
            if (!next && !demandValue && !revealUntil && !win11Reveal && !status.state.preferences.enabled && !status.state.pendingRecovery) return true;
            requestEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!requestEvent) { status.state.error = taskbar::Error::Watch; return false; }
            cancel = false; status.worker = true; status.applying = true;
            try { worker = std::thread([this] { Run(); }); }
            catch (...) {
                CloseHandle(requestEvent); requestEvent = nullptr;
                status.worker = false; status.applying = false; status.state.error = taskbar::Error::Watch;
                return false;
            }
            if (next) accepted = *next;
        }
        return true;
    }
    void CloseEvent() {
        std::lock_guard<std::mutex> lock(mutex);
        if (requestEvent) { CloseHandle(requestEvent); requestEvent = nullptr; }
    }
    void Run() {
        TaskbarWatch watch;
        bool watching = false;
        unsigned failures = 0;
        ULONGLONG due = 0;
        bool settle = false;
        for (;;) {
            std::optional<taskbar::Preferences> request;
            bool stop = false, demand = false, reveal = false;
            ULONGLONG nativeRevealDeadline=0,manualStarted=0;
            std::optional<TaskbarManualReveal> manualEvent;
            {
                std::lock_guard<std::mutex> lock(mutex);
                stop = stopped; request = pending; pending.reset();
                if (pendingDemand) { demandValue = *pendingDemand; pendingDemand.reset(); }
                demand = demandValue;
                if (revealUntil && GetTickCount64() >= revealUntil) {
                    revealUntil = TrayInteractionActive() ? GetTickCount64() + 1000 : 0;
                }
                reveal = revealUntil != 0;
                nativeRevealDeadline=nativeRevealUntil;
                manualStarted=manualRevealAt;
                manualEvent=std::exchange(manualRevealEvent,std::nullopt);
                ResetEvent(requestEvent);
                if (!stop) cancel = false;
            }
            if (stop) {
                const bool restored = controller->Shutdown(request);
                watch.Stop(); CloseEvent(); Publish(true);
                controller.reset(); port.reset();
                std::lock_guard<std::mutex> lock(mutex);
                shutdownOk = restored; status.applying = false;
                return;
            }
            if (controller->AutoHideDemand() != demand) {
                controller->SetAutoHideDemand(demand);
                failures = 0; settle = false;
            }
            controller->SetTrayReveal(reveal);
            const auto before = controller->Snapshot();
            const bool reloaded = before.error == taskbar::Error::CoreRestartRequired && port->CoreReloadResolved();
            if (reloaded) port->ResetCoreFailure();
            if (request) { failures = 0; settle = false; }
            const bool wantsActive = before.active || (request && request->enabled);
            bool watchFailed = false;
            if (!watching && (before.pendingRecovery || wantsActive)) {
                watching = watch.Start();
                watchFailed = !watching;
            }
            // Restoration must work even when hooks/window creation fail. Keep
            // this worker alive while recovery is pending so its mutex ownership
            // never moves to a different thread. Enabling requires a listener.
            const auto workerTick=manualStarted?GetTickCount64():0;
            const bool ok = watchFailed && wantsActive
                ? controller->Shutdown() : request ? controller->Apply(*request)
                : reloaded ? controller->Tick()
                : taskbar::RequiresExplicitRetry(before.error) && (before.active || before.pendingRecovery)
                    ? controller->MaintainHiding() : controller->Tick();
            const auto revealMode=controller->Snapshot().mode;
            const bool win11Reveal=revealMode==taskbar::Mode::Windows11X64||revealMode==taskbar::Mode::Windows11Arm64;
            const bool nativeRevealActive=nativeRevealDeadline>GetTickCount64() && !demand &&
                taskbar::dockOwner.load()==taskbar::DockOwner::Windows &&
                (taskbar::fullscreenStartReveal.load() || taskbar::SelectsNativeTaskbar(taskbar::maximizedTaskbarMode.load()) ||
                 (win11Reveal&&taskbar::editionUnlocked.load())) &&
                (revealMode==taskbar::Mode::Classic||win11Reveal);
            const auto revealError=controller->Snapshot().error;
            const bool manualPriority=nativeRevealActive&&manualStarted&&GetTickCount64()-manualStarted<ManualFullscreenPriorityMs&&
                (taskbar::fullscreenStartReveal.load()||taskbar::editionUnlocked.load())&&!cancel.load();
            // A transient accent discovery failure must not postpone visibility
            // once the existing native surface is ready to be restored. The
            // controller still verifies owner, auto-hide, receipt and style.
            if (nativeRevealActive && !cancel.load() && (win11Reveal || ok || (manualPriority && TransientNativeReveal(revealError))))
                controller->ConfirmNativeReveal();
            // Start/Search can reset the native accent after its reveal. Do
            // not wait through multi-second generic discovery backoff while
            // this verified shell surface is open. This is appearance only;
            // all existing handoff and visibility operations are unchanged.
            const bool startAccentRetry=!ok&&!cancel.load()&&StartAccentTransient(revealError)&&
                UnlockedStartAccent(controller->Snapshot());
            if(startAccentRetry)controller->RefreshUnlockedStartAccent();
            if (manualEvent)diag::Log("taskbar-unlocked-reveal",
                "event="+std::to_string(manualEvent->eventKind)+" eventLagMs="+std::to_string(manualEvent->eventLagMs)+
                " enqueueMs="+std::to_string(manualEvent->decisionTick?manualStarted-manualEvent->decisionTick:0)+
                " workerWaitMs="+std::to_string(workerTick-manualStarted)+
                " applyMs="+std::to_string(GetTickCount64()-workerTick)+" result="+std::string(taskbar::ErrorName(revealError)));
            if (!ok && controller->Snapshot().error == taskbar::Error::Cancelled) {
                // Superseded by a newer request: run it instead of reporting.
                std::lock_guard<std::mutex> lock(mutex);
                if (stopped || pending || pendingDemand) continue;
            }
            const std::optional<taskbar::Error> watchError = watchFailed && ok && wantsActive
                ? std::optional<taskbar::Error>{taskbar::Error::Watch} : std::nullopt;
            Publish(false, watchError);
            const auto state = controller->Snapshot();
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stopped || pending || pendingDemand) continue;
                accepted.reset(); // Settled failures remain failures; exit only flushes unfinished requests.
                if ((!state.active || watchFailed) && !state.pendingRecovery && !(win11Reveal&&nativeRevealActive)) status.worker = false;
            }
            if ((!state.active || watchFailed) && !state.pendingRecovery && !(win11Reveal&&nativeRevealActive)) {
                watch.Stop(); CloseEvent(); Publish(true, watchError); return;
            }
            if (win11Reveal && nativeRevealActive) {
                // Bounded visibility settling regardless of optional core status.
                due=(std::min)(nativeRevealDeadline,GetTickCount64()+NativeRevealPollMs);
                settle=true;
            } else if (taskbar::RequiresExplicitRetry(state.error)) {
                // A transparency failure must not disable the independent hide
                // maintenance cadence, nor restart the known-failing core.
                due = state.active || state.pendingRecovery ? GetTickCount64() + 1000 : 0;
                settle = false;
            } else if (startAccentRetry) {
                due=GetTickCount64()+ClassicMaintainMs;
                settle=false;
            } else if (nativeRevealActive && (ok || TransientNativeReveal(state.error))) {
                // A foreground handoff can arrive while Explorer is rebuilding
                // the taskbar HWND or resetting its accent. Recover within the
                // bounded settle window instead of waiting through seconds of
                // the general error backoff; stop this cadence after 1 second.
                due=(std::min)(nativeRevealDeadline,GetTickCount64()+(manualPriority?ManualFullscreenPollMs:NativeRevealPollMs));
                settle=true;
                if(ok) failures=0;
            } else if (!ok) {
                // Six bounded retries, then only a new request or shell event can retry.
                ++failures;
                due = !taskbar::RequiresExplicitRetry(state.error) && failures <= 6
                    ? GetTickCount64() + (std::min)(30000ULL, 1000ULL << (failures - 1)) : 0;
                settle = false;
            } else {
                failures = 0;
                due = settle ? 0 : GetTickCount64() + 120;
                settle = true; // One delayed reapply covers Explorer's own redraw.
                // Win10 Explorer rewrites the taskbar accent without a reliable
                // event (TranslucentTB blocks it with an Explorer hook). Keep the
                // classic accent maintained, as the 1.0.1 helper did.
                if (state.running && state.mode == taskbar::Mode::Classic && state.preferences.enabled &&
                    state.preferences.transparentTaskbar)
                    due = GetTickCount64() + ClassicMaintainMs;
                if (state.running && state.fullyHidden)
                    due = GetTickCount64() + ClassicMaintainMs;
                // Periodic readback also covers an external change without a
                // shell event, without retrying terminal transparency failures.
                if (state.running || state.hideApplied) {
                    const auto checkAt = GetTickCount64() + 1000;
                    if (!due || due > checkAt) due = checkAt;
                }
            }
            bool repeat = false;
            if (reveal) {
                const auto checkAt = GetTickCount64() + 100;
                if (!due || due > checkAt) due = checkAt;
            }
            while (!repeat) {
                HANDLE handles[2]{requestEvent, nullptr}; DWORD count = 1;
                const auto signal = port->ExitSignal();
                if (state.running && signal) handles[count++] = reinterpret_cast<HANDLE>(signal);
                const auto now = GetTickCount64();
                const DWORD wait = due ? static_cast<DWORD>(due > now ? due - now : 0) : INFINITE;
                const auto result = MsgWaitForMultipleObjectsEx(count, handles, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT) { repeat = true; continue; }
                if (count == 2 && result == WAIT_OBJECT_0 + 1) { repeat = true; settle = false; continue; }
                if (result == WAIT_OBJECT_0 + count) {
                    MSG message{};
                    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&message); DispatchMessageW(&message);
                    }
                    const auto change = watch.Consume();
                    // A failing core's error dialog and exit generate window
                    // events themselves. Those events must not restart its
                    // backoff or turn the bounded retries into a tight loop.
                    // Framework and access failures require an explicit request.
                    if (change != TaskbarWatch::Change::None &&
                        !taskbar::RequiresExplicitRetry(state.error) &&
                        (!failures || change == TaskbarWatch::Change::Environment ||
                         (StartAccentTransient(state.error)&&UnlockedStartAccent(state)))) {
                        if (change == TaskbarWatch::Change::Environment) failures = 0;
                        settle = false;
                        const auto after = GetTickCount64();
                        if (!due || due > after + 50) due = after + 50;
                    }
                } else {
                    Publish(false, taskbar::Error::Watch);
                    WaitForSingleObject(requestEvent, INFINITE); repeat = true;
                }
            }
        }
    }
    bool Shutdown() {
        std::lock_guard<std::mutex> operation(operationMutex);
        std::thread finishing;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (stopped && !worker.joinable()) return shutdownOk;
            stopped = true; pending = accepted; cancel = true;
            if (requestEvent) SetEvent(requestEvent);
            if (worker.joinable()) finishing = std::move(worker);
        }
        if (finishing.joinable()) finishing.join();
        std::lock_guard<std::mutex> lock(mutex);
        status.worker = false; status.applying = false;
        return shutdownOk;
    }
    TaskbarRuntimeStatus Snapshot() const { std::lock_guard<std::mutex> lock(mutex); return status; }
    LocalSettingsFileStore localFiles;
    Notify notify;
    taskbar::RecordStore store;
    std::atomic_bool cancel{false};
    std::unique_ptr<taskbar::ITaskbarPort> port;
    std::unique_ptr<taskbar::Controller> controller;
    mutable std::mutex mutex;
    std::mutex operationMutex;
    std::optional<taskbar::Preferences> pending;
    std::optional<taskbar::Preferences> accepted;
    std::optional<bool> pendingDemand;
    bool demandValue = false;
    ULONGLONG revealUntil = 0, nativeRevealUntil = 0, manualRevealAt = 0;
    std::optional<TaskbarManualReveal> manualRevealEvent;
    std::thread worker;
    HANDLE requestEvent = nullptr;
    TaskbarRuntimeStatus status;
    bool stopped = false, shutdownOk = true;
};
TaskbarRuntime::TaskbarRuntime(TaskbarPaths p, Notify n, settings::IFileStore* f, PortFactory factory)
    : impl_(std::make_unique<Impl>(std::move(p), std::move(n), f, std::move(factory))) {}
TaskbarRuntime::~TaskbarRuntime() = default;
bool TaskbarRuntime::Apply(taskbar::Preferences p) { return impl_->Start(p); }
bool TaskbarRuntime::Restore() {
    {
        // No worker runs before the first Start, so this thread may use the controller.
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->controller && !impl_->status.worker) impl_->controller->RepairOrphans();
    }
    return impl_->Start({});
}
bool TaskbarRuntime::RequireAutoHide(bool value,bool nativeReveal,std::optional<TaskbarManualReveal> manualEvent) {
    return impl_->Start({},value,0,nativeReveal,manualEvent);
}
bool TaskbarRuntime::RevealForTray(unsigned milliseconds) { return milliseconds && impl_->Start({}, {}, milliseconds); }
bool TaskbarRuntime::Shutdown() { return impl_->Shutdown(); }
TaskbarRuntimeStatus TaskbarRuntime::Snapshot() const { return impl_->Snapshot(); }
}  // namespace lume::platform::windows
