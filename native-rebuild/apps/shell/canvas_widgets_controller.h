#pragma once
#include "apps/shell/canvas_widgets.h"
#include "apps/shell/canvas_renderer_client.h"
#include "apps/shell/legacy_visual_client.h"
#include <functional>
namespace lume::shell {
// Main shell uses the original manager as a safe fallback. A live renderer
// is the sole owner of the new components' persisted model and native HWNDs.
class CanvasWidgetsController final {
public:
    CanvasWidgetsController(HINSTANCE,const std::string&,CanvasWidgets::Notify,CanvasWidgets::OpenSettings,
        bool allowRenderer,std::function<std::string()> appearance,bool allowLegacyVisuals=false);
    ~CanvasWidgetsController();
    void Restore();void EnsureLegacyVisuals();void Shutdown();bool Running()const;
    std::wstring State()const;uint32_t SelectedGameCoverGlassScope()const;bool GameCoverSettingsActive()const;
    void SetGameCoverScopeHandler(std::function<void(uint32_t,uint32_t)>);
    std::optional<std::wstring> ActiveSettingsState()const;
    std::optional<std::wstring> HandleMessage(std::wstring_view,HWND);
    bool SetAllMaterial(bool,bool,bool transparent=false);
    std::optional<std::wstring> HandlePage(ui::PageCommand,HWND);
    void SyncAppearance();bool UsingRenderer()const{return remote_&&client_.Alive();}
private:
    void CreateLocal();bool TryRenderer();void Poll();void HandleEvent(canvas_renderer::Json);
    void StartTimer();void StopTimer();void FlushAppearance();void Fallback();
    bool AnyEnabled()const;std::wstring TimeoutState(ui::PageCommand)const;
    static void CALLBACK TimerProc(HWND,UINT,UINT_PTR,DWORD);
    HINSTANCE instance_;std::string path_;CanvasWidgets::Notify notify_;CanvasWidgets::OpenSettings open_;
    std::function<std::string()> appearance_;std::function<void(uint32_t,uint32_t)> copyScope_;
    std::unique_ptr<CanvasWidgets> local_;canvas_renderer::Client client_;
    std::wstring cachedState_;std::optional<std::wstring> cachedActive_;
    uint32_t scope_=21;bool coverActive_=false,running_=false,allow_=false,denied_=false,remote_=false,stopping_=false;
    bool allowLegacyVisuals_=false;std::unique_ptr<canvas_renderer::LegacyVisualClient> legacyVisuals_;
    bool polling_=false;UINT_PTR timer_=0;std::string lastAppearance_,pendingAppearance_;
};
}