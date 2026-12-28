#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/dock/dock_animation_targets.h"
#include "platform/windows/control_center/classic_tray.h"
#include "platform/windows/lume_window_ids.h"
#include "platform/windows/organizer/organizer_drop_target.h"
#include "platform/windows/organizer/organizer_text.h"
#include "platform/windows/shell_location.h"
#include "platform/windows/windows_settings.h"
#include <shellapi.h>
#include <appmodel.h>
#include <appxpackaging.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <exdisp.h>
#include <shldisp.h>
#include <wrl/client.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <map>
#include <set>

namespace lume::platform::windows::dock_sources {
namespace {
std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) result = raw;
    CoTaskMemFree(raw);
    return result;
}
bool EndsWithLnk(const std::wstring& path) {
    return path.size() > 4 && _wcsicmp(path.c_str() + path.size() - 4, L".lnk") == 0;
}
std::wstring ImagePath(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool ok = QueryFullProcessImageNameW(process, 0, path.data(), &size) != FALSE;
    CloseHandle(process);
    if (!ok) return {};
    path.resize(size);
    return path;
}
std::wstring HostedSettings(HWND frame, DWORD hostPid) {
    if (WindowsSettingsImage().empty()) return {};
    // A minimized Settings frame retains its AppUserModelID even when Windows
    // detaches the CoreWindow and suspends the app.
    Microsoft::WRL::ComPtr<IPropertyStore> properties;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(frame, IID_PPV_ARGS(&properties)))) {
        PROPVARIANT id{};
        const bool settings = SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &id)) &&
            id.vt == VT_LPWSTR && id.pwszVal && _wcsicmp(id.pwszVal, WindowsSettingsAppId) == 0;
        PropVariantClear(&id);
        if (settings) return WindowsSettingsImage();
    }
    struct Search { DWORD host; bool found = false; } search{hostPid};
    EnumChildWindows(frame, [](HWND child, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        DWORD pid = 0;
        GetWindowThreadProcessId(child, &pid);
        if (!pid || pid == result.host || _wcsicmp(ImagePath(pid).c_str(), WindowsSettingsImage().c_str()) != 0) return TRUE;
        result.found = true;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found ? WindowsSettingsImage() : std::wstring{};
}
std::wstring Description(const std::wstring& path) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size) return {};
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    struct Translation { WORD language, codePage; }* translations = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &bytes) ||
        bytes < sizeof(Translation)) return {};
    for (const auto* field : {L"FileDescription", L"ProductName"}) {
        wchar_t query[96]{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%s", translations[0].language, translations[0].codePage, field);
        wchar_t* value = nullptr;
        UINT length = 0;
        if (VerQueryValueW(data.data(), query, reinterpret_cast<void**>(&value), &length) && value && length > 1)
            return std::wstring(value, wcsnlen(value, length));
    }
    return {};
}
bool TaskbarWindow(HWND window) {
    if (!IsWindowVisible(window)) return false;
    const auto extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (GetWindow(window, GW_OWNER) && !(extended & WS_EX_APPWINDOW)) return false;
    if ((extended & WS_EX_TOOLWINDOW) && !(extended & WS_EX_APPWINDOW)) return false;
    if ((extended & WS_EX_NOACTIVATE) && !(extended & WS_EX_APPWINDOW)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) {
        // Keep the same Dock item while its real window is hidden behind
        // the Genie surface. Shell cloaks (e.g. another desktop) still win.
        if (cloaked != DWM_CLOAKED_APP || !GetPropW(window,window_ids::AnimationOwnerProperty)) return false;
    }
    if (!GetWindowTextLengthW(window)) return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    for (const auto* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"})
        if (!wcscmp(name, shell)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid && pid != GetCurrentProcessId();
}
using Microsoft::WRL::ComPtr;
struct Window { HWND handle; std::string key, target, name; bool explorer; };

void ResolveExplorerLocations(std::vector<Window>& windows) {
    std::map<HWND, Window*> explorer;
    for (auto& window : windows)
        if (window.explorer) explorer.emplace(window.handle, &window);
    if (explorer.empty()) return;
    ComPtr<IShellWindows> shell;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER,
                               IID_PPV_ARGS(&shell)))) return;
    long count = 0;
    if (FAILED(shell->get_Count(&count))) return;
    std::map<HWND, std::pair<const wchar_t*, std::string>> locations;
    for (long index = 0; index < count; ++index) {
        VARIANT item{};
        item.vt = VT_I4;
        item.lVal = index;
        ComPtr<IDispatch> entry;
        ComPtr<IWebBrowserApp> browser;
        SHANDLE_PTR handle = 0;
        if (shell->Item(item, &entry) != S_OK || !entry || FAILED(entry.As(&browser)) ||
            FAILED(browser->get_HWND(&handle))) continue;
        const HWND frame = GetAncestor(reinterpret_cast<HWND>(handle), GA_ROOT);
        const auto found = explorer.find(frame);
        if (found == explorer.end()) continue;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> shellBrowser;
        HWND tab = nullptr;
        if (SUCCEEDED(entry.As(&services)) &&
            SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&shellBrowser))) &&
            SUCCEEDED(shellBrowser->GetWindow(&tab)) && tab && !IsWindowVisible(tab)) continue;
        auto [candidate, unique] = locations.try_emplace(frame);
        if (!unique) {
            candidate->second = {};
            continue;
        }
        ComPtr<IDispatch> document;
        ComPtr<IShellFolderViewDual> view;
        ComPtr<Folder> folder;
        ComPtr<Folder2> folderDetails;
        ComPtr<FolderItem> location;
        if (FAILED(browser->get_Document(&document)) || !document || FAILED(document.As(&view)) ||
            FAILED(view->get_Folder(&folder)) || !folder || FAILED(folder.As(&folderDetails)) ||
            FAILED(folderDetails->get_Self(&location)) || !location) continue;
        BSTR path = nullptr;
        location->get_Path(&path);
        const auto* system = path ? DockShellLocation(path) : nullptr;
        SysFreeString(path);
        if (!system) continue;
        BSTR name = nullptr;
        location->get_Name(&name);
        candidate->second = {system, name ? OrganizerUtf8(name) : std::string{}};
        SysFreeString(name);
    }
    for (auto& [frame, location] : locations) {
        if (!location.first || location.second.empty()) continue;
        auto& window = *explorer.at(frame);
        window.target = OrganizerUtf8(location.first);
        window.key = PathKey(window.target);
        window.name = std::move(location.second);
    }
}

