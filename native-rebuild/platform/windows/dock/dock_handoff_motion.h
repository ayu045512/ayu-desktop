#pragma once
#include <algorithm>

namespace lume::platform::windows {
// Presentation-only envelope: work-area reservations and ownership are never
// animated. Retargeting samples the current value rather than restarting.
class DockHandoffMotion final {
public:
    static constexpr double Duration = .110;
    float Value(double now) const {
        if (start_ == target_) return target_;
        const float t=std::clamp(static_cast<float>((now-since_)/Duration),0.f,1.f);
        const float eased=t*t*(3.f-2.f*t);
        return start_+(target_-start_)*eased;
    }
    bool Moving(double now) const {return start_!=target_ && now<since_+Duration;}
    float Target() const {return target_;}
    void Snap(float value){start_=target_=std::clamp(value,0.f,1.f);}
    void Retarget(float value,double now) {
        value=std::clamp(value,0.f,1.f);
        if(target_==value)return;
        start_=Value(now);target_=value;since_=now;
    }
private:
    float start_=1.f,target_=1.f;
    double since_=0;
};
}
