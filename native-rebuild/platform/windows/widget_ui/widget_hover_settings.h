#pragma once
#include "platform/windows/material/glass_scope.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <algorithm>

namespace lume::platform::windows::widget_hover {
// Relative amplitude: 100 is the established style, 0 disables its size
// change. Duration is milliseconds; 144 preserves the old interpolation.
struct Settings {
    uint32_t whole=100,item=100,duration=144;
    bool operator==(const Settings& other)const{return whole==other.whole&&item==other.item&&duration==other.duration;}
};
inline constexpr bool HasWhole(uint32_t scope){
    using namespace glass_scope;
    switch(KindOf(scope)){
        case DynamicIsland:case Calendar:case Notes:case Organizer:case Music:case Weather:case Almanac:
        case Performance:case TodayTodo:case Clock:case Pomodoro:case Countdown:case Moments:
        case CanvasRing:case CanvasSystem:case CanvasSteam:case CanvasContainer:case CanvasGameCover:return true;
        default:return false;
    }
}
inline constexpr bool HasItem(uint32_t scope){
    using namespace glass_scope;
    switch(KindOf(scope)){
        case Dock:case Organizer:case Radial:case CanvasRing:case CanvasSystem:case CanvasSteam:case CanvasContainer:case CanvasGameCover:return true;
        default:return false;
    }
}
inline constexpr bool HasDuration(uint32_t scope){return HasWhole(scope)||HasItem(scope)||glass_scope::KindOf(scope)==glass_scope::DynamicIsland;}
inline constexpr Settings Default(uint32_t scope){
    const auto kind=glass_scope::KindOf(scope);
    return {kind==glass_scope::Organizer?40u:(kind==glass_scope::CanvasSteam||kind==glass_scope::CanvasSystem)?0u:100u,kind==glass_scope::Radial?0u:100u,144u};
}
inline constexpr bool Valid(Settings s){return s.whole<=100&&s.item<=100&&s.duration>=80&&s.duration<=300;}
inline std::array<std::atomic<uint32_t>,512> settings{};
inline void Set(uint32_t scope,const Settings* value){
    if(scope==0||scope>=settings.size())return;
    const uint32_t code=value&&Valid(*value)?1u+value->whole+(value->item<<7)+(value->duration<<14):0u;
    settings[scope].store(code,std::memory_order_relaxed);
}
inline Settings Get(uint32_t scope){
    if(scope>=settings.size())return Default(scope);
    const uint32_t packed=settings[scope].load(std::memory_order_relaxed);
    if(!packed)return Default(scope);
    const auto v=packed-1u;return {v&127u,(v>>7)&127u,v>>14};
}
inline void Clear(){for(auto& entry:settings)entry.store(0,std::memory_order_relaxed);}
inline float WholeIdle(uint32_t scope){return 1.f-.06f*static_cast<float>(Get(scope).whole)/100.f;}
inline float WholeAmount(uint32_t scope,float amount){return amount*static_cast<float>(Get(scope).whole)/100.f;}
inline float ItemAmount(uint32_t scope,float amount){return amount*static_cast<float>(Get(scope).item)/100.f;}
inline float ItemScale(uint32_t scope,float scale){return 1.f+ItemAmount(scope,scale-1.f);}
inline float Rate(uint32_t scope){return 144.f/static_cast<float>(Get(scope).duration);}
}
