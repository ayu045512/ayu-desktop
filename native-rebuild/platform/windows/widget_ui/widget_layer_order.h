#pragma once
#include "platform/windows/material/glass_scope.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>
#include <algorithm>
namespace lume::platform::windows::widget_layers {
inline constexpr wchar_t ScopeProp[]=L"AyuDesktopComponentLayerScope";
inline constexpr wchar_t OrganizerRootProp[]=L"AyuDesktopAdjustableOrganizerRoot";
inline constexpr UINT Up=1462,Down=1463,Top=1464,Bottom=1465;
inline bool Command(UINT value){return value>=Up&&value<=Bottom;}
inline bool ValidScope(uint32_t scope){
    using namespace glass_scope;
    const auto k=KindOf(scope),slot=SlotOf(scope);
    return k!=None&&k!=Dock&&k!=DynamicIsland&&k!=Radial&&FromKey([&]{
        for(auto n:Names)if(n.scope==k)return n.key;return std::string_view{};
    }())==k&&slot<LimitOf(k)&&ForInstance(k,slot)==scope;
}
inline uint32_t Scope(HWND h){
    const auto value=reinterpret_cast<UINT_PTR>(GetPropW(h,ScopeProp));
    return value<=UINT32_MAX&&ValidScope(static_cast<uint32_t>(value))?static_cast<uint32_t>(value):0;
}
inline void SetScope(HWND h,uint32_t scope){
    if(!h)return;
    if(ValidScope(scope))SetPropW(h,ScopeProp,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(scope)));
    else RemovePropW(h,ScopeProp);
}
// Organizer keeps its historical desktop Shelf role and input-focus policy.
 // Only the explicitly tagged normal organizer host may join ordinary layers
 // in the verified visual renderer; never treat another shelf or child as it.
inline void SetOrganizerRoot(HWND h,bool enabled){
    if(!h)return;
    if(enabled&&glass_scope::KindOf(Scope(h))==glass_scope::Organizer)
        SetPropW(h,OrganizerRootProp,reinterpret_cast<HANDLE>(1));
    else RemovePropW(h,OrganizerRootProp);
}
inline bool AdjustableLegacy(HWND h,unsigned role){
    const auto scope=Scope(h);if(!scope)return false;
    const bool organizer=glass_scope::KindOf(scope)==glass_scope::Organizer;
    return role==1&&!organizer||(role==2&&organizer&&GetPropW(h,OrganizerRootProp));
}
inline thread_local std::function<bool(HWND)> menuAllowed;
inline thread_local std::function<bool(HWND,UINT)> menuApply;
// Registry of just the verified mounted widgets' current hit alpha, retained
// independently of the short-lived raster buffers. One bit / visible pixel.
struct HitAlpha {
    LONG width=0,height=0;
    uint64_t generation=0;
    std::vector<uint8_t> bits;
    bool At(LONG x,LONG y) const {
        if(x<0||y<0||x>=width||y>=height)return false;
        const auto i=static_cast<size_t>(y)*width+x;
        return (bits[i/8]>>(i%8))&1u;
    }
};
inline thread_local bool trackMounted=false;
inline thread_local std::map<HWND,HitAlpha> mounted;
inline constexpr size_t MaxAlphaPixels=2u*1024u*1024u;
inline void CaptureAlpha(HitAlpha& out,LONG w,LONG h,const uint32_t* rgba,BYTE opacity=255){
    const auto count=static_cast<size_t>(w)*h,bytes=(count+7)/8;
    bool changed=out.width!=w||out.height!=h||out.bits.size()!=bytes;
    if(changed){out.width=w;out.height=h;out.bits.resize(bytes);}
    for(size_t byte=0;byte<bytes;++byte){
        uint8_t next=0;
        const auto begin=byte*8;
        for(size_t shift=0;shift<8&&begin+shift<count;++shift){
            const auto alpha=rgba[begin+shift]>>24;
            if(opacity==255?alpha!=0:((alpha*opacity+127u)/255u)!=0)next|=static_cast<uint8_t>(1u<<shift);
        }
        if(out.bits[byte]!=next){changed=true;out.bits[byte]=next;}
    }
    if(changed)++out.generation;
}
inline void RecordMounted(HWND h,LONG w,LONG height,const uint32_t* rgba){
    if(!trackMounted||!Scope(h)||!rgba||w<=0||height<=0)return;
    const auto count=static_cast<size_t>(w)*height;
    if(count>MaxAlphaPixels){mounted.erase(h);return;}
    CaptureAlpha(mounted[h],w,height,rgba);
}
inline void Remove(HWND h){mounted.erase(h);RemovePropW(h,OrganizerRootProp);RemovePropW(h,ScopeProp);}
// Move only one visible component; disabled/hidden entries do not change
// relative order among themselves. Input/output are bottom-to-top scope IDs.
inline bool Reorder(std::vector<uint32_t>& order,const std::vector<uint32_t>& visible,uint32_t scope,UINT command){
    if(!Command(command)||std::find(visible.begin(),visible.end(),scope)==visible.end())return false;
    auto selected=std::find(order.begin(),order.end(),scope);if(selected==order.end())return false;
    const auto present=[&](uint32_t s){return std::find(visible.begin(),visible.end(),s)!=visible.end();};
    auto peer=selected;
    if(command==Up||command==Top){
        for(auto i=selected+1;i!=order.end();++i)if(present(*i)){peer=i;if(command==Up)break;}
        if(peer==selected)return false;
        std::rotate(selected,selected+1,peer+1);
    }else{
        for(auto i=selected;i!=order.begin();){--i;if(present(*i)){peer=i;if(command==Down)break;}}
        if(peer==selected)return false;
        std::rotate(peer,selected,selected+1);
    }
    return true;
}
}
