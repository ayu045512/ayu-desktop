#pragma once
#include "apps/shell/legacy_visual_protocol.h"
#include "apps/shell/canvas_renderer_channel.h"
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace lume::shell::canvas_renderer {
class LegacyVisualRenderer {
public:
    explicit LegacyVisualRenderer(DWORD ownerPid);
    ~LegacyVisualRenderer();
    bool Add(HWND owner,UINT_PTR token,HANDLE mapping,unsigned capacity);
    void Tick(HWND host);
    void SetOrderProfile(const std::string&);
    bool CanAdjust(HWND owner)const;
    bool Reorder(HWND owner,UINT command);
    bool ReorderLegacy(HWND owner,UINT_PTR token,UINT command);
    void Suspend();
    void Stop();
private:
    struct Surface;
    DWORD ownerPid_;std::map<HWND,std::unique_ptr<Surface>> surfaces_;
    std::string orderPath_;
    std::vector<uint32_t> order_,visible_;
    std::map<HWND,uint32_t> eligible_;
    std::vector<uint64_t> layoutSignature_;
};
}