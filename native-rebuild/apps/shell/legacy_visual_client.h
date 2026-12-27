#pragma once
#include "apps/shell/canvas_renderer_client.h"
#include "apps/shell/legacy_visual_protocol.h"
#include "platform/windows/widget_ui/legacy_visual_bridge.h"
#include <map>
namespace lume::shell::canvas_renderer {
class LegacyVisualClient final:public platform::windows::LegacyVisualSink {
public:
    explicit LegacyVisualClient(Client& client);
    ~LegacyVisualClient(){Stop();}
    bool Eligible(HWND)const override;
    bool NeedsActivation(HWND)const override;
    bool Present(const platform::windows::LegacyVisualFrame&) override;
    void Disable(HWND) override;
    bool ClipPending(HWND) const override;
    LONG ReadClip(HWND,POINT,SIZE,std::vector<uint8_t>&) override;
    void AckClip(HWND,LONG) override;
    void Poll();void Stop();
    // Read-only frame progress used by the isolated transport regression.
    std::pair<LONG,LONG> FrameProgress(HWND owner)const;
private:
    struct Slot{
        Handle mapping;MirrorFrame* frame=nullptr;UINT_PTR token=0;ULONGLONG lastPublish=0,waitingReadySince=0;
        bool active=false,latestWins=false;
        LONG lastAck=0;ULONGLONG waitingAckSince=0;
        std::vector<uint32_t> pendingPixels;
        POINT pendingAt{};SIZE pendingSize{};BYTE pendingOpacity=255;
        LONG clipGeneration=0;POINT clipAt{};SIZE clipSize{};std::vector<uint8_t> clip;
        ~Slot(){if(frame)UnmapViewOfFile(frame);}
    };
    struct Retry{ULONGLONG after=0;unsigned failures=0;};
    bool Create(HWND,unsigned pixels);
    bool TryPublish(Slot&,const platform::windows::LegacyVisualFrame&,ULONGLONG);
    bool RetryDue(HWND,ULONGLONG)const;
    void ScheduleRetry(HWND,ULONGLONG);
    bool Unresponsive(Slot&,ULONGLONG);
    void DropSlot(HWND,bool restore);
    Client& client_;std::map<HWND,std::unique_ptr<Slot>> slots_;std::map<HWND,Retry> retry_;UINT_PTR nextToken_=1;
};
}