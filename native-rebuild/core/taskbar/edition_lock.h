#pragma once
#include <atomic>

namespace lume::taskbar {
// A transient policy applied over the user's normal taskbar and Dock preferences.
// It is never serialized. The existing recovery journal still tracks Explorer.
inline std::atomic_bool editionLocked{false};
// At startup the Dock follows Explorer. Explicitly revealing the Windows
// taskbar via the app is different from never having used the switch.
inline std::atomic_bool editionUnlocked{false};
enum class MaximizedTaskbarMode : unsigned { Native=1, Hidden=2, NativeOnly=3 };
// Retired compact mode (0) migrates to automatic native handoff, never to a new mode.
constexpr MaximizedTaskbarMode NormalizePublicTaskbarMode(unsigned mode) {
    if(mode==static_cast<unsigned>(MaximizedTaskbarMode::NativeOnly))return MaximizedTaskbarMode::NativeOnly;
    return mode==static_cast<unsigned>(MaximizedTaskbarMode::Hidden)?MaximizedTaskbarMode::Hidden:MaximizedTaskbarMode::Native;
}
static_assert(NormalizePublicTaskbarMode(0)==MaximizedTaskbarMode::Native);
static_assert(NormalizePublicTaskbarMode(1)==MaximizedTaskbarMode::Native);
static_assert(NormalizePublicTaskbarMode(2)==MaximizedTaskbarMode::Hidden);
static_assert(NormalizePublicTaskbarMode(3)==MaximizedTaskbarMode::NativeOnly);

inline std::atomic<MaximizedTaskbarMode> maximizedTaskbarMode{MaximizedTaskbarMode::Native};
constexpr bool NativeOnly(MaximizedTaskbarMode mode){return mode==MaximizedTaskbarMode::NativeOnly;}
constexpr bool SelectsNativeTaskbar(MaximizedTaskbarMode mode){return mode==MaximizedTaskbarMode::Native||NativeOnly(mode);}
// Native handoff keeps the reserved Explorer slot stable. Hidden mode
// instead owns auto-hide once and leaves the whole work area to applications.
constexpr bool UsesStableNativeBackdrop(MaximizedTaskbarMode mode){return SelectsNativeTaskbar(mode);}
enum class DockOwner { Inactive, Dock, Windows, Fullscreen, PreparingDock };
constexpr bool RequiresNativeTaskbarHide(DockOwner owner){
    return owner==DockOwner::Dock||owner==DockOwner::Fullscreen||owner==DockOwner::PreparingDock;
}
constexpr DockOwner WithManualUnlock(DockOwner owner,bool unlocked){
    if(unlocked&&owner!=DockOwner::Inactive&&owner!=DockOwner::Fullscreen)return DockOwner::Windows;
    return owner;
}
// Permanent native mode leaves Explorer ownership in all ordinary windows.
constexpr DockOwner ApplyTaskbarMode(DockOwner detected,MaximizedTaskbarMode mode,bool unlocked){
    return WithManualUnlock(detected,unlocked||NativeOnly(mode));
}
// A locked Dock still yields to Explorer on maximization in native mode.
constexpr DockOwner WindowOwner(bool nativeMode, bool maximized, bool fullscreen) {
    if(fullscreen)return DockOwner::Fullscreen;
    return nativeMode&&maximized?DockOwner::Windows:DockOwner::Dock;
}
// Verified Start/Search temporarily reveals Explorer, including when a small
// foreground window covers a still-visible fullscreen game. The previous owner
// can be Dock, Windows, or a pending Dock handoff; none should hide Start.
constexpr bool FullscreenStartReveal(DockOwner previous,bool alreadyRevealing,bool verifiedStart){
    return verifiedStart&&(previous!=DockOwner::Inactive||alreadyRevealing);
}
inline std::atomic_bool fullscreenStartReveal{false};
inline std::atomic<DockOwner> dockOwner{DockOwner::Inactive};
}
