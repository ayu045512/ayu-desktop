#pragma once
#include "core/dock/dock_model.h"
#include <windows.h>
#include <optional>
#include <string>
#include <vector>

namespace lume::platform::windows::dock_sources {
// Case-insensitive path identity and NFKC lowercase search keys.
std::string PathKey(std::string_view);
std::string SearchKey(std::string_view);
bool IsWindowsSettings(const std::string& path);
// Files and folders on the user and public desktops, excluding hidden and
// system entries such as desktop.ini. Paths are normalized UTF-8.
std::vector<std::string> DesktopPaths();
// The program a shortcut starts, or the path itself for anything else.
std::string ShortcutTarget(const std::string& path);
// Programs with a taskbar-style window (visible, unowned, not a tool window,
// not cloaked), excluding this process and Explorer's shell windows.
std::vector<dock::RunningApp> RunningApps();
// Restores and focuses the program's windows; a program already in front is
// minimized, and one with several windows cycles to the next. Returns false
// when the program has no window (the caller starts it instead).
bool ActivateProgram(const std::string& executable, bool animateActivation = false);
bool ActivatePinnedProgram(const std::string& pinned, const std::string& executable, bool animateActivation = false);
// Exact-image eligible public Weixin frames: the current Qt class is also
// used by the sign-in dialog, so require an ordinary chat caption + size.
bool IsWeixinChatFrame(std::wstring_view className,std::wstring_view caption,RECT bounds,unsigned dpi);
bool IsQQChatFrame(std::wstring_view className,std::wstring_view caption,RECT bounds,unsigned dpi);
inline bool AllowWeixinColdLaunch(std::optional<bool> verifiedRunning) {
    return verifiedRunning.has_value() && !*verifiedRunning;
}
std::string PinnedLaunchTarget(const std::string& executable);
// A real package executable must launch by its registered application identity.
// Ordinary Win32 paths and existing shell shortcuts retain the normal launch path.
struct PackagedTarget {
    bool packaged = false;
    std::wstring applicationId;
};
PackagedTarget ResolvePackagedTarget(const std::string& path);
bool ActivatePackagedTarget(const std::wstring& applicationId);
bool CloseProgram(const std::string& executable);
// Taskbar-style windows in first-seen order, each marked minimized or not.
std::vector<dock::ProgramWindow> ProgramWindows();
std::vector<dock::ProgramWindow> ProgramWindowsFor(const std::string& executable);
// Restores and focuses a window; a window already in front is minimized.
bool ActivateWindow(std::uint64_t handle, bool animateActivation = false);
// Requests the standard nonblocking minimize for a selected HWND. A true
// result means the iconic state is already observed; queued work may follow.
bool MinimizeFromDock(HWND window, bool animate);
// Owned dialog/pop-up focus counts for its taskbar window, but another
// independent window of the same process does not.
bool OwnsForegroundWindow(HWND window, HWND foreground);
// Selecting a preview always restores/focuses; it never toggles minimization.
bool FocusWindow(std::uint64_t handle);
// A newer intentional Dock action supersedes any deferred restore check.
void CancelPendingWindowRestore();
// True when `path` is the Recycle Bin, or a shortcut to it.
bool IsRecycleBin(const std::string& path);
// Accepts existing, real local targets. Managed Shell shortcuts and drive roots
// are never passed to the Recycle Bin.
bool CanRecycle(const std::string& path);
// Returns each source path that the Shell moved to the Recycle Bin.
std::vector<std::string> Recycle(HWND owner, const std::vector<std::string>& paths);
// Registers the desktop folders for shell change notifications to `window`.
ULONG WatchDesktop(HWND window, UINT message);
void StopWatching(ULONG registration);
}  // namespace lume::platform::windows::dock_sources
