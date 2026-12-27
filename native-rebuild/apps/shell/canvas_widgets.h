#pragma once
#include "core/ui/page_bridge.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
namespace lume::shell {
class CanvasFeature;
struct CanvasMountPorts {
    std::function<HWND()> host; // Verified shell host; caller owns its lifetime proof.
    std::function<HWND()> menuAnchor; // A normal, own independent renderer HWND.
    std::function<bool()> menuAllowed;
    std::function<bool(HWND)> placeMenu;
    std::function<void(bool,bool)> gameWallLockAudit; // Successful position-lock menu changes only.
    std::function<std::unique_ptr<CanvasFeature>(const std::string&)> systemFixtureForTest={};
    std::function<void(const std::wstring&)> revealFolderForTest={};
    std::function<bool(HMONITOR,MONITORINFO&)> monitorInfoForTest={};
};
class CanvasWidgets final {
public:
    using Notify=std::function<void(const std::wstring&)>;
    using OpenSettings=std::function<void(std::string_view)>;
    using CoverFixture=std::function<std::unique_ptr<CanvasFeature>(const std::string&)>;
    CanvasWidgets(HINSTANCE,const std::string& preferencesPath,Notify,OpenSettings={},
        std::shared_ptr<const CanvasMountPorts> mount={},CoverFixture coverFixtureForTest={});
    // Independent renderer may rebuild its surfaces on a verified host change
    // without touching persisted preferences or marking the manager stopped.
    void SuspendMountedWindows();
    void RefreshMountedWindows();
    ~CanvasWidgets();
    void Restore();
    void Shutdown();
    bool Running() const;
    std::wstring State()const;
    uint32_t SelectedGameCoverGlassScope()const;
    bool GameCoverSettingsActive()const;
    void SetGameCoverScopeHandler(std::function<void(uint32_t,uint32_t)>);
    std::optional<std::wstring> ActiveSettingsState()const;
    std::optional<std::wstring> HandleMessage(std::wstring_view,HWND owner);
    bool SetAllMaterial(bool frosted,bool acrylic,bool transparent=false);
    std::optional<std::wstring> HandlePage(ui::PageCommand,HWND owner);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}