std::vector<Window> Windows() {
    std::vector<Window> windows;
    std::map<DWORD, std::wstring> images;
    std::pair<std::vector<Window>*, std::map<DWORD, std::wstring>*> context{&windows, &images};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& state = *reinterpret_cast<std::pair<std::vector<Window>*, std::map<DWORD, std::wstring>*>*>(data);
        if (!TaskbarWindow(window)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        auto found = state.second->find(pid);
        if (found == state.second->end()) found = state.second->emplace(pid, ImagePath(pid)).first;
        const auto& process = found->second;
        const bool hosted = _wcsicmp(std::filesystem::path(process).filename().c_str(), L"ApplicationFrameHost.exe") == 0;
        const auto image = hosted ? HostedSettings(window, pid) : process;
        if (image.empty()) return TRUE;
        const auto normalized = organizer::NormalizeLocalPath(OrganizerUtf8(image));
        if (!normalized) return TRUE;
        const bool explorer = _wcsicmp(std::filesystem::path(image).filename().c_str(), L"explorer.exe") == 0;
        wchar_t name[64]{};
        if (explorer) GetClassNameW(window, name, ARRAYSIZE(name));
        state.first->push_back({window, PathKey(*normalized), *normalized, {},
                                explorer && (wcscmp(name, L"CabinetWClass") == 0 || wcscmp(name, L"ExploreWClass") == 0)});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&context));
    ResolveExplorerLocations(windows);
    return windows;
}
}  // namespace

std::string PathKey(std::string_view path) { return OrganizerPathKey(path); }
std::string SearchKey(std::string_view text) { return OrganizerSearchKey(text); }
bool IsWindowsSettings(const std::string& path) {
    return !WindowsSettingsImage().empty() && _wcsicmp(OrganizerWide(path).c_str(), WindowsSettingsImage().c_str()) == 0;
}

std::vector<std::string> DesktopPaths() {
    std::vector<std::string> paths;
    for (const auto& folder : {KnownFolder(FOLDERID_Desktop), KnownFolder(FOLDERID_PublicDesktop)}) {
        if (folder.empty()) continue;
        std::error_code error;
        for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error)) {
            const auto path = it->path().wstring();
            const DWORD attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                continue;
            if (const auto normalized = organizer::NormalizeLocalPath(OrganizerUtf8(path))) paths.push_back(*normalized);
        }
    }
    return paths;
}

std::string ShortcutTarget(const std::string& path) {
    const auto wide = OrganizerWide(path);
    if (!EndsWithLnk(wide)) return path;
    IShellLinkW* link = nullptr;
    std::string result = path;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        IPersistFile* file = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
            wchar_t target[MAX_PATH * 4]{};
            const bool loaded = SUCCEEDED(file->Load(wide.c_str(), STGM_READ));
            if (loaded && SUCCEEDED(link->GetPath(target, ARRAYSIZE(target), nullptr, 0)) && target[0]) {
                if (const auto normalized = organizer::NormalizeLocalPath(OrganizerUtf8(target))) result = *normalized;
            } else if (loaded) {
                PIDLIST_ABSOLUTE id = nullptr;
                if (SUCCEEDED(link->GetIDList(&id)) && id) {
                    PWSTR parsing = nullptr;
                    if (SUCCEEDED(SHGetNameFromIDList(id, SIGDN_DESKTOPABSOLUTEPARSING, &parsing)) && parsing)
                        if (const auto* location = DockShellLocation(parsing)) result = OrganizerUtf8(location);
                    CoTaskMemFree(parsing);
                }
                CoTaskMemFree(id);
            }
            file->Release();
        }
        link->Release();
    }
    return result;
}

std::vector<dock::RunningApp> RunningApps() {
    // Windows() is top-down Z-order and changes whenever a window is
    // activated. Assign each executable a stable first-seen sequence instead,
    // so the Dock does not reshuffle running icons on every foreground change.
    static std::map<std::string, std::uint64_t> firstSeen;
    static std::uint64_t nextSequence = 1;
    std::vector<std::pair<std::uint64_t, dock::RunningApp>> ordered;
    std::map<std::string, std::size_t> seen;
    const auto windows = Windows();
    for (const auto& window : windows) {
        const auto [entry, first] = seen.emplace(window.key, ordered.size());
        if (!first) {
            ordered[entry->second].second.windows.push_back(reinterpret_cast<std::uint64_t>(window.handle));
            continue;
        }
        auto sequence = firstSeen.find(window.key);
        if (sequence == firstSeen.end()) {
            if (firstSeen.size() > 512) {
                firstSeen.clear();
                nextSequence = 1;
            }
            sequence = firstSeen.emplace(window.key, nextSequence++).first;
        }
        const auto frontWindow = reinterpret_cast<std::uint64_t>(window.handle);
        if (!window.name.empty()) {
            ordered.push_back({sequence->second, {window.target, window.name, false, frontWindow, {frontWindow}}});
            continue;
        }
        // Version resources are file reads; the Dock refreshes every few seconds.
        static std::map<std::string, std::wstring> descriptions;
        auto cached = descriptions.find(window.target);
        if (cached == descriptions.end()) {
            if (descriptions.size() > 512) descriptions.clear();
            cached = descriptions.emplace(window.target, Description(OrganizerWide(window.target))).first;
        }
        const auto& name = cached->second;
        dock::RunningApp app{window.target, name.empty() ? dock::EntryName(window.target) : OrganizerUtf8(name), false, frontWindow, {frontWindow}};
        ordered.push_back({sequence->second, std::move(app)});
    }
    std::stable_sort(ordered.begin(), ordered.end(),
        [](const auto& left, const auto& right) { return left.first < right.first; });
    std::vector<dock::RunningApp> apps;
    apps.reserve(ordered.size());
    for (auto& entry : ordered) apps.push_back(std::move(entry.second));
    return apps;
}

