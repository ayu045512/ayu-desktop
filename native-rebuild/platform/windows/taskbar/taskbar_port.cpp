#include "platform/windows/taskbar/taskbar_port.h"
#include "platform/windows/taskbar/taskbar_core_process.h"
#include "platform/windows/taskbar/taskbar_frameworks.h"
#include "platform/windows/taskbar/taskbar_visibility.h"
#include "platform/windows/taskbar/taskbar_desktop_recovery.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace lume::platform::windows {
using taskbar::Error;
namespace {
template<class T> T Function(HMODULE module, const char* name) {
    const auto address = module ? GetProcAddress(module, name) : nullptr;
    T result = nullptr; static_assert(sizeof(result) == sizeof(address));
    std::memcpy(&result, &address, sizeof(result)); return result;
}
struct Accent { DWORD state, flags, color, animation; };
struct Attribute { int attribute; void* data; SIZE_T bytes; };
using Composition = BOOL (WINAPI*)(HWND, Attribute*);
std::uint64_t Created(HANDLE process) {
    FILETIME birth{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(process, &birth, &exit, &kernel, &user)) return 0;
    return (static_cast<std::uint64_t>(birth.dwHighDateTime) << 32) | birth.dwLowDateTime;
}
bool Identity(HWND window, taskbar::Appearance& out, bool primaryRequired = false) {
    wchar_t name[64]{};
    if (!GetClassNameW(window, name, 64) ||
        (wcscmp(name, L"Shell_TrayWnd") && (primaryRequired || wcscmp(name, L"Shell_SecondaryTrayWnd")))) return false;
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t path[32768]{}; DWORD size = 32768;
    const auto created = Created(process);
    const bool explorer = QueryFullProcessImageNameW(process, 0, path, &size) &&
        _wcsicmp(std::filesystem::path(path).filename().c_str(), L"explorer.exe") == 0;
    CloseHandle(process);
    if (!explorer || !created) return false;
    out.window = reinterpret_cast<std::uintptr_t>(window); out.process = pid; out.processCreated = created;
    return true;
}
bool Current(const taskbar::Appearance& saved) {
    taskbar::Appearance current;
    return Identity(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(saved.window)), current) &&
        taskbar::SameTarget(saved, current);
}
bool Conflict() {
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return true;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry); bool conflict = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"TranslucentTB.exe") &&
            _wcsicmp(entry.szExeFile, L"LumeTaskbarCore.exe") &&
            _wcsicmp(entry.szExeFile, L"AyuTaskbarCore.exe")) continue;
        DWORD candidate = 0;
        if (ProcessIdToSessionId(entry.th32ProcessID, &candidate) && candidate == session) {
            conflict = true; break;
        }
    }
    CloseHandle(snapshot); return conflict;
}
// The existing GPL-licensed taskbar runtime ships ExplorerHooks.dll. Its
// pinned upstream protocol requests a synchronous verdict before Explorer
// overwrites WCA_ACCENT_POLICY (TTBHook_RequestAttributeRefresh).
// Use a dedicated non-blocking responder rather than the taskbar worker:
// that worker can itself be waiting on a shell operation. Never suppress
// any other HWND or any received message outside owned classic appearances.
class ClassicAccentGuard {
    static constexpr const wchar_t* WorkerClass=L"TTB_WorkerWindow";
    using Inject=HHOOK(*)(HWND) noexcept;
    struct Hook {taskbar::Appearance target;HHOOK handle=nullptr;};
    std::vector<Hook> hooks_;
    std::mutex mutex_;
    std::map<HWND,DWORD> targets_;
    std::thread thread_;
    HWND worker_=nullptr;
    HMODULE module_=nullptr;
    Inject inject_=nullptr;
    UINT refresh_=0;
    ULONGLONG nextRetry_=0;
    bool reportedUnavailable_=false;
    static LRESULT CALLBACK WindowProc(HWND h,UINT msg,WPARAM w,LPARAM l) {
        auto* self=reinterpret_cast<ClassicAccentGuard*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<ClassicAccentGuard*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self&&msg==self->refresh_){
            const auto target=reinterpret_cast<HWND>(l);
            // No cross-process calls, disk I/O, or taskbar-worker waits here.
            // A zero response allows Explorer's own call to proceed unchanged.
            DWORD expected=0;
            {
                std::lock_guard<std::mutex> lock(self->mutex_);
                const auto found=self->targets_.find(target);
                if(found!=self->targets_.end())expected=found->second;
            }
            if(!expected)return 0;
            DWORD actual=0;GetWindowThreadProcessId(target,&actual);
            wchar_t name[64]{};
            return actual==expected&&GetClassNameW(target,name,ARRAYSIZE(name))&&
                (!wcscmp(name,L"Shell_TrayWnd")||!wcscmp(name,L"Shell_SecondaryTrayWnd"))?1:0;
        }
        if(msg==WM_CLOSE){DestroyWindow(h);PostQuitMessage(0);return 0;}
        return DefWindowProcW(h,msg,w,l);
    }
    bool Start(const TaskbarPaths& paths,const std::atomic_bool& cancel) {
#if !defined(_M_X64) && !defined(__x86_64__)
        (void)paths;(void)cancel;return false;
#else
        if(worker_)return FindWindowW(WorkerClass,WorkerClass)==worker_;
        if(cancel||FindWindowW(WorkerClass,WorkerClass))return false;
        SYSTEM_INFO native{};GetNativeSystemInfo(&native);
        if(native.wProcessorArchitecture!=PROCESSOR_ARCHITECTURE_AMD64)return false;
        std::filesystem::path library;
        if(StageClassicAccentHook(paths,cancel,library)!=Error::None)return false;
        module_=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module_)return false;
        inject_=Function<Inject>(module_,"InjectExplorerHook");
        refresh_=RegisterWindowMessageW(L"TTBHook_RequestAttributeRefresh");
        if(!inject_||!refresh_){Stop();return false;}
        try{
            std::promise<HWND> ready;auto result=ready.get_future();
            thread_=std::thread([this,ready=std::move(ready)]()mutable{
                const auto instance=GetModuleHandleW(nullptr);
                WNDCLASSW cls{};cls.lpfnWndProc=WindowProc;cls.hInstance=instance;cls.lpszClassName=WorkerClass;
                const bool registered=RegisterClassW(&cls)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
                const auto h=registered?CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,
                    WorkerClass,WorkerClass,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,this):nullptr;
                ready.set_value(h);
                if(h){MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}}
            });
            worker_=result.get();
        }catch(...){Stop();return false;}
        if(!worker_||FindWindowW(WorkerClass,WorkerClass)!=worker_){Stop();return false;}
        return true;
