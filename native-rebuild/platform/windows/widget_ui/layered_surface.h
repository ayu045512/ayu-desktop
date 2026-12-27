#pragma once

#include "platform/windows/material/widget_material_runtime.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/widget_ui/legacy_visual_bridge.h"
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace lume::platform::windows {

// Shared transparent-surface presenter for native overlays. It is deliberately
// independent of Dock state or layout so other desktop surfaces can reuse it.
class LayeredSurface final {
public:
    LayeredSurface() = default;
    LayeredSurface(const LayeredSurface&) = delete;
    LayeredSurface& operator=(const LayeredSurface&) = delete;
    ~LayeredSurface() { Release(); }
    template<class Bitmap> bool Upload(const Bitmap& bitmap) {
        return Upload(bitmap,bitmap.width,bitmap.height);
    }
    template<class Bitmap> bool Upload(const Bitmap& bitmap,unsigned liveWidth,unsigned liveHeight) {
        if (!dc_ || width_ != bitmap.width || height_ != bitmap.height) {
            ReleasePixels();
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = static_cast<LONG>(bitmap.width);
            info.bmiHeader.biHeight = -static_cast<LONG>(bitmap.height);
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            dc_ = CreateCompatibleDC(nullptr);
            dib_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels_, nullptr, 0);
            if (!dc_ || !dib_ || !pixels_) { ReleasePixels(); return false; }
            original_ = SelectObject(dc_, dib_);
            width_ = bitmap.width;
            height_ = bitmap.height;
        }
        liveWidth=std::min(liveWidth,bitmap.width);liveHeight=std::min(liveHeight,bitmap.height);
        if (liveWidth==bitmap.width&&liveHeight==bitmap.height) {
            std::memcpy(pixels_, bitmap.pixels.data(), bitmap.pixels.size() * 4);
        } else {
            auto* destination=static_cast<std::byte*>(pixels_);
            const auto* source=reinterpret_cast<const std::byte*>(bitmap.pixels.data());
            const auto rowBytes=static_cast<std::size_t>(liveWidth)*4;
            const auto stride=static_cast<std::size_t>(bitmap.width)*4;
            for(unsigned row=0;row<liveHeight;++row)
                std::memcpy(destination+static_cast<std::size_t>(row)*stride,
                            source+static_cast<std::size_t>(row)*stride,rowBytes);
        }
        return true;
    }
    bool Compose(HWND window, POINT position, SIZE size, POINT source = {}, BYTE opacity = 255) {
        if (!dc_) return false;
        size.cx = std::clamp(size.cx, 1L, static_cast<LONG>(width_) - source.x);
        size.cy = std::clamp(size.cy, 1L, static_cast<LONG>(height_) - source.y);
        return PresentLayer(window,&position,size,source,opacity);
    }
    template<class Bitmap> bool Present(HWND window, const Bitmap& bitmap, const POINT* position = nullptr,
                 BYTE opacity = 255) {
        if (!Upload(bitmap)) return false;
        SIZE size{static_cast<LONG>(width_), static_cast<LONG>(height_)};
        POINT source{};
        return PresentLayer(window,position,size,source,opacity);
    }
    unsigned Width() const { return width_; }
    unsigned Height() const { return height_; }
    // Used only by the opt-in legacy visual bridge. A stalled or stopped
    // renderer can immediately recover the original cached frame on its own
    // input HWND without changing that window's placement or hit policy.
    static void RestoreLegacyVisuals(){
        const auto surfaces=legacySurfaces_;
        for(auto* surface:surfaces)if(surface)surface->RestoreOriginal();
    }
    static void RestoreLegacyVisualFor(HWND owner){for(auto* surface:legacySurfaces_)if(surface&&surface->lastOwner_==owner)surface->RestoreOriginal();}
    static void RefreshLegacyVisuals(){
        const auto surfaces=legacySurfaces_;
        for(auto* surface:surfaces)if(surface&&!surface->maskActive_&&surface->lastOwner_&&surface->dc_&&IsWindow(surface->lastOwner_)&&IsWindowVisible(surface->lastOwner_)&&legacyVisualSink&&legacyVisualSink->NeedsActivation(surface->lastOwner_))
            surface->PresentLayer(surface->lastOwner_,nullptr,surface->lastSize_,surface->lastSource_,surface->lastOpacity_);
    }
    static void RefreshLegacyMasks(){
        const auto surfaces=legacySurfaces_;
        for(auto* surface:surfaces)if(surface&&surface->maskActive_&&surface->lastOwner_&&
            legacyVisualSink&&legacyVisualSink->ClipPending(surface->lastOwner_)&&IsWindow(surface->lastOwner_)){
            RECT r{};if(!GetWindowRect(surface->lastOwner_,&r)||
                !surface->ApplyLegacyMask(surface->lastOwner_,nullptr,{r.left,r.top},surface->lastSize_,surface->lastSource_,surface->lastOpacity_)){
                legacyVisualSink->Disable(surface->lastOwner_);surface->RestoreOriginal();
            }
        }
    }
    void Release() {
        if(lastOwner_&&legacyVisualSink)legacyVisualSink->Disable(lastOwner_);
        if(lastOwner_)legacySurfaces_.erase(std::remove(legacySurfaces_.begin(),legacySurfaces_.end(),this),legacySurfaces_.end());
        if(lastOwner_)RemovePropW(lastOwner_,L"AyuDesktopLegacyMaskActive");lastOwner_=nullptr;maskActive_=false;
        ReleasePixels();ReleaseMask();
    }
private:
    void ReleasePixels(){
        if(dc_){if(original_)SelectObject(dc_,original_);DeleteDC(dc_);}
        if(dib_)DeleteObject(dib_);dc_=nullptr;dib_=nullptr;original_=nullptr;pixels_=nullptr;width_=height_=0;
    }
    void ReleaseMask(){
        if(maskDc_){if(maskOld_)SelectObject(maskDc_,maskOld_);DeleteDC(maskDc_);}
        if(maskDib_)DeleteObject(maskDib_);maskDc_=nullptr;maskDib_=nullptr;maskOld_=nullptr;maskPixels_=nullptr;maskWidth_=maskHeight_=0;
    }
    bool Mask(unsigned w,unsigned h){
        if(maskDc_&&maskWidth_==w&&maskHeight_==h)return true;ReleaseMask();
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=static_cast<LONG>(w);
        info.bmiHeader.biHeight=-static_cast<LONG>(h);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        maskDc_=CreateCompatibleDC(nullptr);maskDib_=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&maskPixels_,nullptr,0);
        if(!maskDc_||!maskDib_||!maskPixels_){ReleaseMask();return false;}maskOld_=SelectObject(maskDc_,maskDib_);maskWidth_=w;maskHeight_=h;return true;
    }
    bool Raw(HWND window,const POINT* position,SIZE size,POINT source,BYTE opacity){
        BLENDFUNCTION blend{AC_SRC_OVER,0,opacity,AC_SRC_ALPHA};POINT at=position?*position:POINT{};
        return UpdateLayeredWindow(window,nullptr,position?&at:nullptr,&size,dc_,&source,0,&blend,ULW_ALPHA)!=FALSE;
    }
    void RestoreOriginal(){
        if(maskActive_&&lastOwner_&&dc_&&IsWindow(lastOwner_))Raw(lastOwner_,nullptr,lastSize_,lastSource_,lastOpacity_);
        if(lastOwner_)RemovePropW(lastOwner_,L"AyuDesktopLegacyMaskActive");maskActive_=false;
    }
    bool ApplyLegacyMask(HWND window,const POINT* position,POINT at,SIZE size,POINT source,BYTE opacity){
        if(!legacyVisualSink||!pixels_||source.x<0||source.y<0||size.cx<=0||size.cy<=0||
            static_cast<unsigned>(source.x+size.cx)>width_||static_cast<unsigned>(source.y+size.cy)>height_||
            !Mask(static_cast<unsigned>(size.cx),static_cast<unsigned>(size.cy)))return false;
        std::vector<uint8_t> clip;
        const auto sequence=legacyVisualSink->ReadClip(window,at,size,clip);
        auto* out=static_cast<std::uint32_t*>(maskPixels_);
        const auto* pixels=static_cast<const std::uint32_t*>(pixels_);
        for(LONG y=0;y<size.cy;++y)for(LONG x=0;x<size.cx;++x){
            const auto i=static_cast<size_t>(y)*size.cx+x;
            const auto pixel=pixels[static_cast<size_t>(source.y+y)*width_+source.x+x];
            const bool clipped=i/8<clip.size()&&((clip[i/8]>>(i%8))&1u);
            out[i]=!clipped&&(((pixel>>24)*opacity+127u)/255u)?0x01010101u:0u;
        }
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};POINT zero{},dest=at;
        if(!UpdateLayeredWindow(window,nullptr,position?&dest:nullptr,&size,maskDc_,&zero,0,&blend,ULW_ALPHA))return false;
        maskActive_=true;SetPropW(window,L"AyuDesktopLegacyMaskActive",reinterpret_cast<HANDLE>(1));
        if(sequence)legacyVisualSink->AckClip(window,sequence);
        return true;
    }
    bool PresentLayer(HWND window,const POINT* position,SIZE size,POINT source,BYTE opacity){
        if(legacyVisualSink&&legacyVisualSink->Eligible(window)&&pixels_&&size.cx>0&&size.cy>0&&source.x>=0&&source.y>=0&&
            static_cast<unsigned>(source.x+size.cx)<=width_&&static_cast<unsigned>(source.y+size.cy)<=height_){
            lastOwner_=window;lastSize_=size;lastSource_=source;lastOpacity_=opacity;
            if(std::find(legacySurfaces_.begin(),legacySurfaces_.end(),this)==legacySurfaces_.end())legacySurfaces_.push_back(this);
            RECT bounds{};GetWindowRect(window,&bounds);const POINT at=position?*position:POINT{bounds.left,bounds.top};
            const bool mirrored=legacyVisualSink->Present({window,static_cast<const std::uint32_t*>(pixels_),width_,source,at,size,opacity});
            if(mirrored){
                if(ApplyLegacyMask(window,position,at,size,source,opacity))return true;
                legacyVisualSink->Disable(window);
            }
        }
        if(maskActive_&&lastOwner_){
            if(legacyVisualSink&&!legacyVisualSink->Eligible(window))legacyVisualSink->Disable(window);
            RemovePropW(lastOwner_,L"AyuDesktopLegacyMaskActive");
        }
        maskActive_=false;return Raw(window,position,size,source,opacity);
    }
    inline static thread_local std::vector<LayeredSurface*> legacySurfaces_;
    HWND lastOwner_=nullptr;SIZE lastSize_{};POINT lastSource_{};BYTE lastOpacity_=255;bool maskActive_=false;
    HDC maskDc_=nullptr;HBITMAP maskDib_=nullptr;HGDIOBJ maskOld_=nullptr;void* maskPixels_=nullptr;unsigned maskWidth_=0,maskHeight_=0;
    HDC dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ original_ = nullptr;
    void* pixels_ = nullptr;
    unsigned width_ = 0;
    unsigned height_ = 0;
};

inline void SubmitMaterial(WidgetMaterialRuntime& material,
                           const LumeMaterialParameters& parameters,
                           LumeMaterialParameters& last) {
    if (material.State() == WidgetMaterialState::Detached) {
        material.Attach(parameters);
        last = parameters;
        return;
    }
    if (std::memcmp(&parameters, &last, sizeof(parameters)) == 0) return;
    material.Update(parameters);
    last = parameters;
}

inline void MaterialContact(HWND window, float width, float height, unsigned dpi,
                            float& x, float& y) {
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(window, &cursor);
    const float px = static_cast<float>(cursor.x) * 96 / dpi;
    const float py = static_cast<float>(cursor.y) * 96 / dpi;
    if (px < 0 || py < 0 || px >= width || py >= height) {
        x = -.62f; y = -.85f; return;
    }
    x = px / (width > 1 ? width : 1) * 2 - 1;
    y = py / (height > 1 ? height : 1) * 2 - 1;
}

}  // namespace lume::platform::windows
