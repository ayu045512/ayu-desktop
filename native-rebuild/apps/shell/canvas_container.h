#pragma once
#include "apps/shell/canvas_feature.h"
namespace lume::shell {
std::unique_ptr<CanvasFeature> MakeContainerCanvasFeature(const std::string& path);
}

