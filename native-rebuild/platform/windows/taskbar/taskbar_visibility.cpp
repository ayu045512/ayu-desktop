#include "platform/windows/taskbar/taskbar_visibility.h"
#include <algorithm>
#include <vector>

namespace lume::platform::windows::taskbar_visibility {
namespace {
constexpr wchar_t OwnerMark[] = L"Lume.Taskbar.FullyHidden.v1";
bool SetStyle(HWND window, LONG_PTR style) {
    SetLastError(ERROR_SUCCESS);
    return SetWindowLongPtrW(window, GWL_EXSTYLE, style) != 0 || GetLastError() == ERROR_SUCCESS;
}
}
bool HasFullyHiddenMark(HWND window) { return GetPropW(window,OwnerMark) != nullptr; }
bool LooksHidden(HWND window) {
    if (!IsWindow(window)) return false;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) != (WS_EX_LAYERED | WS_EX_TRANSPARENT)) return false;
    COLORREF key = 0; BYTE alpha = 255; DWORD flags = 0;
    return GetLayeredWindowAttributes(window, &key, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0;
}
bool Capture(HWND window, taskbar::Visibility& out) {
    if (!IsWindow(window)) return false;
    out.extendedStyle = static_cast<std::uint32_t>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    out.visible = IsWindowVisible(window) != FALSE;
    if (GetPropW(window, OwnerMark) && LooksHidden(window)) {
        // Already hidden (a record was lost): never journal that as the
        // original, or restoring would leave the taskbar invisible.
        out.extendedStyle &= ~static_cast<std::uint32_t>(WS_EX_LAYERED | WS_EX_TRANSPARENT);
        out.visible = true; out.colorKey = 0; out.alpha = 255; out.layeredFlags = 0;
        return true;
    }
    if (out.extendedStyle & WS_EX_LAYERED) {
        COLORREF key = 0; BYTE alpha = 255; DWORD flags = 0;
        if (!GetLayeredWindowAttributes(window, &key, &alpha, &flags)) return false;
        out.colorKey = key; out.alpha = alpha; out.layeredFlags = flags;
    }
    return true;
}
bool Hide(HWND window,bool hideWindow) {
    if (!IsWindow(window)) return false;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const auto hiddenStyle = style | WS_EX_LAYERED | WS_EX_TRANSPARENT;
    if (!GetPropW(window, OwnerMark) && !LooksHidden(window) &&
        !SetPropW(window, OwnerMark, reinterpret_cast<HANDLE>(1))) return false;
    if (style != hiddenStyle && !SetStyle(window, hiddenStyle)) return false;
    COLORREF key = 0; BYTE alpha = 255; DWORD flags = 0;
    if ((!GetLayeredWindowAttributes(window, &key, &alpha, &flags) || alpha != 0 || flags != LWA_ALPHA) &&
        !SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA)) return false;
    if (!LooksHidden(window)) return false;
    // Opacity and click-through prevent edge activation from revealing or
    // intercepting the desktop even before Explorer handles this async request.
    return !hideWindow || !IsWindowVisible(window) || ShowWindowAsync(window, SW_HIDE) != FALSE;
}
bool Restore(HWND window, const taskbar::Visibility& original,const std::function<void()>& styleCallback) {
    if (!IsWindow(window)) return false;
    constexpr LONG_PTR mask = WS_EX_LAYERED | WS_EX_TRANSPARENT;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const auto restoredStyle=(style & ~mask)|(original.extendedStyle & mask);
    if (restoredStyle!=style&&!SetStyle(window,restoredStyle)) return false;
    if ((original.extendedStyle & WS_EX_LAYERED) &&
        !SetLayeredWindowAttributes(window, original.colorKey, original.alpha, original.layeredFlags)) return false;
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & mask) != (original.extendedStyle & mask)) return false;
    if (original.extendedStyle & WS_EX_LAYERED) {
        COLORREF key = 0; BYTE alpha = 255; DWORD flags = 0;
        if (!GetLayeredWindowAttributes(window, &key, &alpha, &flags) ||
            flags != original.layeredFlags || ((flags & LWA_COLORKEY) && key != original.colorKey) ||
            ((flags & LWA_ALPHA) && alpha != original.alpha)) return false;
    }
    if(styleCallback)styleCallback();
    if(original.visible!=(IsWindowVisible(window)!=FALSE)&&!ShowWindowAsync(window, original.visible ? SW_SHOWNA : SW_HIDE)) return false;
    RemovePropW(window, OwnerMark);
    if(!styleCallback)RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
    return true;
}
namespace detail {
namespace {
bool IsKind(HWND window, const wchar_t* expected) {
    wchar_t name[64]{};
    return GetClassNameW(window, name, ARRAYSIZE(name)) && !wcscmp(name, expected);
}
bool InProcess(HWND window, DWORD expected) {
    DWORD pid=0;
    return GetWindowThreadProcessId(window,&pid) && pid==expected;
}
bool TrayOwnedTooltip(HWND window, DWORD explorer) {
    if (!IsKind(window,L"tooltips_class32")) return false;
    HWND owner=GetWindow(window,GW_OWNER);
    for (unsigned depth=0; owner && depth<8 && InProcess(owner,explorer); ++depth) {
        if (IsKind(owner,L"TaskListThumbnailWnd") || IsKind(owner,L"Shell_TrayWnd") ||
            IsKind(owner,L"Shell_SecondaryTrayWnd")) return true;
        owner=GetWindow(owner,GW_OWNER);
    }
    return false;
}
}
bool GatherTaskbarCandidates(std::vector<Candidate>& output, decltype(&EnumWindows) enumerate,
    decltype(&FindWindowW) find) {
    struct Scan { std::vector<Candidate> found; bool primary=false; } scan;
    if (!enumerate([](HWND window, LPARAM data) -> BOOL {
        auto& result=*reinterpret_cast<Scan*>(data);
        const bool primary=IsKind(window,L"Shell_TrayWnd");
        if (!primary && !IsKind(window,L"Shell_SecondaryTrayWnd")) return TRUE;
        result.primary |= primary;
        if (std::none_of(result.found.begin(),result.found.end(),
            [window](const Candidate& target) { return target.window==window; }))
            result.found.push_back({window,primary});
        return TRUE;
    },reinterpret_cast<LPARAM>(&scan))) return false;
    if (!scan.primary)
        if (const auto primary=find(L"Shell_TrayWnd",nullptr)) {
            const auto existing=std::find_if(scan.found.begin(),scan.found.end(),
                [primary](const Candidate& target) { return target.window==primary; });
            if (existing==scan.found.end()) scan.found.push_back({primary,true});
            else existing->primary=true;
        }
    output=std::move(scan.found);
    return true;
}
void DismissClassicTaskbarPreviewFor(DWORD explorerPid) {
    if (!explorerPid) return;
    struct Windows { DWORD pid; std::vector<HWND> thumbnails, tooltips; } windows{explorerPid,{},{}};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result=*reinterpret_cast<Windows*>(data);
        if (!IsWindowVisible(window) || !InProcess(window,result.pid)) return TRUE;
        if (IsKind(window,L"TaskListThumbnailWnd")) result.thumbnails.push_back(window);
        else if (TrayOwnedTooltip(window,result.pid)) result.tooltips.push_back(window);
        return TRUE;
    },reinterpret_cast<LPARAM>(&windows));
    // Ask the transient to exit its hover/tracking state rather than closing
    // it. Explorer owns and can reuse the same HWND on its next normal hover.
    const auto deadline=GetTickCount64()+20;
    const auto dismiss=[&](HWND window, bool tooltip) {
        const auto stillSame=[&] {
            return IsWindowVisible(window) && InProcess(window,explorerPid) &&
                (tooltip ? TrayOwnedTooltip(window,explorerPid) : IsKind(window,L"TaskListThumbnailWnd"));
        };
        if (!stillSame()) return;
        const auto now=GetTickCount64();
        if (now<deadline) {
            DWORD_PTR ignored=0;
            SendMessageTimeoutW(window,WM_CANCELMODE,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,
                static_cast<UINT>(deadline-now),&ignored);
        } else PostMessageW(window,WM_CANCELMODE,0,0);
        if (stillSame()) ShowWindowAsync(window,SW_HIDE);
    };
    for (const auto window : windows.tooltips) dismiss(window,true);
    for (const auto window : windows.thumbnails) dismiss(window,false);
}
}
void DismissClassicTaskbarPreview() {
    DWORD explorer=0,trayPid=0;
    GetWindowThreadProcessId(GetShellWindow(),&explorer);
    GetWindowThreadProcessId(FindWindowW(L"Shell_TrayWnd",nullptr),&trayPid);
    if (explorer && explorer==trayPid) detail::DismissClassicTaskbarPreviewFor(explorer);
}
int RepairOrphans() {
    struct State { int repaired = 0; } state;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        wchar_t name[64]{};
        if (!GetClassNameW(window, name, 64) ||
            (wcscmp(name, L"Shell_TrayWnd") && wcscmp(name, L"Shell_SecondaryTrayWnd")) ||
            !GetPropW(window, OwnerMark) || !LooksHidden(window)) return TRUE;
        taskbar::Visibility normal;
        normal.extendedStyle = static_cast<std::uint32_t>(GetWindowLongPtrW(window, GWL_EXSTYLE)) &
            ~static_cast<std::uint32_t>(WS_EX_LAYERED | WS_EX_TRANSPARENT);
        normal.visible = true;
        if (Restore(window, normal)) ++reinterpret_cast<State*>(data)->repaired;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&state));
    return state.repaired;
}
}