std::vector<dock::ProgramWindow> ProgramWindowsFor(const std::string& executable) {
    const auto key = PathKey(executable);
    // Each window keeps the place it first appeared in while it exists, so
    // thumbnails do not reshuffle when windows are activated.
    static std::map<HWND, std::uint64_t> since;
    static std::uint64_t nextSequence = 1;
    std::vector<std::pair<std::uint64_t, dock::ProgramWindow>> ordered;
    std::map<HWND, std::uint64_t> still;
    for (const auto& window : Windows()) {
        const auto found = since.find(window.handle);
        const auto sequence = found != since.end() ? found->second : nextSequence++;
        still[window.handle] = sequence;
        if ((!executable.empty() && window.key != key) || ordered.size() >= 48) continue;
        wchar_t title[256]{};
        GetWindowTextW(window.handle, title, 256);
        ordered.push_back({sequence, {window.target, OrganizerUtf8(title), reinterpret_cast<std::uint64_t>(window.handle),
                                      IsIconic(window.handle) != FALSE}});
    }
    since = std::move(still);
    std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<dock::ProgramWindow> result;
    for (auto& entry : ordered) result.push_back(std::move(entry.second));
    return result;
}
std::vector<dock::ProgramWindow> ProgramWindows() { return ProgramWindowsFor({}); }

namespace {
bool BringForward(HWND window, bool animateActivation = false);
bool IsWeixinExecutable(const std::string& executable);
bool TencentMessenger(const std::string& executable);
struct PendingRestore {
    UINT_PTR timer=0;
    HWND root=nullptr,target=nullptr;
    DWORD rootThread=0,rootPid=0,targetThread=0,targetPid=0;
};
thread_local PendingRestore pendingRestore;
void CancelRestoreCheck() {
    if(pendingRestore.timer)KillTimer(nullptr,pendingRestore.timer);
    pendingRestore={};
}
bool SameWindow(HWND window,DWORD expectedThread,DWORD expectedPid) {
    DWORD pid=0;
    return expectedThread&&GetWindowThreadProcessId(window,&pid)==expectedThread&&pid==expectedPid;
}
void CALLBACK VerifyRestore(HWND,UINT,UINT_PTR timer,DWORD) {
    if(timer!=pendingRestore.timer)return;
    const auto request=pendingRestore;
    CancelRestoreCheck(); // one shot only
    const auto foreground=GetForegroundWindow();
    if(!OwnsForegroundWindow(request.root,foreground)||
       !SameWindow(request.root,request.rootThread,request.rootPid)||
       !SameWindow(request.target,request.targetThread,request.targetPid))return;
    // Already in this foreground family, but Windows left it minimized.
    // Retry once without activating; a later foreground change must not be stolen.
    for(const HWND window:{request.root,request.target}){
        if(!OwnsForegroundWindow(request.root,GetForegroundWindow()))break;
        if(IsWindowVisible(window)&&IsIconic(window)&&!IsHungAppWindow(window))
            ShowWindowAsync(window,SW_SHOWNOACTIVATE);
        if(request.root==request.target)break;
    }
}
}
bool MinimizeFromDock(HWND window, bool animate) {
    CancelRestoreCheck(); // honor a newer intentional click
    // A foreign-thread ShowWindow can minimize without a transition on the window's GUI thread.
    // A denied or queued request is not confirmation of the resulting state.
    if (!(animate && PostMessageW(window,WM_SYSCOMMAND,SC_MINIMIZE,0)))
        ShowWindowAsync(window,SW_MINIMIZE);
    return IsIconic(window)!=FALSE;
}
void CancelPendingWindowRestore() { CancelRestoreCheck(); }
bool FocusWindow(std::uint64_t handle) {
    CancelRestoreCheck();
    const auto window = reinterpret_cast<HWND>(handle);
    return IsWindow(window) && BringForward(window);
}

bool OwnsForegroundWindow(HWND window, HWND foreground) {
    if (!window || !foreground) return false;
    for (HWND owner=GetAncestor(foreground,GA_ROOT);owner;owner=GetWindow(owner,GW_OWNER))
        if (owner==window) return true;
    return false;
}
bool ActivateWindow(std::uint64_t handle, bool animateActivation) {
    const auto window = reinterpret_cast<HWND>(handle);
    if (!IsWindow(window)) return false;
    if (!IsIconic(window) && OwnsForegroundWindow(window,GetForegroundWindow())) return MinimizeFromDock(window, animateActivation);
    return BringForward(window, animateActivation);
}

namespace {
// Bring the existing window forward without waiting on the foreign UI
// thread. Foreground ownership and leaving the minimized state are distinct.
bool BringForward(HWND window, bool animateActivation) {
    CancelRestoreCheck();
    if (!IsWindow(window)||!IsWindowVisible(window)||IsHungAppWindow(window))return false;
    HWND target=GetLastActivePopup(window);
    if (!target||!IsWindowVisible(target)||!IsWindowEnabled(target))target=window;
    const bool restoring=IsIconic(window)||IsIconic(target);
    if (animateActivation&&(restoring||GetForegroundWindow()!=target))
        PostMessageW(window,dock_animation::ActivatedMessage(),0,0);
    const auto restore=[](HWND hwnd) {
        if (!IsIconic(hwnd))return;
        // Submit only one restore: a queued second SW_RESTORE could
        // normalize a window that the first request restored maximized.
        if (!ShowWindowAsync(hwnd,SW_RESTORE))
            PostMessageW(hwnd,WM_SYSCOMMAND,SC_RESTORE,0);
    };
    restore(window);
    if (target!=window)restore(target);
    const bool activated=SetForegroundWindow(target)!=FALSE;
    if (!activated&&!OwnsForegroundWindow(window,GetForegroundWindow())) {
        FLASHWINFO attention{sizeof(attention),target,FLASHW_TRAY,2,0};
        FlashWindowEx(&attention);
    }
    const bool restored=IsWindowVisible(target)&&!IsIconic(target)&&!IsIconic(window);
    if (restoring&&!restored) {
        pendingRestore.root=window;
        pendingRestore.target=target;
        pendingRestore.rootThread=GetWindowThreadProcessId(window,&pendingRestore.rootPid);
        pendingRestore.targetThread=GetWindowThreadProcessId(target,&pendingRestore.targetPid);
        pendingRestore.timer=SetTimer(nullptr,0,65,VerifyRestore);
        if (!pendingRestore.timer)pendingRestore={};
    }
    return restored;
}
}  // namespace

