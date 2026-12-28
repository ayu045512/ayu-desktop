#pragma once
#include "platform/windows/dock/frame_clock.h"
#include "platform/windows/dock/dock_spring.h"
#include <memory>

namespace lume::platform::windows {
// Short-lived visual work only. Use the same monitor-aware vblank scheduler
// as Dock; a busy paint holds its dispatch gate until it completes. A legacy
// Win32 timer remains a fallback if a worker cannot be created.
inline double VisualAnimationMilliseconds(){return AnimationSeconds()*1000.0;}
class VisualFrameTimer final {
public:
    VisualFrameTimer()=default;
    VisualFrameTimer(const VisualFrameTimer&)=delete;
    VisualFrameTimer& operator=(const VisualFrameTimer&)=delete;
    ~VisualFrameTimer(){Stop();}
    bool Start(HWND owner,UINT_PTR id,UINT fallbackMs=16){
        if(!owner)return false;
        if(Active()&&owner_==owner&&id_==id)return true;
        Stop(); owner_=owner;id_=id;
        try{
            if(!clock_)clock_=std::make_shared<FrameClock>();
            clock_->Start(owner,WM_TIMER,id);
            active_=true;return true;
        }catch(...){
            if(clock_)clock_->Pause();
            fallback_=SetTimer(owner,id,fallbackMs,nullptr)!=0;
            active_=fallback_;return active_;
        }
    }
    void Stop(){
        if(clock_)clock_->Pause();
        if(fallback_&&owner_)KillTimer(owner_,id_);
        active_=fallback_=false; owner_=nullptr;id_=0;
    }
    bool Active()const{return active_&&(fallback_||(clock_&&clock_->Running()));}
    // Keeps the frame gate closed throughout paint, including early returns.
    // The shared owner also permits a handler to destroy its own component.
    class Completion final {
    public:
        explicit Completion(std::shared_ptr<FrameClock> clock):clock_(std::move(clock)){}
        ~Completion(){if(clock_)clock_->Consumed();}
        Completion(const Completion&)=delete;
        Completion& operator=(const Completion&)=delete;
    private:
        std::shared_ptr<FrameClock> clock_;
    };
    Completion FinishFrame()const{return Completion(clock_);}
private:
    std::shared_ptr<FrameClock> clock_;
    HWND owner_=nullptr;UINT_PTR id_=0;bool active_=false,fallback_=false;
};
}
