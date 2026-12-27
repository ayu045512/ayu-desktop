#include "apps/shell/legacy_visual_client.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include <algorithm>
#include "platform/windows/widget_ui/widget_layer_order.h"
namespace lume::shell::canvas_renderer {
namespace layers=platform::windows::widget_layers;
LegacyVisualClient::LegacyVisualClient(Client& client):client_(client){
    layers::menuAllowed=[this](HWND owner){
        auto i=slots_.find(owner);return layers::AdjustableLegacy(owner,Role(owner))&&i!=slots_.end()&&
            i->second->active&&!AtomicRead(&i->second->frame->closed)&&Eligible(owner)&&GetPropW(owner,L"AyuDesktopLegacyMaskActive");
    };
    layers::menuApply=[this](HWND owner,UINT command){
        const auto i=slots_.find(owner);
        return i!=slots_.end()&&layers::Command(command)&&client_.Send(Json{{"kind","layerReorder"},
            {"owner",reinterpret_cast<UINT_PTR>(owner)},{"token",i->second->token},{"command",command}}).has_value();
    };
}
bool LegacyVisualClient::ClipPending(HWND owner) const{
    const auto i=slots_.find(owner);if(i==slots_.end()||!i->second->active)return false;
    auto* f=i->second->frame;const LONG sequence=AtomicRead(&f->clipGeneration);
    return !AtomicRead(&f->closed)&&sequence!=AtomicRead(&f->clipAck)&&sequence!=AtomicRead(&f->clipReject);
}
LONG LegacyVisualClient::ReadClip(HWND owner,POINT at,SIZE size,std::vector<uint8_t>& bits){
    bits.clear();const auto i=slots_.find(owner);if(i==slots_.end())return 0;
    auto* f=i->second->frame;const auto gen=AtomicRead(&f->clipGeneration);
    if(!gen||AtomicRead(&f->closed)||gen==AtomicRead(&f->clipReject))return 0;
    auto& slot=*i->second;
    if(slot.clipGeneration!=gen){
        slot.clip.clear();
        const auto count=f->clipWidth>0&&f->clipHeight>0?static_cast<size_t>(f->clipWidth)*f->clipHeight:0u;
        if(f->clipBytes){
            if(!count||count>f->capacity||f->clipBytes!=(count+7)/8){
                InterlockedExchange(&f->clipReject,gen);return 0;
            }
            const auto* mask=ClipPixels(f);slot.clip.assign(mask,mask+f->clipBytes);
        }
        slot.clipAt={f->clipX,f->clipY};slot.clipSize={f->clipWidth,f->clipHeight};slot.clipGeneration=gen;
    }
    if(!slot.clip.empty()&&(slot.clipAt.x!=at.x||slot.clipAt.y!=at.y||
        slot.clipSize.cx!=size.cx||slot.clipSize.cy!=size.cy)){
        // A nonempty mask belongs to one exact frame geometry. It must not
        // acknowledge a different rectangle (or clip stale coordinates).
        if(AtomicRead(&f->clipAck)!=gen)InterlockedExchange(&f->clipReject,gen);
        return 0;
    }
    bits=slot.clip;
    return gen;
}
void LegacyVisualClient::AckClip(HWND owner,LONG sequence){
    const auto i=slots_.find(owner);if(i==slots_.end())return;
    InterlockedExchange(&i->second->frame->clipAck,sequence);
}

bool LegacyVisualClient::Eligible(HWND owner)const{
    DWORD pid=0;GetWindowThreadProcessId(owner,&pid);
    return client_.Alive()&&pid==GetCurrentProcessId()&&Role(owner)!=0;
}
bool LegacyVisualClient::RetryDue(HWND owner,ULONGLONG now)const{
    const auto i=retry_.find(owner);return i==retry_.end()||now>=i->second.after;
}
void LegacyVisualClient::ScheduleRetry(HWND owner,ULONGLONG now){
    // Existing renderer poll is the only retry driver. Bound successive
    // allocations if a live renderer cannot accept this particular surface.
    auto& retry=retry_[owner];
    retry.failures=std::min(retry.failures+1,5u);
    retry.after=now+(1000ull<<(retry.failures-1));
}
bool LegacyVisualClient::Unresponsive(Slot& slot,ULONGLONG now){
    // A 100ms acknowledgement deadline was shorter than ordinary scheduling
    // jitter around the renderer message loop. Retiring on that deadline
    // silently left legacy components in raw fallback forever. Normal
    // asynchronous painting must retain the last acknowledged mirror.
    constexpr ULONGLONG FrameMs=2000,ReadyMs=6000;
    auto* f=slot.frame;
    if(AtomicRead(&f->closed))return true;
    if(!AtomicRead(&f->ready)){
        if(!slot.waitingReadySince)slot.waitingReadySince=now;
        return now-slot.waitingReadySince>=ReadyMs;
    }
    slot.waitingReadySince=0;
    const auto ack=AtomicRead(&f->ack);
    if(slot.latestWins){
        // New publications never reset a stalled renderer's health deadline.
        if(ack==AtomicRead(&f->generation)&&slot.pendingPixels.empty()){slot.lastAck=ack;slot.waitingAckSince=0;return false;}
        if(ack!=slot.lastAck||!slot.waitingAckSince){slot.lastAck=ack;slot.waitingAckSince=now;}
        return now-slot.waitingAckSince>=FrameMs;
    }
    return AtomicRead(&f->generation)!=ack&&now-slot.lastPublish>=FrameMs;
}
void LegacyVisualClient::DropSlot(HWND owner,bool restore){
    const auto it=slots_.find(owner);if(it==slots_.end())return;
    auto& s=*it->second;
    // Restore the owner's cached raw art before asking the independent child
    // to disappear. A subsequent slot never reuses an old ack or clip mask.
    if(restore)platform::windows::LayeredSurface::RestoreLegacyVisualFor(owner);
    InterlockedExchange(&s.frame->closed,1);
    if(GetPropW(owner,MirrorOwnerProp)==reinterpret_cast<HANDLE>(s.token))RemovePropW(owner,MirrorOwnerProp);
    client_.Wake();slots_.erase(it);
}
bool LegacyVisualClient::NeedsActivation(HWND owner)const{
    if(!Eligible(owner))return false;
    const auto it=slots_.find(owner);
    if(it==slots_.end())return RetryDue(owner,GetTickCount64());
    const auto& slot=*it->second;
    return !AtomicRead(&slot.frame->closed)&&AtomicRead(&slot.frame->ready)!=0;
}
bool LegacyVisualClient::Create(HWND owner,unsigned pixels){
    if(!Eligible(owner)||!pixels||pixels>MirrorMaxPixels)return false;
    unsigned rounded=65536;while(rounded<pixels&&rounded<MirrorMaxPixels)rounded*=2;pixels=std::min(rounded,static_cast<unsigned>(MirrorMaxPixels));
    auto slot=std::make_unique<Slot>();slot->token=nextToken_++;slot->latestWins=LatestFrameRole(Role(owner));
    slot->mapping.Reset(CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,static_cast<DWORD>(MirrorBytes(pixels)),nullptr));
    if(!slot->mapping)return false;
    slot->frame=static_cast<MirrorFrame*>(MapViewOfFile(slot->mapping.h,FILE_MAP_ALL_ACCESS,0,0,MirrorBytes(pixels)));
    if(!slot->frame)return false;
    std::memset(slot->frame,0,sizeof(MirrorFrame));slot->frame->magic=MirrorMagic;slot->frame->ownerPid=GetCurrentProcessId();
    slot->frame->owner=reinterpret_cast<UINT_PTR>(owner);slot->frame->token=slot->token;slot->frame->capacity=pixels;
    if(!SetPropW(owner,MirrorOwnerProp,reinterpret_cast<HANDLE>(slot->token)))return false;
    const HANDLE remote=client_.DuplicateForRenderer(slot->mapping.h);
    if(!remote){RemovePropW(owner,MirrorOwnerProp);return false;}
    if(!client_.Send(Json{{"kind","mirrorAdd"},{"owner",slot->frame->owner},{"token",slot->token},
        {"mapping",reinterpret_cast<UINT_PTR>(remote)},{"capacity",pixels}})){
        client_.CloseRendererHandle(remote);RemovePropW(owner,MirrorOwnerProp);return false;
    }
    slot->lastPublish=slot->waitingReadySince=GetTickCount64();slots_[owner]=std::move(slot);return true;
}
std::pair<LONG,LONG> LegacyVisualClient::FrameProgress(HWND owner)const{
    const auto i=slots_.find(owner);if(i==slots_.end())return {};
    return {AtomicRead(&i->second->frame->generation),AtomicRead(&i->second->frame->ack)};
}
bool LegacyVisualClient::TryPublish(Slot& slot,const platform::windows::LegacyVisualFrame& src,ULONGLONG now){
    auto* f=slot.frame;
    if(!AtomicRead(&f->ready))return false;
    if(slot.latestWins){
        if(InterlockedCompareExchange(&f->frameCopyLock,1,0)!=0)return false;
    }else if(AtomicRead(&f->ack)!=AtomicRead(&f->generation))return false;
    const LONG generation=AtomicRead(&f->generation);
    auto* target=FramePixels(f);
    for(LONG y=0;y<src.size.cy;++y)
        std::memcpy(target+static_cast<size_t>(y)*src.size.cx,src.pixels+static_cast<size_t>(src.source.y+y)*src.stride+src.source.x,
            static_cast<size_t>(src.size.cx)*sizeof(uint32_t));
    f->x=src.screenOrigin.x;f->y=src.screenOrigin.y;f->width=src.size.cx;f->height=src.size.cy;f->opacity=src.opacity;
    InterlockedExchange(&f->generation,generation==LONG_MAX?1:generation+1);
    if(slot.latestWins)InterlockedExchange(&f->frameCopyLock,0);
    slot.lastPublish=now;client_.Wake();return true;
}
bool LegacyVisualClient::Present(const platform::windows::LegacyVisualFrame& src){
    if(!Eligible(src.owner)||src.size.cx<=0||src.size.cy<=0||src.source.x<0||src.source.y<0)return false;
    const auto count=static_cast<std::size_t>(src.size.cx)*static_cast<std::size_t>(src.size.cy);
    if(count>MirrorMaxPixels)return false;
    auto it=slots_.find(src.owner);
    if(it!=slots_.end()&&it->second->frame->capacity<count){Disable(src.owner);it=slots_.end();}
    auto now=GetTickCount64();
    if(it==slots_.end()){
        if(!RetryDue(src.owner,now))return false;
        if(!Create(src.owner,static_cast<unsigned>(count))){ScheduleRetry(src.owner,now);return false;}
        it=slots_.find(src.owner);now=GetTickCount64();
    }
    auto& slot=*it->second;auto* f=slot.frame;
    if(GetPropW(src.owner,MirrorOwnerProp)!=reinterpret_cast<HANDLE>(slot.token)||Unresponsive(slot,now)){
        // LayeredSurface will paint the raw current frame immediately after
        // this false result; make the old child ineligible, then retry later.
        DropSlot(src.owner,false);ScheduleRetry(src.owner,now);return false;
    }
    if(TryPublish(slot,src,now))slot.pendingPixels.clear();
    else if(slot.latestWins){
        // Retain only the latest frame if the renderer is copying, including
        // the final spring frame just before the Dock goes idle.
        slot.pendingPixels.resize(count);
        for(LONG y=0;y<src.size.cy;++y)
            std::memcpy(slot.pendingPixels.data()+static_cast<size_t>(y)*src.size.cx,
                src.pixels+static_cast<size_t>(src.source.y+y)*src.stride+src.source.x,
                static_cast<size_t>(src.size.cx)*sizeof(uint32_t));
        slot.pendingAt=src.screenOrigin;slot.pendingSize=src.size;slot.pendingOpacity=src.opacity;
    }
    // Initial swap only after a frame has actually been shown. If a host is
    // rebuilt or the renderer is not yet ready, keep the original visual.
    slot.active=AtomicRead(&f->visible)!=0&&AtomicRead(&f->ack)!=0;
    if(slot.active)retry_.erase(src.owner);
    return slot.active;
}
void LegacyVisualClient::Disable(HWND owner){
    DropSlot(owner,false);retry_.erase(owner);
}
void LegacyVisualClient::Poll(){
    if(!client_.Alive()){Stop();return;}

    const auto now=GetTickCount64();
    for(auto it=retry_.begin();it!=retry_.end();)
        if(!IsWindow(it->first)||!Eligible(it->first))it=retry_.erase(it);else ++it;
    for(auto it=slots_.begin();it!=slots_.end();){
        const auto owner=it->first;auto& slot=*it->second;
        if(!IsWindow(owner)||!Eligible(owner)){
            ++it;DropSlot(owner,true);retry_.erase(owner);continue;
        }
        if(GetPropW(owner,MirrorOwnerProp)!=reinterpret_cast<HANDLE>(slot.token)||Unresponsive(slot,now)){
            ++it;DropSlot(owner,true);ScheduleRetry(owner,now);continue;
        }
        if(slot.latestWins&&!slot.pendingPixels.empty()&&TryPublish(slot,{owner,slot.pendingPixels.data(),
            static_cast<unsigned>(slot.pendingSize.cx),{},slot.pendingAt,slot.pendingSize,slot.pendingOpacity},now))
            slot.pendingPixels.clear();
        if(slot.active&&!AtomicRead(&slot.frame->visible)){slot.active=false;platform::windows::LayeredSurface::RestoreLegacyVisualFor(owner);}
        ++it;
    }

    platform::windows::LayeredSurface::RefreshLegacyVisuals();
    platform::windows::LayeredSurface::RefreshLegacyMasks();
}
void LegacyVisualClient::Stop(){
    layers::menuAllowed={};layers::menuApply={};
    if(platform::windows::legacyVisualSink==this)platform::windows::legacyVisualSink=nullptr;
    platform::windows::LayeredSurface::RestoreLegacyVisuals();
    for(auto& entry:slots_){
        auto& s=*entry.second;InterlockedExchange(&s.frame->closed,1);
        if(GetPropW(entry.first,MirrorOwnerProp)==reinterpret_cast<HANDLE>(s.token))RemovePropW(entry.first,MirrorOwnerProp);
    }
    client_.Wake();slots_.clear();retry_.clear();
}
}