namespace {
std::optional<bool> ActivateKnownProgram(const std::string& executable, bool animateActivation) {
    const auto key = PathKey(executable);
    std::vector<HWND> mine;
    for (const auto& window : Windows())
        if (window.key == key) mine.push_back(window.handle);
    if (mine.empty()) return std::nullopt;
    const HWND foreground = GetForegroundWindow();
    const auto current = std::find_if(mine.begin(),mine.end(),[foreground](HWND candidate){
        return OwnsForegroundWindow(candidate,foreground);
    });
    HWND target = mine.front();
    if (current != mine.end()) {
        if (mine.size() == 1 && !IsIconic(*current)) return MinimizeFromDock(*current, animateActivation);
        // EnumWindows is top-down: the next window is the one behind the current.
        target = std::next(current) == mine.end() ? mine.front() : *std::next(current);
    }
    return BringForward(target, animateActivation);
}
}
bool ActivateProgram(const std::string& executable, bool animateActivation) {
    if(TencentMessenger(executable))return ActivatePinnedProgram(executable,executable,animateActivation);
    return ActivateKnownProgram(executable,animateActivation).value_or(false);
}

namespace {
bool VersionDirectory(std::string_view name) {
    if (name.substr(0, 4) == "app-") name.remove_prefix(4);
    if (name.empty() || name.front() == '.' || name.back() == '.') return false;
    return name.find('.') != std::string_view::npos &&
           name.find_first_not_of("0123456789.") == std::string_view::npos &&
           name.find("..") == std::string_view::npos;
}
bool SameInstalledImage(const std::string& left, const std::string& right) {
    if (left.empty() || right.empty()) return false;
    if (PathKey(left) == PathKey(right)) return true;
    const auto a = std::filesystem::u8path(left), b = std::filesystem::u8path(right);
    if (PathKey(a.filename().u8string()) != PathKey(b.filename().u8string())) return false;
    const auto root = [](const std::filesystem::path& image) {
        const auto parent = image.parent_path();
        return VersionDirectory(PathKey(parent.filename().u8string())) ? parent.parent_path() : parent;
    };
    const auto x = root(a), y = root(b);
    return x != x.root_path() && y != y.root_path() && PathKey(x.u8string()) == PathKey(y.u8string()) &&
           (x != a.parent_path() || y != b.parent_path());
}
std::wstring AppId(IPropertyStore* properties) {
    if (!properties) return {};
    PROPVARIANT value{};
    std::wstring result;
    if (SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR && value.pwszVal)
        result = value.pwszVal;
    PropVariantClear(&value);
    return result;
}
struct ShortcutIdentity { std::wstring app; bool arguments = false; };
ShortcutIdentity IdentifyShortcut(const std::string& path) {
    const auto wide = OrganizerWide(path);
    if (!EndsWithLnk(wide)) return {};
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(wide.c_str(), STGM_READ))) return {{}, true};
    ComPtr<IPropertyStore> properties;
    link.As(&properties);
    wchar_t arguments[2]{};
    const bool hasArgs = FAILED(link->GetArguments(arguments, ARRAYSIZE(arguments))) || arguments[0];
    return {AppId(properties.Get()), hasArgs};
}
bool IsWeixinExecutable(const std::string& image) {
    const auto path = std::filesystem::u8path(PathKey(image));
    const auto name = path.filename().u8string();
    if (name != "weixin.exe" && name != "wechat.exe") return false;
    return std::any_of(path.begin(), path.end(), [](const auto& component) { return component.u8string() == "tencent"; });
}
bool TencentMessenger(const std::string& image) {
    const auto name=std::filesystem::u8path(PathKey(image)).filename().u8string();
    return name=="qq.exe"||name=="qqnt.exe"||IsWeixinExecutable(image);
}
bool MessengerMain(HWND window, std::wstring_view name) {
    for (const auto* known : {L"WeChatMainWndForPC", L"WeChatMainWnd", L"WeixinMainWndForPC", L"WeixinMainWnd"})
        if (name == known) return true;
    // Current Tencent Weixin builds use the same Qt class for sign-in and
    // the actual chat frame. The verified chat-sized primary frame wins even
    // while hidden in the tray, ahead of a newly opened sign-in dialog.
    constexpr std::wstring_view suffix = L"QWindowIcon";
    if (name.substr(0, 2) != L"Qt" || name.size() <= suffix.size() ||
        name.substr(name.size() - suffix.size()) != suffix) return false;
    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) return false;
    const auto dpi = static_cast<int>(GetDpiForWindow(window));
    const int scale = dpi > 0 ? dpi : 96;
    return bounds.right - bounds.left >= MulDiv(540, scale, 96) &&
           bounds.bottom - bounds.top >= MulDiv(420, scale, 96);
}
std::optional<bool> MessengerRunning(const std::string& executable,bool exactImage) {
    DWORD ownSession = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &ownSession)) return {};
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return {};
    const auto name=std::filesystem::u8path(PathKey(executable)).filename().u8string();
    const bool qq=name=="qq.exe"||name=="qqnt.exe";
    bool running = false, uncertain=false;
    const auto exactTarget=exactImage?PathKey(executable):std::string{};
    PROCESSENTRY32W entry{sizeof(entry)};
    const BOOL first=Process32FirstW(snapshot,&entry);
    for (BOOL ok = first; ok; ok = Process32NextW(snapshot, &entry)) {
        if (qq ? (_wcsicmp(entry.szExeFile,L"QQ.exe")&&_wcsicmp(entry.szExeFile,L"QQNT.exe")) :
            (_wcsicmp(entry.szExeFile, L"Weixin.exe") && _wcsicmp(entry.szExeFile, L"WeChat.exe"))) continue;
        DWORD session = 0;
        if (!ProcessIdToSessionId(entry.th32ProcessID,&session) || session!=ownSession) continue;
        const auto image=OrganizerUtf8(ImagePath(entry.th32ProcessID));
        if (exactImage && image.empty()) uncertain=true;
        if (exactImage ? (!image.empty()&&PathKey(image)==exactTarget) : SameInstalledImage(image,executable)) {
            running=true;break;
        }
    }
    const auto last=GetLastError();
    CloseHandle(snapshot);
    if (running) return true;
    if (!first || last!=ERROR_NO_MORE_FILES || uncertain) return {};
    return false;
}
bool MessengerInTray(const std::string& executable,bool exactImage=false,HWND verifiedFrame=nullptr) {
    // Keep the verified identity stable even if a chat frame closes during
    // Explorer's accessibility queries.
    DWORD expectedPid=0;
    if(verifiedFrame)GetWindowThreadProcessId(verifiedFrame,&expectedPid);
    if (!verifiedFrame&&!MessengerRunning(executable,exactImage).value_or(false)) return false;
    const auto name=std::filesystem::u8path(PathKey(executable)).filename().u8string();
    const bool qq=name=="qq.exe"||name=="qqnt.exe";
    using namespace lume::platform::windows::control_center::classic;
    const auto icons=Read(qq&&exactImage);
    const auto expectedOwner=[&](DWORD owner){
        if(expectedPid&&owner!=expectedPid)return false;
        if(verifiedFrame&&!expectedPid&&!(qq&&exactImage))return false;
        const auto image=OrganizerUtf8(ImagePath(owner));
        if (!exactImage) return SameInstalledImage(image,executable);
        DWORD ownSession=0,ownerSession=0;
        return !image.empty()&&PathKey(image)==PathKey(executable)&&
            ProcessIdToSessionId(GetCurrentProcessId(),&ownSession)&&
            ProcessIdToSessionId(owner,&ownerSession)&&ownerSession==ownSession;
    };
    if(qq&&exactImage){
        // Closing QQ can remove the chat frame and hide its tray coordinates.
        // Verify each candidate instead of rejecting stale or duplicate labels;
        // only one distinct Electron notification endpoint may receive a click.
        std::vector<TrayEndpoint> verified;
        for(const auto& item:icons)if(MessengerIcon(item.label)==2){
            auto endpoint=ResolveEndpoint(item,verifiedFrame,expectedOwner);
            if(!endpoint&&verifiedFrame)endpoint=ResolveEndpoint(item,nullptr,expectedOwner);
            if(endpoint&&expectedOwner(endpoint->pid)&&ExactQqTrayWindow(endpoint->owner,expectedOwner))
                verified.push_back(*endpoint);
        }
        const auto endpoint=UniqueVerifiedMessengerEndpoint(verified);
        if(!endpoint||!expectedOwner(endpoint->pid)||!ExactQqTrayWindow(endpoint->owner,expectedOwner))return false;
        AllowSetForegroundWindow(endpoint->pid);
        return MessengerActivationEvents(2,[&](UINT event){return DeliverCallback(*endpoint,event);});
    }
    const Item* match=nullptr;
    for(const auto& item:icons)if(MessengerIcon(item.label)==(qq?2:1)){
        if(match)return false;
        match=&item;
    }
    if(!match)return false;
    if(exactImage&&verifiedFrame){
        // Read() just established one matching label; ResolveEndpoint
        // independently revalidates the actual button/owner. Avoid another
        // full tray accessibility scan before waking the same app.
        auto endpoint=ResolveEndpoint(*match,verifiedFrame);
        if(!endpoint)endpoint=ResolveEndpoint(*match);
        if(!endpoint||!expectedOwner(endpoint->pid))return false;
        AllowSetForegroundWindow(endpoint->pid);
        return MessengerActivationEvents(1,[&](UINT event){return DeliverCallback(*endpoint,event);});
    }
    return ActivateVerifiedMessenger(*match,expectedOwner);
}
}
namespace {
bool SameWide(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && !a.empty() &&
        CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
struct PackageImage {
    std::filesystem::path root, relative;
    std::wstring family;
};
std::optional<PackageImage> PackageImageFromPath(const std::string& executable) {
    if (executable.empty()) return std::nullopt;
    const auto image = std::filesystem::u8path(executable).lexically_normal();
    if (!image.is_absolute() || !SameWide(image.extension().wstring(), L".exe")) return std::nullopt;
    for (auto path = image.parent_path(); !path.empty() && path != path.root_path(); path = path.parent_path()) {
        if (!SameWide(path.parent_path().filename().wstring(), L"WindowsApps")) continue;
        UINT32 length = 0;
        const auto fullName = path.filename().wstring();
        if (PackageFamilyNameFromFullName(fullName.c_str(), &length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !length) return std::nullopt;
        std::wstring family(length, L'\0');
        if (PackageFamilyNameFromFullName(fullName.c_str(), &length, family.data()) != ERROR_SUCCESS) return std::nullopt;
        family.resize(length - 1);
        auto relative = image.lexically_relative(path);
        if (relative.empty() || relative.is_absolute() || *relative.begin() == L"..") return std::nullopt;
        return PackageImage{path, relative, std::move(family)};
    }
    return std::nullopt;
}
std::vector<std::wstring> RegisteredPackages(const std::wstring& family) {
    UINT32 count = 0, size = 0;
    if (GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &size, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
        !count || !size || count > 128 || size > 65536) return {};
    std::vector<PWSTR> names(count);
    std::vector<wchar_t> buffer(size);
    if (GetPackagesByPackageFamily(family.c_str(), &count, names.data(), &size, buffer.data()) != ERROR_SUCCESS) return {};
    std::vector<std::wstring> result;
    for (UINT32 i = 0; i < count; ++i) if (names[i]) result.emplace_back(names[i]);
    return result;
}
std::filesystem::path RegisteredPackageRoot(const std::wstring& name) {
    UINT32 size = 0;
    if (GetPackagePathByFullName(name.c_str(), &size, nullptr) != ERROR_INSUFFICIENT_BUFFER || !size) return {};
    std::wstring path(size, L'\0');
    if (GetPackagePathByFullName(name.c_str(), &size, path.data()) != ERROR_SUCCESS) return {};
    path.resize(size - 1);
    return std::filesystem::path(path).lexically_normal();
}
std::wstring PackagedDisplayName(const std::wstring& appId) {
    // A registered AppsFolder entry distinguishes launchable applications from
    // manifest-only native hosts and resolves localized ms-resource labels.
    ComPtr<IShellItem> item;
    const auto parsing = L"shell:AppsFolder\\" + appId;
    if (FAILED(SHCreateItemFromParsingName(parsing.c_str(), nullptr, IID_PPV_ARGS(&item)))) return {};
    PWSTR raw = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &raw)) && raw) result = raw;
    CoTaskMemFree(raw);
    return result;
}
struct PackagedCandidate { std::wstring id, label; };
std::wstring ChoosePackagedCandidate(const std::vector<PackagedCandidate>& candidates, const std::wstring& filename) {
    if (candidates.size() == 1) return candidates.front().id;
    std::wstring matching;
    for (const auto& candidate : candidates) {
        if (!SameWide(candidate.label, filename)) continue;
        if (!matching.empty() && !SameWide(matching, candidate.id)) return {};
        matching = candidate.id;
    }
    return matching;
}
}
PackagedTarget ResolvePackagedTarget(const std::string& executable) {
    const auto image = PackageImageFromPath(executable);
    if (!image) return {};
    PackagedTarget result{true, {}};
    const auto registered = RegisteredPackages(image->family);
    if (registered.empty()) return result;
    ComPtr<IAppxFactory> factory;
    if (FAILED(CoCreateInstance(__uuidof(AppxFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return result;
    std::vector<PackagedCandidate> candidates;
    for (const auto& package : registered) {
        const auto root = RegisteredPackageRoot(package);
        // Only resolve the registered family on the same package-volume root.
        // An old version's folder may no longer exist after a Store update.
        if (root.empty() || !SameWide(root.parent_path().wstring(), image->root.parent_path().wstring())) continue;
        ComPtr<IStream> stream;
        ComPtr<IAppxManifestReader> manifest;
        ComPtr<IAppxManifestApplicationsEnumerator> apps;
        if (FAILED(SHCreateStreamOnFileEx((root / L"AppxManifest.xml").c_str(), STGM_READ | STGM_SHARE_DENY_NONE,
                                          0, FALSE, nullptr, &stream)) ||
            FAILED(factory->CreateManifestReader(stream.Get(), &manifest)) ||
            FAILED(manifest->GetApplications(&apps))) continue;
        BOOL hasCurrent = FALSE;
        if (FAILED(apps->GetHasCurrent(&hasCurrent))) continue;
        while (hasCurrent) {
            ComPtr<IAppxManifestApplication> app;
            PWSTR rawExe = nullptr, rawId = nullptr;
            if (SUCCEEDED(apps->GetCurrent(&app)) &&
                SUCCEEDED(app->GetStringValue(L"Executable", &rawExe)) && rawExe &&
                SUCCEEDED(app->GetAppUserModelId(&rawId)) && rawId) {
                const auto relative = std::filesystem::path(rawExe).lexically_normal();
                // Windows manifest paths can use either slash; native paths use backslashes.
                const auto normalize = [](std::filesystem::path p) { return p.make_preferred().wstring(); };
                if (SameWide(normalize(relative), normalize(image->relative))) {
                    std::wstring id(rawId);
                    const auto bang = id.find(L'!');
                    if (bang != std::wstring::npos && SameWide(id.substr(0, bang), image->family)) {
                        auto label = PackagedDisplayName(id);
                        if (!label.empty() && std::none_of(candidates.begin(), candidates.end(), [&](const auto& c) { return SameWide(c.id, id); }))
                            candidates.push_back({std::move(id), std::move(label)});
                    }
                }
            }
            CoTaskMemFree(rawExe);
            CoTaskMemFree(rawId);
            if (FAILED(apps->MoveNext(&hasCurrent))) break;
        }
    }
    result.applicationId = ChoosePackagedCandidate(candidates, image->relative.stem().wstring());
    return result;
}
bool ActivatePackagedTarget(const std::wstring& applicationId) {
    if (applicationId.empty()) return false;
    ComPtr<IApplicationActivationManager> activation;
    if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&activation)))) return false;
    CoAllowSetForegroundWindow(activation.Get(), nullptr);
    DWORD processId = 0;
    return SUCCEEDED(activation->ActivateApplication(applicationId.c_str(), nullptr, AO_NONE, &processId));
}

