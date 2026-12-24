#include "platform/windows/edition.h"
#include "platform/windows/material/acrylic_background.h"

#include "platform/windows/material/glass_scope.h"


#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>

namespace lume::platform::windows {
namespace {
constexpr int PaneLimit = 384;

std::uint32_t Bgr(int red, int green, int blue, int alpha = 255) {
    return (static_cast<std::uint32_t>(alpha) << 24) | (static_cast<std::uint32_t>(red) << 16) |
           (static_cast<std::uint32_t>(green) << 8) | static_cast<std::uint32_t>(blue);
}

int Channel(std::uint32_t pixel, unsigned shift) {
    return static_cast<int>((pixel >> shift) & 255);
}

struct PaintInputs { AcrylicSettings settings; std::uint64_t generation = 0; };
bool Same(const AcrylicSettings& left, const AcrylicSettings& right) {
    return left.color == right.color && left.opacity == right.opacity && left.blur == right.blur &&
        left.grain == right.grain && left.liquid==right.liquid;
}

struct FrameKey {
    double x, y, width, height;
    float radius, innerRadius;
    unsigned scale, rasterLimit;
    AcrylicSettings settings;
    std::uint64_t generation;
    bool operator==(const FrameKey& other) const {
        return x == other.x && y == other.y && width == other.width && height == other.height &&
            radius == other.radius && innerRadius == other.innerRadius && scale == other.scale &&
            rasterLimit == other.rasterLimit && Same(settings, other.settings) &&
            generation == other.generation;
    }
};

class AcrylicRuntime final {
public:
    void Studio(std::uint32_t scope,const LumeStudioSettings* settings){
        std::lock_guard<std::mutex> lock(mutex_);
        if(settings)studio_[scope]=*settings;else studio_.erase(scope);
        ++generation_;
        for(const auto& [window,entry]:windows_)if(scope==entry.scope||scope==glass_scope::KindOf(entry.scope))Repaint(window);
    }
    void Set(std::uint32_t scope, const AcrylicSettings* settings) {
        if (!scope) return;
        const AcrylicSettings next = settings ? AcrylicSettings{settings->color & 0xffffff,
            std::min(settings->opacity, 100u), std::min(settings->blur, 100u),
            std::min(settings->grain, 100u)} : AcrylicSettings{};
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = settings_.find(scope);
        if (settings) {
            if (found != settings_.end() && Same(found->second, next)) return;
            settings_[scope] = next;
        } else {
            if (found == settings_.end()) return;
            settings_.erase(found);
        }
        for (const auto& [window, entry] : windows_)
            if (scope == entry.scope || scope == glass_scope::KindOf(entry.scope)) Repaint(window);
    }

    void Forget(HWND window) {
        std::lock_guard<std::mutex> lock(mutex_);
        windows_.erase(window);
    }

    AcrylicSettings LiquidSettings(std::uint32_t scope){
        std::lock_guard<std::mutex> lock(mutex_);return ResolveLiquidSettings(scope);
    }
    AcrylicSettings FrostedSettings(std::uint32_t scope){std::lock_guard<std::mutex> lock(mutex_);return ResolveFrostedSettings(scope);}
    AcrylicSettings Settings(std::uint32_t scope) {
        std::lock_guard<std::mutex> lock(mutex_);
        return ResolveSettings(scope);
    }

    PaintInputs Prepare(HWND window, std::uint32_t scope) {
        PaintInputs inputs;
        std::lock_guard<std::mutex> lock(mutex_);
        windows_[window].scope = scope;
        inputs.settings = ResolveSettings(scope);
        const auto mode=reinterpret_cast<ULONG_PTR>(GetPropW(window,edition::SurfaceKey));
        if (scope == edition::LaunchpadScope && mode!=2) {
            inputs.settings = AcrylicSettings{0x11283fu, 42, edition::blur.load(), 8};
        } else if(mode==1){
            inputs.settings=ResolveFrostedSettings(scope);
        } else if(mode==2){
            inputs.settings=ResolveLiquidSettings(scope);
        }
        inputs.generation = generation_;
        // Windows composes the actual desktop behind this premultiplied pane.
        return inputs;
    }

    std::shared_ptr<const WidgetBitmap> Previous(HWND window, const FrameKey& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = windows_.find(window);
        if (found != windows_.end() && found->second.image && found->second.key == key) return found->second.image;
        return {};
    }

