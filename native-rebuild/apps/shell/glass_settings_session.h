#pragma once
#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/selection_outline.h"
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace lume::shell {

enum class ThemeMaterial { Liquid, Frosted, Blur, Acrylic };
struct MaterialThemePreference {
    unsigned preset=0;  // Custom, or one of nine named previews.
    ThemeMaterial material=ThemeMaterial::Liquid;
    uint32_t color=0x9dbdea;
    unsigned saturation=100,brightness=100,transparency=76,detail=60;
    std::map<std::string,double> parameters; // Optional material-specific controls.
};

// Every component's surface settings (glass_scope.h): kept in
// glass-settings.json, handed to the material engine, and edited by the
// settings pages through the "glass-settings" page scope.
class GlassSettingsSession {
public:
    // Loads the file (Restore). An empty path keeps the settings in memory only.
    explicit GlassSettingsSession(std::string path);
    // Reads the file again and hands every set to the material engine.
    void Restore();
    // The application applies the mode through every component's existing
    // native session, keeping its geometry and enable state. The optical
    // palette is updated and persisted by this session.
    void SetThemeMaterialHandler(std::function<bool(ThemeMaterial)> handler) { themeMaterial_=std::move(handler); }
    void SetVariantHandler(std::function<bool(std::string_view,bool)> handler) { variantMaterial_=std::move(handler); }
    bool SetBlurGlass(std::string_view component,bool enabled);
    bool SetBlurGlassScope(uint32_t scope,bool enabled);
    bool BlurGlass(std::string_view component) const;
    void SetOutlineHandler(std::function<void()> handler) { outlineChanged_=std::move(handler); }
    std::optional<ThemeMaterial> CurrentThemeMaterial() const { return theme_?std::optional<ThemeMaterial>{theme_->material}:std::nullopt; }
    // A reply for the page, or nothing when the message is not for this scope
    // or needs no answer (a value still being dragged).
    std::optional<std::wstring> Handle(std::wstring_view raw);
    std::wstring State() const;
    std::string CanvasRendererSnapshot() const;
    static bool ApplyCanvasRendererSnapshot(std::string_view snapshot);
    // Back to the defaults; false for a key that names no component.
    bool Reset(std::string_view component);
    // The page names a component; with several widgets of that kind it means
    // the one its settings page shows. resolve maps a kind's scope to that
    // widget's (glass_scope::ForInstance); without one the kind's own is used.
    void SetResolver(std::function<uint32_t(uint32_t)> resolve) { resolve_=std::move(resolve); }
    // Forgets one widget's glass settings and corner radius (a reused slot).
    void ResetScope(uint32_t scope);
    // Gives one widget the glass settings and corner radius of another.
    void CopyScope(uint32_t from,uint32_t to);
    void CopyIndependentScope(uint32_t from,uint32_t to);
    // Writes pending changes. False when the file could not be written.
    bool Flush();

private:
    enum class ResetTarget { All, Glass, Acrylic };
    bool Reset(std::string_view component, ResetTarget target);
    void ResetScope(uint32_t scope, ResetTarget target);
    void Apply(uint32_t scope) const;
    void ApplyAcrylic(uint32_t scope) const;
    void ApplyHover(uint32_t scope) const;
    platform::windows::widget_hover::Settings Hover(uint32_t scope) const;
    void ApplyTheme(const MaterialThemePreference& theme,bool final);
    LumeStudioSettings Stored(uint32_t scope) const;
    LumeStudioSettings Current(uint32_t scope) const;
    platform::windows::AcrylicSettings StoredAcrylic(uint32_t scope) const;
    platform::windows::AcrylicSettings Acrylic(uint32_t scope) const;
    // The corner radius chosen for a component's widget, or the default.
    float Corner(uint32_t scope) const;
    std::string path_;
    std::map<uint32_t,LumeStudioSettings> settings_;  // Only the changed components.
    std::map<uint32_t,platform::windows::AcrylicSettings> acrylic_;
    // Explicit global theme overlays the independent component preferences.
    // Choosing another mode for a single component removes only its overlay.
    std::map<uint32_t,LumeStudioSettings> themeSettings_;
    std::map<uint32_t,platform::windows::AcrylicSettings> themeAcrylic_;
    std::map<uint32_t,platform::windows::widget_hover::Settings> hover_;
    std::map<uint32_t,float> corners_;                // Only the chosen radii (DIP).
    std::function<uint32_t(uint32_t)> resolve_;
    std::optional<MaterialThemePreference> theme_;
    platform::windows::selection_outline::Settings outline_;
    std::function<bool(ThemeMaterial)> themeMaterial_;
    std::function<bool(std::string_view,bool)> variantMaterial_;
    std::function<void()> outlineChanged_;
    bool themeApplied_=true,themePreview_=false;
    uint32_t Shown(uint32_t kind) const { return resolve_&&kind?resolve_(kind):kind; }
    bool dirty_=false;
    bool saveFailed_=false;
};

}  // namespace lume::shell
