#pragma once
#include "apps/shell/canvas_feature.h"
namespace lume::shell {
std::unique_ptr<CanvasFeature> MakeSystemCanvasFeature(const std::string& path);
// Explicitly injected, local test fixture. The production factory above
// never uses synthetic status or replaces the OS confirmation/actions.
struct SystemCanvasTestPorts {
    bool recycleHasItems=false;
    std::function<bool()> confirmClear;
    std::function<void()> clear;
    std::function<void(const std::string&)> open;
    std::function<void(const std::string&,int)> control={};
    std::function<void(UINT,float,float,int,int,int,int)> trace={};
};
std::unique_ptr<CanvasFeature> MakeSystemCanvasFeatureForTest(const std::string& path,SystemCanvasTestPorts ports);
}

