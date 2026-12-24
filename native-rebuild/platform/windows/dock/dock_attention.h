#pragma once
#include "platform/windows/dock/dock_sources.h"
#include "platform/windows/organizer/organizer_text.h"
#include <algorithm>
#include <map>

namespace lume::platform::windows {
// Shell flash is an attention signal, not a message count. Keep it in memory
// only and never inspect notification content or other applications' data.
class DockAttention {
    struct Entry {
        DWORD pid = 0, tid = 0;
        std::string program;
    };
    std::map<HWND, Entry> pending_;
    static Entry Identify(HWND hwnd) {
        Entry result;
        result.tid = GetWindowThreadProcessId(hwnd, &result.pid);
        if (!result.tid || !result.pid || result.pid == GetCurrentProcessId()) return {};
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, result.pid);
        if (!process) return result;
        std::wstring image(32768, L'\0');
        DWORD length = static_cast<DWORD>(image.size());
        if (QueryFullProcessImageNameW(process, 0, image.data(), &length)) {
            image.resize(length);
            result.program = dock_sources::PathKey(OrganizerUtf8(image));
        }
        CloseHandle(process);
        return result;
    }
    static bool SameWindow(HWND hwnd, const Entry& entry) {
        DWORD pid = 0;
        return GetWindowThreadProcessId(hwnd, &pid) == entry.tid && pid == entry.pid;
    }
    static bool OrdinaryForeground(HWND hwnd) {
        if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
        const auto ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        return (ex & WS_EX_APPWINDOW) || (!(ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) &&
            !GetWindow(hwnd, GW_OWNER) && GetWindowTextLengthW(hwnd) != 0);
    }
public:
    bool Flash(HWND hwnd, HWND foreground) {
        if (!hwnd || !IsWindow(hwnd)) return false;
        hwnd = GetAncestor(hwnd, GA_ROOTOWNER);
        if (!hwnd || dock_sources::OwnsForegroundWindow(hwnd, foreground)) return false;
        auto entry = Identify(hwnd);
        if (!entry.pid) return false;
        const auto previous = pending_.find(hwnd);
        if (previous != pending_.end() && SameWindow(hwnd, previous->second)) return false;
        if (pending_.size() >= 256) pending_.erase(pending_.begin());
        pending_[hwnd] = std::move(entry);
        return true;
    }
    bool Reconcile(HWND foreground) {
        if (pending_.empty()) return false;
        const auto active = GetAncestor(foreground, GA_ROOTOWNER);
        const auto identity = OrdinaryForeground(active) ? Identify(active) : Entry{};
        const auto before = pending_.size();
        for (auto it = pending_.begin(); it != pending_.end();) {
            const bool read = dock_sources::OwnsForegroundWindow(it->first, foreground) ||
                (!identity.program.empty() && identity.program == it->second.program);
            if (!SameWindow(it->first, it->second) || read) it = pending_.erase(it);
            else ++it;
        }
        return pending_.size() != before;
    }
    bool Has(const dock::Item& item) const {
        if (pending_.empty() || (item.kind != dock::Kind::Pinned && item.kind != dock::Kind::Running &&
            item.kind != dock::Kind::Window && item.kind != dock::Kind::Collection)) return false;
        const auto path = dock_sources::PathKey(!item.runningProgram.empty() ? item.runningProgram :
                                                !item.target.empty() ? item.target : item.path);
        for (const auto& [hwnd, e] : pending_) {
            if (!SameWindow(hwnd, e)) continue;
            const auto handle = reinterpret_cast<std::uint64_t>(hwnd);
            if (item.window == handle ||
                std::find(item.animationWindows.begin(), item.animationWindows.end(), handle) != item.animationWindows.end())
                return true;
            if (item.kind == dock::Kind::Window) continue;
            if (!path.empty() && path == e.program) return true;
            if (item.kind == dock::Kind::Collection)
                for (const auto& program : item.collectionPrograms)
                    if (dock_sources::PathKey(program) == e.program) return true;
        }
        return false;
    }
    bool Empty() const { return pending_.empty(); }
    void Clear() { pending_.clear(); }
};
} // namespace lume::platform::windows
