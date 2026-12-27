#pragma once

#include "platform/windows/widget_ui/widget_canvas.h"
#include <memory>
#include "platform/windows/material/material_api.h"
#include <windows.h>

namespace lume::platform::windows {

struct AcrylicSettings {
    std::uint32_t color = 0x203942;
    unsigned opacity = 66;
    unsigned blur = 60;
    unsigned grain = 12;
    bool liquid=false;
    LumeStudioSettings optics=LumeStudioSettingsDefaults;
    bool diffuse=false; // Soft translucent veil, no desktop image sampling.
};

inline constexpr UINT LumeAcrylicChangedMessage = WM_APP + 0x6b2;

void SetCompatibleStudio(std::uint32_t scope,const LumeStudioSettings* style);
void SetAcrylicSettings(std::uint32_t scope, const AcrylicSettings* settings);
AcrylicSettings AcrylicSettingsFor(std::uint32_t scope);
std::uint64_t AcrylicWallpaperRequestsForTest();
void PaintAcrylic(WidgetCanvas& canvas, HWND window, std::uint32_t scope,
    WidgetRect bounds, float radius, const POINT* screenOrigin = nullptr, float innerRadius = 0,
    unsigned dpiOverride = 0, unsigned rasterLimit = 0);
void ForgetAcrylicWindow(HWND window);
void InvalidateAcrylicWallpaper();

// Offscreen previews use the same translucent pane; the caller composites its illustrative scene.
WidgetBitmap RenderTransparentLiquidPreview(std::uint32_t scope,unsigned width,unsigned height,float radius);
WidgetBitmap RenderTransparentFrostedPreview(std::uint32_t scope,unsigned width,unsigned height,float radius);
WidgetBitmap RenderTransparentAcrylicPreview(std::uint32_t scope,unsigned width,unsigned height,float radius);

}
