#pragma once
#include <atomic>

namespace lume::taskbar {
// A transient policy applied over the user's normal taskbar and Dock preferences.
// It is never serialized. The existing recovery journal still tracks Explorer.
inline std::atomic_bool editionLocked{false};
// At startup the Dock follows Explorer. Explicitly revealing the Windows
// taskbar via the app is different from never having used the switch.
inline std::atomic_bool editionUnlocked{false};
enum class MaximizedTaskbarMode : unsigned { Compact=0, Native=1, Hidden=2 };
// Compact (0) is retained only for internal fixtures and older preference input.
constexpr MaximizedTaskbarMode NormalizePublicTaskbarMode(unsigned mode) {
    return mode==static_cast<unsigned>(MaximizedTaskbarMode::Hidden)?MaximizedTaskbarMode::Hidden:MaximizedTaskbarMode::Native;
}
static_assert(NormalizePublicTaskbarMode(0)==MaximizedTaskbarMode::Native);
static_assert(NormalizePublicTaskbarMode(1)==MaximizedTaskbarMode::Native);
static_assert(NormalizePublicTaskbarMode(2)==MaximizedTaskbarMode::Hidden);

inline std::atomic<MaximizedTaskbarMode> maximizedTaskbarMode{MaximizedTaskbarMode::Native};
constexpr bool SelectsNativeTaskbar(MaximizedTaskbarMode mode){return mode==MaximizedTaskbarMode::Native;}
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
// A locked Dock still yields to Explorer on maximization in native mode.
constexpr DockOwner WindowOwner(bool nativeMode, bool maximized, bool fullscreen) {
    if(fullscreen)return DockOwner::Fullscreen;
    return nativeMode&&maximized?DockOwner::Windows:DockOwner::Dock;
}
inline std::atomic<DockOwner> dockOwner{DockOwner::Inactive};
}
