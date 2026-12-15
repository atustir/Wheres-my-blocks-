#pragma once
#include "BlockFinderOverlayMath.h"

namespace blockfinder {

// Hooks the game's setupCamera (same signature Freecam ships; works on 1.26.66.1 and 1.26.70.3) to
// read the render camera every frame: position from Freecam's PointA field, yaw/pitch from the view
// matrix. Read-only. Also drives tickScanner() each frame.
void installOverlayCameraHook();
bool overlayCameraReady();
bool overlayCamera(overlay::Camera& out);

} // namespace blockfinder