    void Remember(HWND window, const FrameKey& key, const std::shared_ptr<const WidgetBitmap>& pixels) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = windows_.find(window);
        if (found != windows_.end()) {
            found->second.key = key;
            found->second.image = pixels;
        }
    }

private:
    AcrylicSettings ResolveFrostedSettings(std::uint32_t scope) const {
        auto it=studio_.find(scope);if(it==studio_.end())it=studio_.find(glass_scope::KindOf(scope));
        const auto optical=it==studio_.end()?LumeStudioSettingsDefaults:it->second;
        const unsigned base=static_cast<unsigned>(std::clamp(optical.frostBrightness*2.35f,0.f,235.f));
        return AcrylicSettings{(base<<16)|((base+9)<<8)|(base+20),
            static_cast<unsigned>(std::clamp(72.f-.62f*optical.frostTint,5.f,90.f)),
            static_cast<unsigned>(optical.frostBlur),24};
    }
    AcrylicSettings ResolveLiquidSettings(std::uint32_t scope) const {
        auto it=studio_.find(scope);if(it==studio_.end())it=studio_.find(glass_scope::KindOf(scope));
        const auto optical=it==studio_.end()?LumeStudioSettingsDefaults:it->second;
        return AcrylicSettings{(static_cast<unsigned>(optical.tintRed)<<16)|(static_cast<unsigned>(optical.tintGreen)<<8)|static_cast<unsigned>(optical.tintBlue),
            static_cast<unsigned>(std::clamp(3.f+optical.tintAlpha*17,3.f,20.f)),0,0,true,optical};
    }
    AcrylicSettings ResolveSettings(std::uint32_t scope) const {
        auto found = settings_.find(scope);
        if (found == settings_.end()) found = settings_.find(glass_scope::KindOf(scope));
        return found != settings_.end() ? found->second : AcrylicSettings{};
    }

    struct Window {
        std::uint32_t scope = 0;
        FrameKey key{};
        std::shared_ptr<const WidgetBitmap> image;
    };
    static void Repaint(HWND window) { PostMessageW(window, LumeAcrylicChangedMessage, 0, 0); }
    std::mutex mutex_;
    std::map<HWND, Window> windows_;
    std::map<std::uint32_t,LumeStudioSettings> studio_;
    std::map<std::uint32_t, AcrylicSettings> settings_;
    std::uint64_t generation_ = 0;
};

AcrylicRuntime& Runtime() {
    static AcrylicRuntime runtime;
    return runtime;
}

WidgetBitmap DrawPane(const FrameKey& key) {
    auto frame = WidgetBitmap{};
    const auto scale = std::min(1.0, key.rasterLimit / std::max(key.width, key.height));
    frame.width = std::max(1u, static_cast<unsigned>(std::lround(key.width * scale)));
    frame.height = std::max(1u, static_cast<unsigned>(std::lround(key.height * scale)));
    frame.pixels.resize(static_cast<std::size_t>(frame.width) * frame.height);
    const auto tint = key.settings.color;
    const auto tintStrength = static_cast<int>(key.settings.opacity);
    const auto tintAlpha = std::max(1, tintStrength * 255 / 100);  // Keep the pane hit-testable at zero.
    // Soften the pane's own deterministic texture, not the desktop pixels.
    const int softenedGrain=static_cast<int>(key.settings.grain*(100u-key.settings.blur)/100u);
    const double halfWidth = key.width / 2, halfHeight = key.height / 2;
    const double radius = std::clamp<double>(key.radius * key.scale / 96.0, 0, std::min(halfWidth, halfHeight));
    const double cutout = std::clamp<double>(key.innerRadius * key.scale / 96.0, 0, radius);
    for (unsigned y = 0; y < frame.height; ++y) {
        const double localY = (y + .5) * key.height / frame.height;
        const double dy = std::abs(localY - halfHeight) - (halfHeight - radius);
        for (unsigned x = 0; x < frame.width; ++x) {
            const double localX = (x + .5) * key.width / frame.width;
            const double dx = std::abs(localX - halfWidth) - (halfWidth - radius);
            double distance = std::hypot(std::max(dx, 0.0), std::max(dy, 0.0)) +
                std::min(std::max(dx, dy), 0.0) - radius;
            if (cutout > 0) distance = std::max(distance, cutout - std::hypot(localX - halfWidth, localY - halfHeight));
            const double coverage = std::clamp(.5 - distance * scale, 0.0, 1.0);
            if (coverage <= 0) continue;
            int rim=0;double dispersion=0;
            if(key.settings.liquid){
                const auto& o=key.settings.optics;
                const double band=std::max(2.,double(o.refThickness));
                const double t=std::clamp(1.+distance/band,0.,1.);
                const double nx=(localX-halfWidth)/halfWidth,ny=(localY-halfHeight)/halfHeight;
                dispersion=o.refDispersion*t*.32;
                const double angle=o.glareAngle*.01745329252;
                const double light=std::clamp((nx*std::sin(angle)-ny*std::cos(angle))*.5+.5,0.,1.);
                rim=static_cast<int>(t*t*(o.glareFactor*(.18+light*.72)+o.fresnelFactor*.6)-
                    o.darkEdgeFactor*t*(1.-t)*2.5);
            }
            // A deterministic grayscale grain keeps the texture still while dragging.
            auto seed = (x + 23) * 0x45d9f3bu ^ (y + 57) * 0x9e3779b9u;
            seed = (seed ^ (seed >> 16)) * 0x45d9f3bu;
            const int grain = (static_cast<int>(seed >> 25) - 64) * softenedGrain / 320;
            const int highlight = distance >= -1.5 && key.settings.opacity > 0 ?
                static_cast<int>(std::lround(15 * (1.0 - localY / key.height))) : 0;
            const int edgeAlpha=key.settings.liquid?std::clamp(std::abs(rim),0,44):0;
            const int alpha=static_cast<int>(std::lround(coverage*(tintAlpha+edgeAlpha)));
            const auto channel = [&](unsigned offset) {
                const int color = Channel(tint,offset);
                return (std::clamp(color + grain + highlight + rim + static_cast<int>((offset==16?1.:offset==0?-1.:0.)*dispersion), 0, 255) * alpha + 127) / 255;
            };
            frame.pixels[static_cast<std::size_t>(y) * frame.width + x] = Bgr(channel(16), channel(8), channel(0), alpha);
        }
    }
    return frame;
}
}  // namespace