#endif
    }
    void Erase(const taskbar::Appearance& target){
        const auto h=reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.window));
        {
            std::lock_guard<std::mutex> lock(mutex_);targets_.erase(h);
        }
        for(auto it=hooks_.begin();it!=hooks_.end();){
            if(taskbar::SameTarget(it->target,target)){
                if(it->handle)UnhookWindowsHookEx(it->handle);
                it=hooks_.erase(it);
            }else ++it;
        }
        if(hooks_.empty())Stop();
    }
public:
    ~ClassicAccentGuard(){Stop();}
    void Stop(){
        // Fail open before unhooking: even if Explorer still has the DLL
        // briefly loaded after shutdown, the native appearance is no longer
        // intercepted. The verified cache copy is not in the install tree.
        {std::lock_guard<std::mutex> lock(mutex_);targets_.clear();}
        for(const auto& hook:hooks_)if(hook.handle)UnhookWindowsHookEx(hook.handle);
        hooks_.clear();
        if(worker_)PostMessageW(worker_,WM_CLOSE,0,0);
        if(thread_.joinable())thread_.join();
        worker_=nullptr;inject_=nullptr;refresh_=0;
        if(module_){FreeLibrary(module_);module_=nullptr;}
    }
    void Prune(const std::vector<taskbar::Appearance>& current){
        std::vector<taskbar::Appearance> stale;
        for(const auto& hook:hooks_)if(std::none_of(current.begin(),current.end(),
            [&](const auto& item){return taskbar::SameTarget(item,hook.target);}))stale.push_back(hook.target);
        for(const auto& old:stale)Erase(old);
    }
    void Remove(const taskbar::Appearance& original){Erase(original);}
    void Ensure(const taskbar::Appearance& target,const TaskbarPaths& paths,const std::atomic_bool& cancel){
        if(cancel)return;
        if(worker_&&FindWindowW(WorkerClass,WorkerClass)!=worker_)Stop();
        if(std::any_of(hooks_.begin(),hooks_.end(),[&](const auto& h){return taskbar::SameTarget(h.target,target);}))return;
        if(GetTickCount64()<nextRetry_)return;
        nextRetry_=GetTickCount64()+5000; // No high-frequency failing install attempts.
        const auto hwnd=reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.window));
        if(!Current(target)||!Start(paths,cancel)){
            if(!reportedUnavailable_){diag::Log("taskbar-classic-guard","unavailable; using existing accent maintenance");reportedUnavailable_=true;}
            return;
        }
        if(cancel||!Current(target)){if(hooks_.empty())Stop();return;}
        // Only register an appearance after the host applied its transparent
        // policy successfully. The callback never changes visibility or ordering.
        {std::lock_guard<std::mutex> lock(mutex_);targets_[hwnd]=target.process;}
        const auto hook=inject_(hwnd);
        DWORD_PTR ignored=0;
        if(!hook||!SendMessageTimeoutW(hwnd,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,250,&ignored)){
            if(hook)UnhookWindowsHookEx(hook);
            {std::lock_guard<std::mutex> lock(mutex_);targets_.erase(hwnd);}
            if(hooks_.empty())Stop();
            if(!reportedUnavailable_){diag::Log("taskbar-classic-guard","hook unavailable; using existing accent maintenance");reportedUnavailable_=true;}
            return;
        }
        hooks_.push_back({target,hook});nextRetry_=0;reportedUnavailable_=false;
        diag::Log("taskbar-classic-guard","verified Explorer taskbar accent protection active");
    }
};
}
struct WindowsTaskbarPort::Impl {
    Impl(TaskbarPaths value, const std::atomic_bool& c) : paths(std::move(value)), cancel(c) {
        core = std::make_unique<TaskbarCoreProcess>(cancel, [this](bool recovery, TaskbarCoreLaunch& launch) {
            if (Conflict()) return Error::Conflict;
            std::atomic_bool recoveryCancellation{false};
            const auto& cancellation = recovery ? recoveryCancellation : cancel;
            const bool arm64 = mode == taskbar::Mode::Windows11Arm64;
            const auto staged = StageTaskbarPayload(paths, arm64, cancellation, launch.executable);
            if (staged != Error::None) return staged;
            // The verified child overwrites a per-host report in place. Matching
            // child and Explorer identities reject content from earlier runs.
            launch.diagnosticsFile = paths.cacheRoot /
                (L"core-status-" + std::to_wstring(GetCurrentProcessId()) + L".json");
            // An already-installed core must still restore Explorer during
            // shutdown. Missing-framework deployment, however, is cancellable:
            // closing Lume must not begin or wait for a new installation.
            if (recovery && QueryTaskbarFrameworks(arm64).Ready()) return Error::None;
            return EnsureTaskbarFrameworks(launch.executable.parent_path() / L"frameworks", arm64, cancel);
        });
    }
    ~Impl() {
        // A failed normal shutdown deliberately leaves the durable ownership
        // journal intact. Job close is only final process containment.
        core.reset();
        Release();
    }
    void Release() {
        guard.Stop();
        if (ownership) { ReleaseMutex(ownership); CloseHandle(ownership); ownership = nullptr; }
    }
    Error Acquire(bool transparency, taskbar::Mode& output) {
        if (!paths.allowSystemEffects) return Error::SystemEffectsDisabled;
        const bool alreadyOwned = ownership != nullptr;
        const auto fail = [&](Error error) { if (!alreadyOwned) Release(); return error; };
        if (!ownership) {
            HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\Lume.NativeTaskbar.Owner.v1");
            if (!mutex) return Error::Busy;
            const DWORD wait = WaitForSingleObject(mutex, 0);
            if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) { CloseHandle(mutex); return Error::Busy; }
            ownership = mutex;
        }
        using Version = LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
        RTL_OSVERSIONINFOW version{}; version.dwOSVersionInfoSize = sizeof(version);
        const auto read = Function<Version>(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
        if (!read || read(&version) != 0 || version.dwMajorVersion < 10) return fail(Error::Unsupported);
        SYSTEM_INFO info{}; GetNativeSystemInfo(&info);
        const bool arm64 = info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
        if (version.dwBuildNumber < 22000) mode = taskbar::Mode::Classic;
        else if (arm64) mode = taskbar::Mode::Windows11Arm64;
        else if (info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) mode = taskbar::Mode::Windows11X64;
        else return fail(Error::Unsupported);
        output = mode;
        if (transparency) {
            if (!core->HasProcess() && Conflict()) return fail(Error::Conflict);
            if (mode == taskbar::Mode::Classic) {
                get = Function<Composition>(GetModuleHandleW(L"user32.dll"), "GetWindowCompositionAttribute");
                set = Function<Composition>(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
                if (!get || !set) return fail(Error::Unsupported);
            } else {
                std::filesystem::path executable;
                const auto error = StageTaskbarPayload(paths, arm64, cancel, executable);
                if (error != Error::None) return fail(error);
                // Framework installation runs on the taskbar worker for the
                // actual launch user, before any appearance/recovery mutation.
                const auto frameworks = EnsureTaskbarFrameworks(executable.parent_path() / L"frameworks", arm64, cancel);
                if (frameworks != Error::None) return fail(frameworks);
            }
        }
        return Error::None;
    }
    Error StartCore() {
        if (!paths.allowSystemEffects) return Error::SystemEffectsDisabled;
        return core->Start();
    }
    Error StopCore(bool previous) {
        if (!paths.allowSystemEffects) return Error::SystemEffectsDisabled;
        return core->Stop(previous);
    }
    TaskbarPaths paths;
    const std::atomic_bool& cancel;
    taskbar::Mode mode = taskbar::Mode::Unknown;
    Composition get = nullptr, set = nullptr;
    HANDLE ownership = nullptr;
    std::unique_ptr<TaskbarCoreProcess> core;
    ClassicAccentGuard guard;
};
WindowsTaskbarPort::WindowsTaskbarPort(TaskbarPaths p, const std::atomic_bool& c)
    : impl_(std::make_unique<Impl>(std::move(p), c)) {}
WindowsTaskbarPort::~WindowsTaskbarPort() = default;
Error WindowsTaskbarPort::Acquire(bool transparency, taskbar::Mode& mode) { return impl_->Acquire(transparency, mode); }
void WindowsTaskbarPort::Release() { impl_->Release(); }
Error WindowsTaskbarPort::ReadAutoHide(bool& value) {
    const auto window = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!window) return Error::ReadAutoHide;
    APPBARDATA data{}; data.cbSize = sizeof(data); data.hWnd = window;
    value = (SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0;
    return Error::None;
}
Error WindowsTaskbarPort::SetAutoHide(bool value) {
    if (!impl_->paths.allowSystemEffects) return Error::SystemEffectsDisabled;
    if (!impl_->ownership) return Error::Busy;
    const auto window = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!window) return Error::ApplyAutoHide;
    APPBARDATA data{}; data.cbSize = sizeof(data); data.hWnd = window;
    const auto current = SHAppBarMessage(ABM_GETSTATE, &data);
    data.lParam = static_cast<LPARAM>(value ? current | ABS_AUTOHIDE : current & ~static_cast<UINT_PTR>(ABS_AUTOHIDE));
    SHAppBarMessage(ABM_SETSTATE, &data);
    data.lParam = 0;
    // Windows 11 applies the change asynchronously: an immediate read can still
    // report the old state although the taskbar does change. Wait briefly.
    for (int i = 0; i < 20; ++i) {
        if (((SHAppBarMessage(ABM_GETSTATE, &data) & ABS_AUTOHIDE) != 0) == value) return Error::None;
        if (impl_->cancel) return Error::Cancelled;
        Sleep(50);
    }
    return Error::ApplyAutoHide;
}
Error WindowsTaskbarPort::ReadVisibility(std::vector<taskbar::Visibility>& output) {
    std::vector<taskbar_visibility::detail::Candidate> candidates;
    if (!taskbar_visibility::detail::GatherTaskbarCandidates(candidates) || candidates.empty()) return Error::Discover;
    std::vector<taskbar::Visibility> found;
    for (const auto& candidate : candidates) {
        taskbar::Visibility original;
        // A recognized taskbar whose identity cannot be verified is a failure,
        // not a non-taskbar. No candidate from FindWindow bypasses this check.
        if (!Identity(candidate.window, original, candidate.primary) ||
            !taskbar_visibility::Capture(candidate.window, original) ||
            found.size() >= taskbar::MaxTaskbars) return Error::ReadVisibility;
        found.push_back(original);
    }
    output = std::move(found); return Error::None;
}
Error WindowsTaskbarPort::Hide(const taskbar::Visibility& original) {
    if (!impl_->paths.allowSystemEffects) return Error::SystemEffectsDisabled;
    if (!impl_->ownership) return Error::Busy;
    if (!Current(original)) return Error::ApplyVisibility;
    return taskbar_visibility::Hide(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(original.window)))
        ? Error::None : Error::ApplyVisibility;
}
Error WindowsTaskbarPort::HideInPlace(const taskbar::Visibility& original) {
    if (!impl_->paths.allowSystemEffects) return Error::SystemEffectsDisabled;
    if (!impl_->ownership) return Error::Busy;
    if (!Current(original)) return Error::ApplyVisibility;
    return taskbar_visibility::Hide(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(original.window)),false)
        ? Error::None:Error::ApplyVisibility;
}
taskbar::RestoreResult WindowsTaskbarPort::RestoreVisibility(const taskbar::Visibility& original) {
    if (!impl_->paths.allowSystemEffects || !impl_->ownership) return taskbar::RestoreResult::Failed;
    const auto window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(original.window));
    if (!IsWindow(window)) return taskbar::RestoreResult::Gone;
    DWORD pid = 0; GetWindowThreadProcessId(window, &pid);
    if (pid != original.process) return taskbar::RestoreResult::Gone;
    taskbar::Appearance current;
    // A transient query/access failure is not proof that the original taskbar
    // vanished. Keep its visibility journal until identity can be checked.
    if (!Identity(window, current)) return taskbar::RestoreResult::Failed;
    if (!taskbar::SameTarget(original, current)) return taskbar::RestoreResult::Gone;
    return taskbar_visibility::Restore(window, original)
        ? taskbar::RestoreResult::Restored : taskbar::RestoreResult::Failed;
}
taskbar::RestoreResult WindowsTaskbarPort::RestoreVisibilityStyled(const taskbar::Visibility& original,const taskbar::Appearance& appearance) {
    if (!impl_->paths.allowSystemEffects || !impl_->ownership) return taskbar::RestoreResult::Failed;
    if(!taskbar::SameTarget(original,appearance))return RestoreVisibility(original);
    const auto window=reinterpret_cast<HWND>(static_cast<std::uintptr_t>(original.window));
    if(!IsWindow(window))return taskbar::RestoreResult::Gone;
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    if(pid!=original.process)return taskbar::RestoreResult::Gone;
    taskbar::Appearance current;
    if(!Identity(window,current))return taskbar::RestoreResult::Failed;
    if(!taskbar::SameTarget(original,current))return taskbar::RestoreResult::Gone;
    // Never expose a freshly restored native bar with an unprepared accent.
    // If Explorer is busy rebuilding its taskbar, retain the receipt and let
    // the short handoff retry apply the accent before revealing it.
    if (MakeTransparent(appearance)!=Error::None) return taskbar::RestoreResult::Failed;
    bool styled=false;
    const bool restored=taskbar_visibility::Restore(window,original,[&]{styled=MakeTransparent(appearance)==Error::None;});
    // SW_SHOWNA is asynchronous across processes; don't discard the receipt
    // until the native surface is genuinely visible.
    if (!restored || !styled || (original.visible && !IsWindowVisible(window)))
        return taskbar::RestoreResult::Failed;
    return taskbar::RestoreResult::Restored;
}
void WindowsTaskbarPort::ConfirmNativeRevealOrder(const taskbar::Visibility& target) {
    if (!impl_->paths.allowSystemEffects || !impl_->ownership) return;
    const auto window=reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.window));
    // Healthy taskbars are the common case throughout the settle window.
    if (!target.visible || (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST) || !Current(target)) return;
    taskbar_desktop_recovery::ConfirmNativeRevealOrder(window,target.process);
}
void WindowsTaskbarPort::RepairHidden() {
    if (impl_->paths.allowSystemEffects) taskbar_visibility::RepairOrphans();
}
Error WindowsTaskbarPort::ReadClassic(std::vector<taskbar::Appearance>& output) {
    if (!impl_->get) return Error::ReadAppearance;
    std::vector<taskbar_visibility::detail::Candidate> candidates;
    if (!taskbar_visibility::detail::GatherTaskbarCandidates(candidates)) return Error::Discover;
    std::vector<taskbar::Appearance> found;
    for (const auto& candidate : candidates) {
        const auto window=candidate.window;
        taskbar::Appearance original;
        if (!Identity(window, original, candidate.primary)) {
            if (candidate.primary) return Error::ReadAppearance;
            continue;
        }
        Accent accent{}; Attribute attribute{19, &accent, sizeof(accent)};
        if (!impl_->get(window, &attribute)) {
            // Win10 19045 accepts SetWindowCompositionAttribute for the
            // classic taskbar but rejects the corresponding read with
            // ERROR_INVALID_PARAMETER (87). A zero AccentPolicy is the
            // safe disabled baseline for restoration; every other error
            // remains a strict failure.
            if (GetLastError() != ERROR_INVALID_PARAMETER) return Error::ReadAppearance;
            accent = {};
        }
        original.accent = accent.state; original.flags = accent.flags;
        original.color = accent.color; original.animation = accent.animation;
        if (found.size() >= taskbar::MaxTaskbars) return Error::Discover;
        found.push_back(original);
    }
    if (found.empty()) return Error::Discover;
    impl_->guard.Prune(found);
    output = std::move(found); return Error::None;
}
Error WindowsTaskbarPort::MakeTransparent(const taskbar::Appearance& target) {
    if (!impl_->paths.allowSystemEffects) return Error::SystemEffectsDisabled;
    if (!impl_->ownership) return Error::Busy;
    if (!Current(target) || !impl_->set) return Error::ApplyAppearance;
    // ACCENT_ENABLE_TRANSPARENTGRADIENT uses the zero gradient color only with
    // flag 2; flag 0 falls back to the theme tint (same flags as TranslucentTB).
    Accent accent{2, 2, 0, 0}; Attribute attribute{19, &accent, sizeof(accent)};
    if(!impl_->set(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(target.window)), &attribute))return Error::ApplyAppearance;
    if(impl_->mode==taskbar::Mode::Classic)impl_->guard.Ensure(target,impl_->paths,impl_->cancel);
    return Error::None;
}
taskbar::RestoreResult WindowsTaskbarPort::RestoreAppearance(const taskbar::Appearance& original) {
    if (!impl_->paths.allowSystemEffects || !impl_->ownership) return taskbar::RestoreResult::Failed;
    impl_->guard.Remove(original);
    if (!Current(original)) return taskbar::RestoreResult::Gone;
    if (!impl_->set) impl_->set = Function<Composition>(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    Accent accent{original.accent, original.flags, original.color, original.animation};
    Attribute attribute{19, &accent, sizeof(accent)};
    return impl_->set && impl_->set(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(original.window)), &attribute)
        ? taskbar::RestoreResult::Restored : taskbar::RestoreResult::Failed;
}
Error WindowsTaskbarPort::StartCore() { return impl_->StartCore(); }
void WindowsTaskbarPort::ResetCoreFailure() { impl_->core->ResetFailure(); }
bool WindowsTaskbarPort::CoreAlive() const { return impl_->core->Ready(); }
taskbar::TransparencyStatus WindowsTaskbarPort::Transparency() const { return impl_->core->Transparency(); }
bool WindowsTaskbarPort::CoreReloadResolved() const { return impl_->core->ReloadResolved(); }
Error WindowsTaskbarPort::StopCore(bool recover) { return impl_->StopCore(recover); }
std::uintptr_t WindowsTaskbarPort::ExitSignal() const { return impl_->core->ExitSignal(); }
}  // namespace lume::platform::windows
