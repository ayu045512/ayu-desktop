#pragma once
#include <windows.h>
#include "platform/windows/widget_ui/widget_hover_settings.h"
#include <algorithm>
#include <cmath>
#include "platform/windows/widget_ui/visual_frame_timer.h"

namespace lume::platform::windows::hover_card {
inline constexpr UINT_PTR Timer=0x6a43;
inline constexpr float Idle=.94f,Full=1.f;
inline constexpr ULONGLONG Duration=144;
inline UINT RedrawMessage(){static const UINT message=RegisterWindowMessageW(L"Lume.WidgetHoverRedraw.v1");return message;}
inline bool AnimationsEnabled(){BOOL animate=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);return animate!=FALSE;}
// The visual transform stays on the owning UI thread. The shared Dock frame
// scheduler only requests work during a transition; geometry is unchanged.
class Motion final {
public:
    float Scale()const{return value_;}
    bool Active()const{return active_;}
    bool Configure(HWND /*owner*/,bool permitted,float idle=Idle,ULONGLONG duration=Duration){
        idle=std::clamp(idle,0.f,Full);duration=std::clamp(duration,80ull,300ull);
        permitted_=permitted;const bool enabled=permitted&&idle<Full&&AnimationsEnabled();
        if(enabled_==enabled&&idle_==idle&&duration_==duration)return false;
        const bool changedStyle=enabled_!=enabled||idle_!=idle;
        enabled_=enabled;idle_=idle;duration_=duration;
        if(changedStyle){
            frames_.Stop();
            active_=false;target_=start_=enabled_&&!hot_?idle_:Full;
            const bool changed=value_!=target_;value_=target_;return changed;
        }
        // Duration changes during a transition preserve the current frame.
        if(active_){start_=value_;began_=VisualAnimationMilliseconds();}
        return false;
    }
    bool ConfigureScope(HWND owner,bool permitted,uint32_t scope){
        const auto style=widget_hover::Get(scope);
        return Configure(owner,permitted,widget_hover::WholeIdle(scope),style.duration);
    }
    bool SyncScope(HWND owner,bool permitted,uint32_t scope){
        const auto style=widget_hover::Get(scope);const auto idle=1.f-.06f*static_cast<float>(style.whole)/100.f;
        if(permitted_==permitted&&idle_==idle&&duration_==style.duration)return false;
        return Configure(owner,permitted,idle,style.duration);
    }
    void Hold(HWND /*owner*/){
        frames_.Stop();
        active_=false;target_=start_=value_;
    }
    bool Reset(HWND /*owner*/){
        frames_.Stop();
        hot_=false;active_=false;target_=start_=enabled_?idle_:Full;
        const bool changed=value_!=target_;value_=target_;return changed;
    }
    // The return value requests an immediate repaint for a snapped value.
    // Ordinary timed transitions will repaint at their first timer tick.
    bool Aim(HWND owner,bool hot,bool immediate=false){
        hot_=hot;const float desired=enabled_&&!hot?idle_:Full;
        if(desired==target_&&(!immediate||!active_))return false;
        start_=value_;target_=desired;began_=VisualAnimationMilliseconds();
        if(immediate||!enabled_||!owner||std::abs(value_-target_)<.00001f||!frames_.Start(owner,Timer)){
            frames_.Stop();
            active_=false;
            const bool changed=value_!=target_;value_=target_;return changed;
        }
        active_=true;return false;
    }
    auto FinishFrame()const{return frames_.FinishFrame();}
    bool Step(HWND owner){
        (void)owner;
        if(!active_){frames_.Stop();return false;}
        const auto elapsed=VisualAnimationMilliseconds()-began_;
        if(elapsed>=duration_){
            active_=false;
            frames_.Stop();
            const bool changed=value_!=target_;value_=target_;return changed;
        }
        const float t=static_cast<float>(elapsed)/static_cast<float>(duration_);
        const float eased=t*t*(3.f-2.f*t);
        const float next=start_+(target_-start_)*eased;
        const bool changed=next!=value_;value_=next;return changed;
    }
private:
    bool enabled_=false,active_=false,hot_=false,permitted_=false;float idle_=Idle;ULONGLONG duration_=Duration;
    float value_=Full,start_=Full,target_=Full;
    double began_=0;
    VisualFrameTimer frames_;
};
}
