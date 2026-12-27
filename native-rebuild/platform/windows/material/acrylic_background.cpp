#include "platform/windows/edition.h"
#include "platform/windows/material/acrylic_background.h"

#include "platform/windows/material/glass_scope.h"
#include "platform/windows/material/studio-shape.h"


#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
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
        left.grain == right.grain && left.liquid==right.liquid && left.diffuse==right.diffuse;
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
        for(const auto& [window,entry]:windows_)if(scope==entry.scope||scope==glass_scope::KindOf(entry.scope)||(scope==glass_scope::Dock&&entry.scope==edition::LaunchpadScope))Repaint(window);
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
            if (scope == entry.scope || scope == glass_scope::KindOf(entry.scope) || (scope==glass_scope::Dock&&entry.scope==edition::LaunchpadScope)) Repaint(window);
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
        const auto dockStudio=studio_.find(glass_scope::Dock);
        if(scope==edition::LaunchpadScope&&dockStudio!=studio_.end()&&dockStudio->second.themeTintEnabled) {
            // The launchpad is a Dock material surface. Explicit themes opt in
            // to the Dock palette; the old edition-specific colour is retained
            // until that opt-in, as are existing launchpad behavior and layout.
            inputs.settings=mode==1?ResolveFrostedSettings(glass_scope::Dock):mode==2?ResolveLiquidSettings(glass_scope::Dock):ResolveSettings(glass_scope::Dock);
        } else if (scope == edition::LaunchpadScope && mode!=2) {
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
        if(optical.blurGlassEnabled) {
            // Compatibility glass is genuinely distinct: a softly diffuse
            // translucent veil with separate colour/brightness/opacity and
            // no grain. Windows composites the live desktop behind it; it
            // never samples the screen or static wallpaper.
            const float light=.45f+optical.blurGlassBrightness*.0095f;
            const auto channel=[&](float value){return static_cast<unsigned>(std::round(std::clamp(value*light,0.f,255.f)));};
            const auto color=(channel(optical.blurGlassRed)<<16)|(channel(optical.blurGlassGreen)<<8)|channel(optical.blurGlassBlue);
            return AcrylicSettings{color,static_cast<unsigned>(std::round(100.f*optical.blurGlassOpacity)),static_cast<unsigned>(optical.blurGlassSoftness),0,false,optical,true};
        }
        if(optical.themeTintEnabled) {
            const float brightness=optical.frostBrightness/50.f;
            const auto channel=[&](float value){return static_cast<unsigned>(std::round(std::clamp(value*brightness,0.f,255.f)));};
            const auto color=(channel(optical.tintRed)<<16)|(channel(optical.tintGreen)<<8)|channel(optical.tintBlue);
            const float alpha=std::clamp(optical.themeOpacity*(100.f-optical.frostTint)/30.f,0.f,1.f);
            return AcrylicSettings{color,static_cast<unsigned>(std::round(100.f*alpha)),static_cast<unsigned>(optical.frostBlur),24,false,optical};
        }
        const unsigned base=static_cast<unsigned>(std::clamp(optical.frostBrightness*2.35f,0.f,235.f));
        return AcrylicSettings{(base<<16)|((base+9)<<8)|(base+20),
            static_cast<unsigned>(std::clamp(72.f-.62f*optical.frostTint,5.f,90.f)),
            static_cast<unsigned>(optical.frostBlur),24};
    }
    AcrylicSettings ResolveLiquidSettings(std::uint32_t scope) const {
        auto it=studio_.find(scope);if(it==studio_.end())it=studio_.find(glass_scope::KindOf(scope));
        const auto optical=it==studio_.end()?LumeStudioSettingsDefaults:it->second;
        const auto style=lume_studio_shape::Sanitized(optical);
        // Preserve a preset's original alpha at its legacy .84 tint setting,
        // while allowing the tint control to reach fully transparent/opaque.
        const float strength=style.tintAlpha;
        const float opacity=style.themeTintEnabled?
            (strength<=.84f?style.themeOpacity*strength/.84f:style.themeOpacity+(1.f-style.themeOpacity)*(strength-.84f)/.16f):
            (.03f+.97f*strength);
        return AcrylicSettings{(static_cast<unsigned>(style.tintRed)<<16)|(static_cast<unsigned>(style.tintGreen)<<8)|static_cast<unsigned>(style.tintBlue),
            static_cast<unsigned>(std::round(100.f*std::clamp(opacity,0.f,1.f))),0,0,true,style};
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

// The compatibility renderer has no backdrop texture. It lights the actual
// translucent material using an analytic, bounded signed-distance contour.
// Every exposed control changes a real premultiplied pixel, not a dummy UI
// state. Refraction index and background gap are intentionally not sampled.
double RoundedDistance(double x,double y,double halfWidth,double halfHeight,double radius,double cutout) {
    const double dx=std::abs(x)-(halfWidth-radius),dy=std::abs(y)-(halfHeight-radius);
    const double outer=dx>0&&dy>0?std::hypot(dx,dy):std::max(dx,dy);
    double d=outer-radius;
    if(cutout>0)d=std::max(d,cutout-std::hypot(x,y));
    return d;
}
double Smooth01(double value) {
    const double t=std::clamp(value,0.,1.);return t*t*(3.-2.*t);
}
struct LiquidLighting {
    double shade=0,dispersion=0,alpha=0;
};
struct LiquidProfile {
    LumeStudioSettings o;
    double dpi,halfWidth,halfHeight,radius,cutout;
    double angleSin,angleCos,softness,edgeSoftness,thickness,glareWidth,fresnelWidth,shadowWidth;
    // Smooth profile tables are generated once per changed pane, not once
    // per pixel. The cached pane can be reused throughout animation/movement;
    // the high-resolution Dock path remains bounded and avoids trig/pow/exp.
    static constexpr size_t Steps=256;
    using Curve=std::array<float,Steps+1>;
    Curve angular{},glareCurve{},fresnelCurve{},darkCurve{},shadowCurve{};
    static double Read(const Curve& curve,double value){
        const double scaled=std::clamp(value,0.,1.)*Steps;
        const size_t i=std::min(Steps-1,static_cast<size_t>(scaled));
        return curve[i]+(curve[i+1]-curve[i])*(scaled-i);
    }
    LiquidProfile(const LumeStudioSettings& settings,double scale,double hw,double hh,double r,double inner):
        o(lume_studio_shape::Sanitized(settings)),dpi(scale),halfWidth(hw),halfHeight(hh),radius(r),cutout(inner),
        angleSin(std::sin(o.glareAngle*.017453292519943295)),angleCos(std::cos(o.glareAngle*.017453292519943295)),
        softness((o.blurRadius-1.)*.12),edgeSoftness(o.blurEdge?1.25+softness*.38:0.),
        thickness(std::max(1.,double(o.refThickness))+edgeSoftness),
        glareWidth(.7+o.refThickness*(.15+.85*o.glareRange/100.)+softness*.72+edgeSoftness),
        fresnelWidth(.65+o.refThickness*(.12+.88*o.fresnelRange/100.)+softness*.38+edgeSoftness),
        shadowWidth(std::max(2.,double(o.shadowExpand))) {
        for(size_t i=0;i<=Steps;++i){
            const double t=static_cast<double>(i)/Steps;
            angular[i]=static_cast<float>(std::pow(t,.35+o.glareConvergence*.042));
            glareCurve[i]=static_cast<float>(std::pow(1.-t,.55+o.glareHardness*.044));
            fresnelCurve[i]=static_cast<float>(std::pow(1.-t,.6+o.fresnelHardness*.042));
            darkCurve[i]=static_cast<float>(std::pow(1.-t,.3+o.darkEdgeFade*.038));
            shadowCurve[i]=static_cast<float>(std::exp(-12.*t));
        }
    }
    LiquidLighting At(double x,double y,double distance) const {
        const double depth=std::max(0.,-distance/dpi);
        const double nx=x/std::max(1.,halfWidth),ny=y/std::max(1.,halfHeight);
        const double norm=std::max(.001,std::sqrt(nx*nx+ny*ny));
        double facing=std::clamp((nx*angleSin-ny*angleCos)/norm,-1.,1.);
        // The same curve responds around the annular cutout as at the outer edge.
        if(cutout>0&&std::hypot(x,y)-cutout<std::min(halfWidth-std::abs(x),halfHeight-std::abs(y)))facing=-facing;
        const double direction=.08+.92*(facing>=0?Read(angular,facing):o.glareOppositeFactor*.01*Read(angular,-facing));
        const double glareFall=Read(glareCurve,depth/glareWidth);
        const double glare=glareFall*direction*o.glareFactor*.66/(1.+softness*.02);
        const double fresnelFall=Read(fresnelCurve,depth/fresnelWidth);
        const double fresnel=fresnelFall*o.fresnelFactor*.6;
        const double edge=std::max(0.,1.-depth/thickness);
        const double dispersion=edge*edge*o.refDispersion*.7*(.25+.75*facing);
        // A distinct inner dark contour: width in DIP, angular coverage,
        // fade exponent, softness and lighting mixture all act independently.
        const double darkWidth=o.darkEdgeWidth;
        const double darkSoft=.35+o.darkEdgeSoftness+edgeSoftness*.5;
        const double coverage=o.darkEdgeRange<=0?0.:Smooth01((o.darkEdgeRange*.02-(facing+1.)+darkSoft*.03)/std::max(.04,darkSoft*.15));
        const double contour=darkWidth>0?Read(darkCurve,depth/(darkWidth+darkSoft))*coverage:0.;
        const double dark=contour*o.darkEdgeFactor*.72*(1.-o.darkEdgeLighting*.0075*(facing*.5+.5));
        // Window bounds never expand or darken ordinary desktop/background
        // pixels: the shadow is a directional *inner* material shadow.
        const double shifted=RoundedDistance(x-o.shadowX*dpi,y+o.shadowY*dpi,halfWidth,halfHeight,radius,cutout);
        const double shadowDepth=std::max(0.,-shifted/dpi);
        const double shadow=o.shadowFactor*.43*Read(shadowCurve,shadowDepth/(shadowWidth*.33*12.));
        const double alpha=std::min(44.,(glare+fresnel)*.34+dark*.20+shadow*.18);
        return {glare+fresnel-dark-shadow,dispersion,alpha};
    }
};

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
    std::optional<LiquidProfile> liquid;
    if(key.settings.liquid)liquid.emplace(key.settings.optics,key.scale/96.,halfWidth,halfHeight,radius,cutout);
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
            const auto lighting=liquid?liquid->At(localX-halfWidth,localY-halfHeight,distance):LiquidLighting{};
            // A deterministic grayscale grain keeps the texture still while dragging.
            auto seed = (x + 23) * 0x45d9f3bu ^ (y + 57) * 0x9e3779b9u;
            seed = (seed ^ (seed >> 16)) * 0x45d9f3bu;
            const int grain = (static_cast<int>(seed >> 25) - 64) * softenedGrain / 320;
            const double diffuseSoftness=key.settings.blur/100.;
            const double diffuseHaze=key.settings.diffuse?(1.-localY/key.height)*18.*diffuseSoftness-8.*(1.-diffuseSoftness):0.;
            const int highlight = distance >= -1.5 && key.settings.opacity > 0 ?
                static_cast<int>(std::lround(15 * (1.0 - localY / key.height))) : 0;
            const int edgeAlpha=key.settings.liquid?static_cast<int>(lighting.alpha*(key.settings.optics.themeTintEnabled?std::max(.14f,key.settings.optics.themeOpacity):1.f)):0;
            const int diffuseRim=key.settings.diffuse?static_cast<int>(std::round(std::exp(-std::abs(distance)/(.9+diffuseSoftness*2.6))*12.*key.settings.opacity/100.)):0;
            const int alpha=std::clamp(static_cast<int>(std::lround(coverage*(tintAlpha+edgeAlpha+diffuseRim))),0,255);
            const auto channel = [&](unsigned offset) {
                const int color = Channel(tint,offset);
                return (std::clamp(color + grain + highlight + static_cast<int>(std::lround(lighting.shade)) + static_cast<int>(diffuseHaze) + static_cast<int>(std::lround((offset==16?1.:offset==0?-1.:0.)*lighting.dispersion)), 0, 255) * alpha + 127) / 255;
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
