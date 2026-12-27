#pragma once
#include "apps/shell/canvas_feature.h"
namespace lume::shell {
std::unique_ptr<CanvasFeature> MakeRingCanvasFeature(const std::string& path);
}