std::string PinnedLaunchTarget(const std::string& executable) {
    const auto path = std::filesystem::u8path(executable);
    const auto key = PathKey(executable);
    constexpr std::string_view helper = "\\steam\\bin\\cef\\cef.win64\\steamwebhelper.exe";
    constexpr std::string_view helper32 = "\\steam\\bin\\cef\\cef.win32\\steamwebhelper.exe";
    const auto endsWith = [&](std::string_view value) {
        return key.size() > value.size() && key.compare(key.size() - value.size(), value.size(), value) == 0;
    };
    if (!endsWith(helper) && !endsWith(helper32)) return executable;
    const auto main = path.parent_path().parent_path().parent_path().parent_path() / L"steam.exe";
    const DWORD flags = GetFileAttributesW(main.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_DIRECTORY) ? main.u8string() : executable;
}
bool IsWeixinChatFrame(std::wstring_view name,std::wstring_view caption,RECT bounds,unsigned dpi) {
    for(const auto* known:{L"WeChatMainWndForPC",L"WeChatMainWnd",L"WeixinMainWndForPC",L"WeixinMainWnd"})
        if(name==known)return true;
    constexpr std::wstring_view suffix=L"QWindowIcon";
    if(name.substr(0,2)!=L"Qt"||name.size()<=suffix.size()||
       name.substr(name.size()-suffix.size())!=suffix||
       (caption!=L"\u5fae\u4fe1"&&caption!=L"Weixin"&&caption!=L"WeChat"))return false;
    const auto scale=dpi?static_cast<int>(dpi):96;
    return bounds.right-bounds.left>=MulDiv(540,scale,96)&&bounds.bottom-bounds.top>=MulDiv(420,scale,96);
}
bool IsQQChatFrame(std::wstring_view name,std::wstring_view caption,RECT bounds,unsigned dpi) {
    if(name!=L"Chrome_WidgetWin_1"||(caption!=L"QQ"&&caption!=L"腾讯QQ"))return false;
    const auto scale=dpi?static_cast<int>(dpi):96;
    return bounds.right-bounds.left>=MulDiv(600,scale,96)&&bounds.bottom-bounds.top>=MulDiv(480,scale,96);
}
bool ActivatePinnedProgram(const std::string& pinned, const std::string& executable, bool animateActivation) {
    const bool messenger = TencentMessenger(executable);
    const auto identity = messenger?ShortcutIdentity{}:IdentifyShortcut(pinned);
    const auto imageKey=PathKey(executable);
    const auto imageLeaf=std::filesystem::u8path(imageKey).filename().u8string();
    const bool weixin=messenger&&(imageLeaf=="weixin.exe"||imageLeaf=="wechat.exe");
    const bool qq=messenger&&!weixin;
    if (!identity.arguments && !messenger) {
        // One scan, not two. A known window is still handled even if
        // foreground activation is refused; never start a second copy.
        if(ActivateKnownProgram(executable,animateActivation).has_value())return true;
    }
    if (identity.arguments && identity.app.empty() && !messenger) return false; // Do not pick another explicit profile.
    struct State {
        const std::string& target;
        const std::wstring& app;
        bool explicitProfile, messenger, weixin, qq;
        const std::string& imageKey;
        DWORD ownSession=0;
        std::map<DWORD, std::string> images;
        HWND chat=nullptr;
        DWORD chatPid=0;
        unsigned chats=0,visibleChats=0;
        long long chatArea=0;
        HWND best = nullptr;
        int score = 0;
        unsigned candidates = 0;
    } state{executable, identity.app, identity.arguments && !messenger, messenger, weixin, qq, imageKey};
    if(messenger&&!ProcessIdToSessionId(GetCurrentProcessId(),&state.ownSession))return true;
    EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
        auto& state = *reinterpret_cast<State*>(param);
        const auto ext = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((ext & (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW)) || GetWindow(hwnd, GW_OWNER) || !IsWindowEnabled(hwnd)) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (!pid || pid == GetCurrentProcessId()) return TRUE;
        auto found = state.images.find(pid);
        if (found == state.images.end()) found = state.images.emplace(pid, OrganizerUtf8(ImagePath(pid))).first;
        // Steam's actual desktop frame may belong to its own CEF web helper.
        // PinnedLaunchTarget maps only the verified Steam install's known path.
        const auto& image = found->second;
        if(state.messenger){
            DWORD session=0;
            if(image.empty()||PathKey(image)!=state.imageKey||!ProcessIdToSessionId(pid,&session)||
               session!=state.ownSession)return TRUE;
        }
        const bool sameImage = !state.explicitProfile && (SameInstalledImage(image, state.target) ||
            (!image.empty() && PathKey(std::filesystem::u8path(state.target).filename().u8string()) == "steam.exe" &&
             PathKey(PinnedLaunchTarget(image)) == PathKey(state.target)));
        bool sameApp = false;
        if (!state.app.empty()) {
            ComPtr<IPropertyStore> properties;
            if (SUCCEEDED(SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&properties))))
                sameApp = AppId(properties.Get()) == state.app;
        }
        if (!sameImage && !sameApp) return TRUE;
        DWORD cloak = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloak, sizeof(cloak))) && cloak) return TRUE;
        wchar_t name[96]{};
        GetClassNameW(hwnd, name, ARRAYSIZE(name));
        if (state.messenger && sameImage && std::wcsstr(name, L"TrayIconMessageWindow")) return TRUE;
        const bool visible = IsWindowVisible(hwnd) != FALSE;
        if(state.messenger){
            wchar_t caption[32]{};
            GetWindowTextW(hwnd,caption,ARRAYSIZE(caption));
            RECT bounds{};
            WINDOWPLACEMENT placement{sizeof(placement)};
            if(IsIconic(hwnd)&&GetWindowPlacement(hwnd,&placement))bounds=placement.rcNormalPosition;
            else GetWindowRect(hwnd,&bounds);
            const bool primary=state.weixin?IsWeixinChatFrame(name,caption,bounds,GetDpiForWindow(hwnd)):
                IsQQChatFrame(name,caption,bounds,GetDpiForWindow(hwnd));
            if(primary){
                ++state.chats;
                if(visible)++state.visibleChats;
                const long long area=static_cast<long long>(bounds.right-bounds.left)*(bounds.bottom-bounds.top);
                // QQ has several hidden, chat-sized Electron helper frames
                // with identical captions. The visible primary wins; within
                // one visibility state prefer the larger real chat window.
                const bool current=OwnsForegroundWindow(hwnd,GetForegroundWindow());
                const bool oldCurrent=state.chat&&OwnsForegroundWindow(state.chat,GetForegroundWindow());
                if(!state.chat||current||(!oldCurrent&&((visible&&!IsWindowVisible(state.chat))||
                   (state.qq&&visible==(IsWindowVisible(state.chat)!=FALSE)&&area>state.chatArea)))){
                    state.chat=hwnd;state.chatPid=pid;state.chatArea=area;
                }
                return TRUE;
            }
            // Only a visible standard sign-in frame may be the last fallback,
            // never a settings dialog or unrelated Tencent helper window.
            const std::wstring_view type{name},title{caption};
            constexpr std::wstring_view qtSuffix=L"QWindowIcon";
            if(state.weixin){
                if(!visible||type.substr(0,2)!=L"Qt"||type.size()<=qtSuffix.size()||
                   type.substr(type.size()-qtSuffix.size())!=qtSuffix||
                   (title!=L"\u5fae\u4fe1"&&title!=L"Weixin"&&title!=L"WeChat"))return TRUE;
            }else if(!visible||type!=L"Chrome_WidgetWin_1"||(title!=L"QQ"&&title!=L"腾讯QQ"))return TRUE;
        }
        const bool messengerMain = state.messenger && !state.weixin && sameImage && MessengerMain(hwnd, name);
        if (!messengerMain && !GetWindowTextLengthW(hwnd)) return TRUE;
        if (!visible) return TRUE;
        ++state.candidates;
        const int score = (messengerMain ? 12 : 0) + (visible ? 6 : 0) + (sameApp ? 4 : 0) + (sameImage ? 2 : 0);
        if (score > state.score) { state.best = hwnd; state.score = score; }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&state));
    if(messenger){
        if(state.chat){
            DWORD pid=0;
            GetWindowThreadProcessId(state.chat,&pid);
            if(pid==state.chatPid&&PathKey(OrganizerUtf8(ImagePath(pid)))==imageKey&&!IsHungAppWindow(state.chat)){
                const bool onScreen=IsWindowVisible(state.chat)&&!IsIconic(state.chat);
                if(onScreen&&(state.qq?state.visibleChats==1:state.chats==1)&&OwnsForegroundWindow(state.chat,GetForegroundWindow())){
                    // Native minimize command on the app's own UI queue.
                    PostMessageW(state.chat,WM_SYSCOMMAND,SC_MINIMIZE,0);
                    return true;
                }
                // A visible background frame needs only foregrounding.
                // Hidden/minimized messengers must restore their own UI state
                // through the verified notification callback.
                if(onScreen){SetForegroundWindow(state.chat);return true;}
                if(MessengerInTray(executable,true,state.chat))return true;
                if(IsWindowVisible(state.chat)&&IsIconic(state.chat)){
                    PostMessageW(state.chat,WM_SYSCOMMAND,SC_RESTORE,0);
                    return true;
                }
                return true;
            }
        }
        if(MessengerInTray(executable,true))return true;
        // Don't raise an existing sign-in window over a verified chat frame;
        // when sign-in is the only visible frame, let it remain usable.
        if(!state.chat&&state.best&&state.candidates==1&&IsWindowVisible(state.best)){
            BringForward(state.best,animateActivation);
            return true;
        }
        // Failure to restore a running (or unqueryable) messenger is not
        // consent for a second instance. Only positive absence allows launch.
        return !AllowWeixinColdLaunch(MessengerRunning(executable,true));
    }
    if (!state.best || !IsWindowVisible(state.best)) {
        // Hidden framework windows can be proxies, sign-in dialogs, or
        // disabled shells. Only the application itself may restore them.
        if(messenger && MessengerInTray(executable))return true;
        return false;
    }
    if (state.candidates==1)
        ActivateWindow(reinterpret_cast<std::uint64_t>(state.best),animateActivation);
    else
        BringForward(state.best,animateActivation);
    return true; // A known running window should never be replaced by launching a second copy.
}

