#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
namespace lume::shell::canvas_renderer {
inline constexpr DWORD MirrorMagic=0x41594d33u;
inline constexpr wchar_t MirrorOwnerProp[]=L"AyuDesktopLegacyVisualGeneration";
inline constexpr std::size_t MirrorMaxPixels=2u*1024u*1024u;
struct MirrorFrame {
    DWORD magic,ownerPid;
    UINT_PTR owner,token;
    DWORD capacity;
    volatile LONG generation,ack,ready,visible,closed;
    LONG x,y,width,height;
    DWORD opacity;
    volatile LONG clipGeneration,clipAck,clipReject;
    LONG clipX,clipY,clipWidth,clipHeight;
    DWORD clipBytes;
    // Short CPU copy ownership for the high-frequency Dock icon mailbox.
    volatile LONG frameCopyLock;
    // DWORD-aligned 32-bit top-down premultiplied BGRA immediately follows.
};
inline std::size_t MirrorBytes(std::size_t count){return sizeof(MirrorFrame)+count*sizeof(std::uint32_t)+(count+7)/8;}
inline std::uint32_t* FramePixels(MirrorFrame* f){return reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(f)+sizeof(MirrorFrame));}
inline uint8_t* ClipPixels(MirrorFrame* f){return reinterpret_cast<uint8_t*>(FramePixels(f)+f->capacity);}
inline LONG AtomicRead(volatile LONG* value){return InterlockedCompareExchange(value,0,0);}
inline constexpr bool LatestFrameRole(unsigned role){return role==4;}
inline unsigned Role(HWND owner){
    if(!owner||(GetWindowLongPtrW(owner,GWL_STYLE)&WS_CHILD)||(GetWindowLongPtrW(owner,GWL_EXSTYLE)&WS_EX_TOPMOST))return 0;
    wchar_t cls[80]{};GetClassNameW(owner,cls,80);
    if(wcscmp(cls,L"LumeNativeDesktopDock")==0)return 4;
    if(wcscmp(cls,L"LumeNativeDesktopDockBar")==0)return 3;
    if(wcscmp(cls,L"LumeNativeDesktopWidget")==0){
        if(GetPropW(owner,L"LumeDesktopShelf"))return 2;
        if(GetPropW(owner,L"AyuLegacyVisualEligible"))return 1;
    }
    if(wcscmp(cls,L"LumeNativeDesktopClock")==0||wcscmp(cls,L"LumeNativeDesktopCalendar")==0)return 1;
    return 0;
}
}