void SetCompatibleStudio(std::uint32_t scope,const LumeStudioSettings* style){ Runtime().Studio(scope,style); }
void SetAcrylicSettings(std::uint32_t scope, const AcrylicSettings* settings) {
    Runtime().Set(scope, settings);
}

AcrylicSettings AcrylicSettingsFor(std::uint32_t scope) { return Runtime().Settings(scope); }
std::uint64_t AcrylicWallpaperRequestsForTest(){return 0;} // no desktop image reader or worker remains

void PaintAcrylic(WidgetCanvas& canvas, HWND window, std::uint32_t scope,
    WidgetRect bounds, float radius, const POINT*, float innerRadius,
    unsigned dpiOverride, unsigned rasterLimit) {
    if (!window || !std::isfinite(bounds.x) || !std::isfinite(bounds.y) || !std::isfinite(radius) ||
        !std::isfinite(innerRadius) || !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width <= 0 || bounds.height <= 0) return;
    const unsigned dpi = dpiOverride ? dpiOverride : GetDpiForWindow(window);
    const double scale = (dpi ? dpi : 96) / 96.0;
    const double width = bounds.width * scale, height = bounds.height * scale;
    auto& runtime = Runtime();
    const auto inputs = runtime.Prepare(window, scope);
    const auto effectiveRasterLimit = rasterLimit ? std::clamp(rasterLimit, 1u, 8192u) : PaneLimit;
    const FrameKey key{0, 0, width, height, radius, innerRadius, dpi ? dpi : 96,
        effectiveRasterLimit, inputs.settings, inputs.generation};
    auto image = runtime.Previous(window, key);
    if (!image) {
        try {
            image = std::make_shared<WidgetBitmap>(DrawPane(key));
            runtime.Remember(window, key, image);
        } catch (...) {}
    }
    const float paneAlpha = scope == edition::LaunchpadScope ? edition::launchAlpha.load()/100.f :
        edition::widgets.load() ? edition::widgetAlpha.load()/100.f : 1.f;
    if (!image || !canvas.ImageFrame(image, bounds, paneAlpha)) {
        const float alpha = std::max(1.f / 255.f, paneAlpha * key.settings.opacity / 100.f);
        if (innerRadius > 0) canvas.AnnularSector(bounds.x + bounds.width / 2, bounds.y + bounds.height / 2,
            innerRadius, radius, 0, 359.999f, key.settings.color, alpha);
        else canvas.Rounded(bounds, radius, key.settings.color, alpha);
    }
}

void ForgetAcrylicWindow(HWND window) { if (window) Runtime().Forget(window); }
void InvalidateAcrylicWallpaper() {} // material does not depend on the wallpaper

// Preview panes use the identical compositing path, over the supplied illustrative scene.
WidgetBitmap RenderTransparentLiquidPreview(std::uint32_t scope,unsigned width,unsigned height,float radius){
    if(!width||!height||width>1024||height>1024||!std::isfinite(radius))return {};
    try{return DrawPane({0,0,static_cast<double>(width),static_cast<double>(height),radius,0,96,1024,
        Runtime().LiquidSettings(scope),0});}catch(...){return {};}
}
WidgetBitmap RenderTransparentFrostedPreview(std::uint32_t scope,unsigned width,unsigned height,float radius){
    if(!width||!height||width>1024||height>1024||!std::isfinite(radius))return {};
    try{return DrawPane({0,0,static_cast<double>(width),static_cast<double>(height),radius,0,96,1024,
        Runtime().FrostedSettings(scope),0});}catch(...){return {};}
}
WidgetBitmap RenderTransparentAcrylicPreview(std::uint32_t scope,unsigned width,unsigned height,float radius){
    if(!width||!height||width>1024||height>1024||!std::isfinite(radius))return {};
    try{return DrawPane({0,0,static_cast<double>(width),static_cast<double>(height),radius,0,96,1024,
        Runtime().Settings(scope),0});}catch(...){return {};}
}
}
