#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>
namespace lume::platform::windows {
struct LegacyVisualFrame {
    HWND owner;
    const std::uint32_t* pixels;
    unsigned stride;
    POINT source;
    POINT screenOrigin;
    SIZE size;
    BYTE opacity;
};
class LegacyVisualSink {
public:
    virtual ~LegacyVisualSink()=default;
    // Returns true only after an exact independent child visual is ready.
    // The original HWND can then use an alpha=1 hit mask instead of its art.
    virtual bool Eligible(HWND) const=0;
    virtual bool NeedsActivation(HWND) const=0;
    virtual bool Present(const LegacyVisualFrame&)=0;
    virtual void Disable(HWND)=0;
    virtual bool ClipPending(HWND) const {return false;}
    virtual LONG ReadClip(HWND,POINT,SIZE,std::vector<uint8_t>& bits){bits.clear();return 0;}
    virtual void AckClip(HWND,LONG){}
};
inline thread_local LegacyVisualSink* legacyVisualSink=nullptr;
}