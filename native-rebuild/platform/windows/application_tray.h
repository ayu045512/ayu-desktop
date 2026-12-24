#pragma once
#include <windows.h>
#include <functional>
#include <cwchar>
#include <deque>
#include <optional>
#include <string>
namespace lume::platform::windows {
enum class TrayAction { Open, OpenDiagnostics, ExportDiagnostics, OpenUpdates, Exit };
std::optional<TrayAction> MapTrayCommand(UINT command);
// Synthetic tray events for another program must never open Ayu.
inline bool TrayIconHit(const RECT& icon,POINT point){
    return !IsRectEmpty(&icon)&&PtInRect(&icon,point)!=FALSE;
}
// Modern Win11 overflow remains a shell-owned root, but not the old
// NotifyIconOverflowWindow. Unknown identity or a different icon fails closed.
inline bool ModernTrayIconHit(UINT_PTR id,const RECT& icon,POINT point,const wchar_t* rootClass,
                              DWORD rootPid,DWORD explorerPid) {
    return id==1&&TrayIconHit(icon,point)&&rootClass&&
        !wcscmp(rootClass,L"TopLevelWindowForOverflowXamlIsland")&&
        explorerPid&&rootPid==explorerPid;
}
class ApplicationTray final {
public:
    bool Create(HINSTANCE instance, std::function<void(TrayAction)> handler,
        std::function<void(const std::wstring&)> loginCallback = {},
        std::function<void()> heartbeat = {});
    bool ShowDiagnosticNotice(bool english);
    // A warning balloon; clicking it opens Settings > Report a problem.
    bool ShowNotice(const std::wstring& title, const std::wstring& text);
    bool ShowUpdateNotice(const std::wstring& title, const std::wstring& text);
    HWND Window() const { return window_; }
    ~ApplicationTray();
private:
    HWND window_ = nullptr;
    TrayAction balloonAction_ = TrayAction::OpenDiagnostics;
    std::function<void(TrayAction)> handler_;
    std::function<void(const std::wstring&)> loginCallback_;
    std::function<void()> heartbeat_;
    std::deque<std::wstring> pendingLogins_;
    bool AddIcon();
    static LRESULT CALLBACK WindowProc(HWND,UINT,WPARAM,LPARAM);
};
}
