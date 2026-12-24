#include "platform/windows/material/acrylic_background.h"
#include "platform/windows/edition.h"
#include "platform/windows/material/glass_scope.h"

#include <objbase.h>

#include <iostream>

namespace {
using namespace lume::platform::windows;
bool passed = true;
void Check(bool result, const char* message) {
    if (result) return;
    passed = false;
    std::cerr << message << '\n';
}
}

int main() {
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment)) return 1;
    const auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
        37, 46, 96, 96, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) {
        CoUninitialize();
        return 1;
    }

    const auto kind = glass_scope::Weather;
    const auto instance = glass_scope::ForInstance(kind, 2);
    AcrylicSettings settings{0x406080, 50, 0, 0};
    SetAcrylicSettings(kind, &settings);
    Check(AcrylicSettingsFor(instance).color == settings.color, "a widget instance inherits its kind's acrylic settings");

    auto canvas = std::make_unique<WidgetCanvas>();
    const auto dpi = GetDpiForWindow(window);
    const auto paint = [&](float innerRadius = 0,std::uint32_t scope = 0) {
        WidgetBitmap bitmap;
        Check(canvas->Begin(64, 64, dpi), "start acrylic paint");
        PaintAcrylic(*canvas, window, scope ? scope : instance, {0, 0, 64, 64}, 32, nullptr, innerRadius);
        Check(canvas->Finish(bitmap), "finish acrylic paint");
        return bitmap;
    };
    const auto sample = [](const WidgetBitmap& frame, unsigned x, unsigned y) {
        if (frame.pixels.empty()) return 0u;
        return frame.pixels[(frame.height * y / 64) * frame.width + frame.width * x / 64];
    };
    const auto tinted = paint();
    Check(sample(tinted, 32, 32) == 0x7f203040u, "a tinted pane is usable with wallpaper blur disabled");
    Check(sample(tinted, 0, 0) == 0, "acrylic preserves transparent corners");
    const auto ring = paint(16);
    Check(sample(ring, 32, 32) == 0 && sample(ring, 32, 8) > 0, "annular acrylic preserves the center cutout");

    settings = {0x803020, 80, 0, 100};
    SetAcrylicSettings(instance, &settings);
    MSG repaint{};
    Check(PeekMessageW(&repaint, window, LumeAcrylicChangedMessage, LumeAcrylicChangedMessage, PM_REMOVE) != 0,
        "an acrylic setting change requests a repaint for the current window");
    const auto grain = paint();
    Check(sample(grain, 32, 32) >> 24 == 204 && sample(grain, 32, 32) != sample(grain, 28, 32),
        "the instance settings apply the opacity and vary the grain");
    Check(paint().pixels == grain.pixels, "the grain does not flicker between unchanged frames");
    Check(!GetModuleHandleW(L"AyuGlass.dll"), "acrylic does not attach the glass capture module");
    lume::edition::widgets=true;
    lume::edition::widgetAlpha=50;
    lume::edition::blur=0;
    lume::edition::compat=true;
    const auto wallpaperRequests=AcrylicWallpaperRequestsForTest();
    lume::edition::Pane(window,false,false);const auto liquid=paint();
    const auto interior=sample(liquid,32,32), rim=sample(liquid,32,0);
    Check((interior>>24)>0&&(interior>>24)<=30&&sample(liquid,0,0)==0&&rim!=interior,
        "liquid glass has a transparent interior and preserves a distinct rounded edge");
    for(const auto pixel:liquid.pixels){
        const auto alpha=pixel>>24;
        Check(((pixel>>16)&255)<=alpha&&((pixel>>8)&255)<=alpha&&(pixel&255)<=alpha,
            "liquid pixels are premultiplied for desktop composition");
    }
    InvalidateAcrylicWallpaper();
    Check(paint().pixels==liquid.pixels&&AcrylicWallpaperRequestsForTest()==wallpaperRequests,
        "compatibility liquid glass is unaffected by wallpaper invalidation and requests no wallpaper");
    lume::edition::compat=false;
    Check(lume::edition::DrawnGlass(false)&&lume::edition::DrawnGlass(true)&&paint().pixels==liquid.pixels,
        "Windows 11 uses the same transparent liquid and drawn frosted route");
    const auto launchLiquid=paint(0,lume::edition::LaunchpadScope);
    Check((sample(launchLiquid,32,32)>>24)<60,"explicitly selected launchpad liquid does not enter the wallpaper backdrop route");
    const auto preview=RenderTransparentLiquidPreview(instance,64,64,32);
    Check(preview.width==64&&preview.height==64&&(sample(preview,32,32)>>24)<=51&&sample(preview,0,0)==0,
        "liquid preview uses the same translucent rounded pane over its illustrative background");
    Check(AcrylicWallpaperRequestsForTest()==wallpaperRequests,"Win11, launchpad and liquid preview request no wallpaper");
    lume::edition::compat=true;
    lume::edition::Pane(window,false,true);const auto frost=paint();
    lume::edition::Pane(window,true,false);
    const auto half=paint();
    Check(frost.pixels!=liquid.pixels&&half.pixels!=frost.pixels&&half.pixels!=liquid.pixels,"three distinct compatible surfaces");
    const auto halfAlpha=sample(half,32,32)>>24;
    Check(halfAlpha>=101 && halfAlpha<=103,"only the background opacity is scaled by one half");
    lume::edition::widgets=false;
    // The old positive-blur path loaded a static wallpaper. Exercise both OS branches
    // and exactly the low values where its details were visible.
    const std::uint64_t beforeRequests=AcrylicWallpaperRequestsForTest();
    WidgetBitmap win10Frost, win10Acrylic;
    LumeStudioSettings frostStyle=LumeStudioSettingsDefaults;
    frostStyle.frostTint=100;frostStyle.frostBrightness=0;
    for(bool compat:{true,false}){
        lume::edition::compat=compat;
        for(unsigned blur:{1u,6u,25u,60u,100u}){
            frostStyle.frostBlur=static_cast<float>(blur);
            SetCompatibleStudio(instance,&frostStyle);
            lume::edition::Pane(window,false,true);
            const auto glass=paint();
            Check((sample(glass,32,32)>>24)>0&&(sample(glass,32,32)>>24)<80&&sample(glass,0,0)==0,
                  "frosted at every softness value has a translucent center and transparent corners");
            InvalidateAcrylicWallpaper();
            Check(paint().pixels==glass.pixels,"static wallpaper change does not alter frosted glass");
            settings={0x406080,50,blur,100};
            SetAcrylicSettings(instance,&settings);
            lume::edition::Pane(window,true,false);
            const auto acrylic=paint();
            Check((sample(acrylic,32,32)>>24)==127&&sample(acrylic,0,0)==0,
                  "acrylic at every softness value keeps configured translucent alpha");
            InvalidateAcrylicWallpaper();
            Check(paint().pixels==acrylic.pixels,"static wallpaper change does not alter acrylic");
            if(blur==6){
                if(compat){win10Frost=glass;win10Acrylic=acrylic;}
                else Check(glass.pixels==win10Frost.pixels&&acrylic.pixels==win10Acrylic.pixels,
                           "Win10 and Win11 use identical frosted and acrylic pixels");
            }
        }
    }
    const auto smooth=paint();
    settings.blur=1;SetAcrylicSettings(instance,&settings);
    Check(paint().pixels!=smooth.pixels,"texture softness still changes the synthetic grain");
    const auto frostPreview=RenderTransparentFrostedPreview(instance,64,64,32);
    const auto acrylicPreview=RenderTransparentAcrylicPreview(instance,64,64,32);
    Check((sample(frostPreview,32,32)>>24)<80&&(sample(acrylicPreview,32,32)>>24)==127,
          "both illustrative previews use the same translucent pane");
    Check(AcrylicWallpaperRequestsForTest()==beforeRequests&&!GetModuleHandleW(L"AyuGlass.dll"),
          "no wallpaper request or capture module across any selectable material or OS");
    SetCompatibleStudio(instance,nullptr);
    canvas.reset();
    ForgetAcrylicWindow(window);
    SetAcrylicSettings(instance, nullptr);
    SetAcrylicSettings(kind, nullptr);
    DestroyWindow(window);
    CoUninitialize();
    return passed ? 0 : 1;
}
