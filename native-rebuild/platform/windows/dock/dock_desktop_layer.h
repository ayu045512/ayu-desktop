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
    DockDesktopLayer()=default;
    DockDesktopLayer(const DockDesktopLayer&) = delete;
    DockDesktopLayer& operator=(const DockDesktopLayer&) = delete;
    ~DockDesktopLayer() { Stop(); }
    void Start(HWND icons, HWND bar);
    void Stop();
    void Place();
    bool AboveApplications() const { return !Blocked() && summoned_; }
    void KeepDesktopDock(bool resident, bool desktopOnly);
    bool KeepsDesktopDock() const { return keepDesktopDock_ && !summoned_; }
    bool NativeTaskbarUnlocked(bool unlocked, bool allowExplicitFullscreen = false) {
        const bool changed = nativeTaskbarUnlocked_ != unlocked || fullscreenSummonAllowed_ != allowExplicitFullscreen;
        nativeTaskbarUnlocked_ = unlocked;
        fullscreenSummonAllowed_ = allowExplicitFullscreen;
        return changed;
    }
    bool Blocked() const { return nativeTaskbarUnlocked_ && !(fullscreenSummonAllowed_ && FullscreenBypass()); }
    bool Summon(bool allowFullscreen = true);
    void Restore();
    void Consumed() { pending_ = false; }
    // True only during shared foreground fullscreen/exclusive protection.
    // Ordinary maximized/background windows just cover the resident Dock.
    bool Summoned() const { return summoned_; }
    bool FullscreenBypass() const { return summoned_ && summonFullscreenBypass_; }
    bool Covered() const { return covered_; }
private:
    void Request();
    static void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    HWND icons_ = nullptr, bar_ = nullptr;
    std::array<HWINEVENTHOOK, 5> hooks_{};
    bool pending_ = false, covered_ = false, fallback_ = false, summoned_ = false, summonFullscreenBypass_ = false;
    bool nativeTaskbarUnlocked_ = false, fullscreenSummonAllowed_ = false, keepDesktopDock_ = false, desktopOnlyDock_ = false;
};
}  // namespace lume::platform::windows
