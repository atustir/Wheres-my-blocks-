#pragma once
#include <string>

#include "BlockFinderOverlayMath.h"

namespace blockfinder {

void setOverlayCameraProvider(overlay::CameraProvider provider);
bool enableOverlay(const std::string& modId);
void disableOverlay();
void tickOverlay();

} // namespace blockfinder
