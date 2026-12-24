#pragma once
#include <windows.h>
#include <array>
#include <cwchar>
#include <string>
#include <vector>

namespace lume::platform::windows {

// Dock-only placement. Its optional taskbar mode does not change the
// desktop-layer policy for any other widget or Windows itself.
class DockDesktopLayer final {
public:
    static constexpr UINT Message = WM_APP + 0x7c2;
    static constexpr UINT_PTR FallbackTimer = 0x7c2;
    using CompactShellIdentity = bool (*)(HWND);
    explicit DockDesktopLayer(CompactShellIdentity testIdentity = nullptr) : compactShellIdentity_(testIdentity) {}
    DockDesktopLayer(const DockDesktopLayer&) = delete;
    DockDesktopLayer& operator=(const DockDesktopLayer&) = delete;
    ~DockDesktopLayer() { Stop(); }
    void Start(HWND icons, HWND bar);
    void Stop();
    void Place();
    void ConfigureTaskbar(bool enabled, const std::vector<std::string>& games);
    bool UpdateForegroundLayout();
    void HoldCompact(){if(!Blocked())foregroundLayout_=true;}
    bool ForegroundLayout() const { return foregroundLayout_; }
    HWND LayoutApplication() const { return layoutApp_; }
    void CompactReady(bool ready) { compactReady_ = ready; }
    bool ReservedAreaClear(const RECT&) const;
    bool AboveApplications() const { return !Blocked() && (summoned_ || (!keepDesktopDock_ && foregroundLayout_ && compactReady_)); }
    void KeepDesktopDock(bool resident, bool desktopOnly);
    bool KeepsDesktopDock() const { return keepDesktopDock_ && !summoned_; }
    void NativeTaskbarUnlocked(bool unlocked) { nativeTaskbarUnlocked_ = unlocked; }
    bool Blocked() const { return gameBlocked_ || nativeTaskbarUnlocked_; }
    bool Summon(bool allowFullscreen = true);
    void Restore();
    void Consumed() { pending_ = false; }
    // True only during shared foreground fullscreen/exclusive protection.
    // Ordinary maximized/background windows just cover the resident Dock.
    bool Summoned() const { return summoned_; }
    bool FullscreenBypass() const { return foregroundLayout_ || (summoned_ && summonFullscreenBypass_); }
    bool Covered() const { return covered_; }
private:
    void Request();
    static void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    HWND icons_ = nullptr, bar_ = nullptr;
    std::array<HWINEVENTHOOK, 5> hooks_{};
    bool pending_ = false, covered_ = false, fallback_ = false, summoned_ = false, summonFullscreenBypass_ = false;
    bool taskbarMode_ = false, foregroundLayout_ = false, gameBlocked_ = false, compactReady_ = true;
    bool nativeTaskbarUnlocked_ = false, keepDesktopDock_ = false, desktopOnlyDock_ = false;
    std::vector<std::string> gamePrograms_;
    HWND classified_ = nullptr, layoutApp_ = nullptr;
    DWORD classifiedPid_ = 0;
    bool knownGame_ = false, compactShellActive_ = false;
    const CompactShellIdentity compactShellIdentity_;
};
}  // namespace lume::platform::windows
