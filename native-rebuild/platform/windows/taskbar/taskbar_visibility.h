#pragma once
#include "core/taskbar/taskbar_state.h"
#include <windows.h>
#include <functional>
#include <vector>

namespace lume::platform::windows::taskbar_visibility {
// The port validates Explorer identity and journals Capture before calling Hide.
bool Capture(HWND, taskbar::Visibility&);
bool Hide(HWND,bool hideWindow=true);
bool Restore(HWND, const taskbar::Visibility&, const std::function<void()>& style={});
// True when the window carries exactly the fully-hidden marks Hide() applies:
// layered, click-through and zero alpha. Explorer never sets these itself.
bool LooksHidden(HWND);
bool HasFullyHiddenMark(HWND);
// Clears only the native task list's independent classic hover windows.
void DismissClassicTaskbarPreview();
namespace detail {
struct Candidate { HWND window; bool primary; };
// Enumeration can temporarily omit the primary Explorer window. The
// class lookup only supplies a candidate; the port still verifies identity.
bool GatherTaskbarCandidates(std::vector<Candidate>&, decltype(&EnumWindows) = &EnumWindows,
    decltype(&FindWindowW) = &FindWindowW);
// Identity passed explicitly so tests can exercise the real Win32 path
// using offscreen fixture HWNDs without addressing Explorer.
void DismissClassicTaskbarPreviewFor(DWORD explorerPid);
}
// Shows Explorer taskbars left fully hidden without a journal entry (a lost
// record, an older build or the removed menu bar). Returns how many it repaired.
int RepairOrphans();
}