bool CloseProgram(const std::string& executable) {
    const auto key = PathKey(executable);
    bool closed = false;
    for (const auto& window : Windows())
        if (window.key == key) closed = PostMessageW(window.handle, WM_CLOSE, 0, 0) != FALSE || closed;
    return closed;
}

bool IsRecycleBin(const std::string& path) {
    const auto wide = OrganizerWide(path);
    if (wide == RecycleBinLocation) return true;
    PIDLIST_ABSOLUTE recycle = nullptr;
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &recycle)) || !recycle) return false;
    PIDLIST_ABSOLUTE target = nullptr;
    if (EndsWithLnk(wide)) {
        IShellLinkW* link = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
            IPersistFile* file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
                if (SUCCEEDED(file->Load(wide.c_str(), STGM_READ))) link->GetIDList(&target);
                file->Release();
            }
            link->Release();
        }
    }
    const bool same = target && ILIsEqual(target, recycle);
    CoTaskMemFree(target);
    CoTaskMemFree(recycle);
    return same;
}

bool CanRecycle(const std::string& path) {
    const auto normalized = organizer::NormalizeLocalPath(path);
    if (!normalized || *normalized != path || path.size() <= 3) return false;
    const auto wide = OrganizerWide(path);
    if (wide.empty() || wide.find_first_of(L"<>\"|?*") != std::wstring::npos) return false;
    for (std::size_t at = 3; at < wide.size();) {
        const auto slash = wide.find(L'\\', at);
        const auto stop = slash == std::wstring::npos ? wide.size() : slash;
        if (wide[stop - 1] == L'.' || wide[stop - 1] == L' ') return false;
        at = stop + 1;
    }
    const wchar_t root[]{wide[0], L':', L'\\', L'\0'};
    const auto drive = GetDriveTypeW(root);
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE) return false;
    const auto attributes = GetFileAttributesW(wide.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_SYSTEM) || IsWindowsSettings(path))
        return false;
    return !EndsWithLnk(wide) || (!IsManagedShellLocationShortcut(path) && !IsRecycleBin(path) &&
        !DockShellLocation(OrganizerWide(ShortcutTarget(path))));
}

