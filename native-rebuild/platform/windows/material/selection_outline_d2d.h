#pragma once
#include "platform/windows/material/selection_outline.h"
#include <d2d1.h>
#include <algorithm>
#include <cmath>

namespace lume::platform::windows::selection_outline {
// Native clock/calendar render to their existing WIC D2D target. Share the
// visual effect without another window, bitmap, canvas, worker, or timer.
inline void DrawD2D(ID2D1RenderTarget* target,D2D1_RECT_F bounds,float radius,float opacity=.94f,float stroke=1.65f) {
    const auto settings=Get();
    const float width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;
    if(!target||settings.mode==Mode::Off||width<=0||height<=0||
        !std::isfinite(radius)||!std::isfinite(opacity)||!std::isfinite(stroke)||stroke<=0)return;
    radius=std::clamp(radius,0.f,std::min(width,height)*.5f);
    opacity=std::clamp(opacity,0.f,1.f);
    const auto shape=D2D1::RoundedRect(bounds,radius,radius);
    if(settings.mode==Mode::Solid||settings.colorA==settings.colorB){
        ID2D1SolidColorBrush* brush=nullptr;
        if(SUCCEEDED(target->CreateSolidColorBrush(D2D1::ColorF(settings.colorA,opacity),&brush))){
            target->DrawRoundedRectangle(shape,brush,stroke);
            brush->Release();
        }
        return;
    }
    const D2D1_GRADIENT_STOP stops[]{{0,D2D1::ColorF(settings.colorA,opacity)},{1,D2D1::ColorF(settings.colorB,opacity)}};
    ID2D1GradientStopCollection* collection=nullptr;
    if(FAILED(target->CreateGradientStopCollection(stops,2,&collection)))return;
    ID2D1LinearGradientBrush* brush=nullptr;
    if(SUCCEEDED(target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(bounds.left,bounds.bottom),D2D1::Point2F(bounds.right,bounds.top)),collection,&brush))){
        target->DrawRoundedRectangle(shape,brush,stroke);
        brush->Release();
    }
    collection->Release();
}
}
