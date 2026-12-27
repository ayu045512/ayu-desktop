#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace lume::shell {
using platform::windows::WidgetCanvas;
using platform::windows::WidgetRect;
using platform::windows::WidgetTextAlign;
using platform::windows::WidgetTextWeight;
struct CanvasFeatureHost {
    std::function<void()> repaint;
    std::function<void()> requestSettings;
    std::function<void()> notify;
    std::function<bool(int,int)> resize;
    std::function<bool()> locked;
    // Temporary preview geometry in the same desktop HWND. Never persisted.
    std::function<bool(int,int,bool)> previewResize;
    // Actual per-instance panel radius from material settings, in DIP.
    std::function<float(float,float)> cornerRadius={};
    // Optional test probe in place of opening Explorer for a selected local item.
    std::function<void(const std::wstring&)> revealFolder={};
    uint32_t hoverScope=0; // Actual per-instance glass/appearance scope.
};
class CanvasFeature {
public:
    virtual ~CanvasFeature() = default;
    void SetHost(CanvasFeatureHost value) { host_ = std::move(value); }
    virtual void Draw(WidgetCanvas&,float,float) = 0;
    virtual std::optional<LRESULT> Event(HWND,UINT,WPARAM,LPARAM) { return {}; }
    virtual bool InteractiveAt(float,float) { return false; }
    // A click remains a feature action; a held drag moves the whole widget.
    virtual bool DragBodyAt(float,float) { return false; }
    // Opt-in media resize affordance: bits 1/2/4/8 are left/right/top/bottom.
    // Null bounds retains the host's historic HWND-edge behavior.
    virtual unsigned ResizeEdgesAt(float,float) { return 0; }
    virtual std::optional<WidgetRect> ResizeGuideBounds() { return {}; }
    virtual void Running(HWND,bool) {}
    virtual void SuspendHost(HWND hwnd){Running(hwnd,false);}
    virtual void Visible(bool) {}
    virtual UINT Menu(HWND,POINT) { return 0; }
    virtual void Command(UINT) {}
    virtual void Configure(HWND owner) { (void)owner; if(host_.requestSettings)host_.requestSettings(); }
    // Feature settings are local metadata only. The manager owns navigation,
    // native picker parentage, strict request validation and persistence replies.
    virtual nlohmann::json Settings() const { return nlohmann::json::object(); }
    virtual bool HandleSetting(const std::string&,const nlohmann::json&,HWND) { return false; }
protected:
    CanvasFeatureHost host_;
};
}