std::vector<std::string> Recycle(HWND /*owner*/, const std::vector<std::string>& paths) {
    using Microsoft::WRL::ComPtr;
    std::vector<std::string> recycled;
    ComPtr<IShellItem> bin;
    if (paths.empty() || FAILED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr,
                                                    IID_PPV_ARGS(&bin)))) return recycled;
    std::set<std::string> seen;
    for (const auto& path : paths) {
        if (!CanRecycle(path) || !seen.insert(PathKey(path)).second) continue;
        ComPtr<IShellItem> source, parent, destination;
        ComPtr<ITransferSource> transfer;
        SFGAOF attributes = 0;
        if (FAILED(SHCreateItemFromParsingName(OrganizerWide(path).c_str(), nullptr, IID_PPV_ARGS(&source))) ||
            FAILED(source->GetAttributes(SFGAO_FILESYSTEM, &attributes)) || !(attributes & SFGAO_FILESYSTEM) ||
            FAILED(source->GetParent(&parent)) ||
            FAILED(parent->BindToHandler(nullptr, BHID_Transfer, IID_PPV_ARGS(&transfer)))) continue;
        // This operation only recycles. A storage provider that cannot recycle
        // must leave the source in place; do not retry through a delete API.
        if (SUCCEEDED(transfer->RecycleItem(source.Get(), bin.Get(), TSF_NORMAL, &destination)) && destination)
            recycled.push_back(path);
    }
    return recycled;
}

ULONG WatchDesktop(HWND window, UINT message) {
    PIDLIST_ABSOLUTE user = nullptr, common = nullptr;
    SHGetKnownFolderIDList(FOLDERID_Desktop, 0, nullptr, &user);
    SHGetKnownFolderIDList(FOLDERID_PublicDesktop, 0, nullptr, &common);
    SHChangeNotifyEntry entries[2]{{user, FALSE}, {common, FALSE}};
    const int count = user && common ? 2 : 1;
    if (!user) entries[0] = entries[1];
    ULONG registration = 0;
    if (user || common)
        registration = SHChangeNotifyRegister(window, SHCNRF_ShellLevel | SHCNRF_InterruptLevel,
            SHCNE_CREATE | SHCNE_DELETE | SHCNE_MKDIR | SHCNE_RMDIR | SHCNE_RENAMEITEM | SHCNE_RENAMEFOLDER |
                SHCNE_UPDATEDIR | SHCNE_ATTRIBUTES, message, count, entries);
    CoTaskMemFree(user);
    CoTaskMemFree(common);
    return registration;
}

void StopWatching(ULONG registration) {
    if (registration) SHChangeNotifyDeregister(registration);
}
}  // namespace lume::platform::windows::dock_sources
