#pragma once

namespace blockfinder {

// Hooks BlockSourceGetBlock to learn the live BlockSource. Safe to call repeatedly until
// scannerReady() is true.
void installScannerHook();
bool scannerReady();
void setScannerActive(bool active);

// Short human-readable state for the UI status line.
const char* scannerStatus();

// Called every frame from the camera detour (BlockFinderOverlayCamera.cpp) with the camera
// world position as scan centre. Rate-limited internally.
void tickScanner(double camX, double camY, double camZ);

} // namespace blockfinder
