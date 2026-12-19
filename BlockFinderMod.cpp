#include "BlockFinderMod.h"

#include <chrono>
#include <filesystem>
#include <fstream>

#include "BlockFinderOverlayCamera.h"
#include "BlockFinderOverlayHud.h"
#include "BlockFinderScanner.h"
#include "BlockFinderState.h"
#include "BlockFinderUi.h"
#include "WindUIShim.h"

namespace blockfinder {

BlockFinderMod& BlockFinderMod::instance() {
  static BlockFinderMod mod;
  return mod;
}

BlockFinderMod::BlockFinderMod() : self_(*ll::mod::NativeMod::current()) {}

void BlockFinderMod::diag(const char* line) {
  std::error_code ec;
  std::filesystem::create_directories(self_.getDataDir(), ec);
  std::ofstream out(self_.getDataDir() / "wheres_my_block_is_diag.txt", std::ios::app);
  if (out) out << line << '\n';
}

bool BlockFinderMod::load() {
  return true;
}

bool BlockFinderMod::enable() {
  stopWorker();
  stop_ = false;
  diag("enable (target game 1.26.70.3, mod v1.1.1)");
  setScannerActive(true);
  diag(enableOverlay(self_.getId()) ? "overlay module registered" : "overlay module registration FAILED");
  setOverlayCameraProvider(&overlayCamera);
  worker_ = std::thread([this] { bindLoop(); });
  cameraWorker_ = std::thread([this] { cameraLoop(); });
  countWorker_ = std::thread([this] { countLoop(); });
  return true;
}

// WindUI may be enabled after this mod, so retry for 2 minutes before giving up (same pattern
// as Route Walker's bindLoop).
void BlockFinderMod::bindLoop() {
  for (int attempt = 0; attempt < 240 && !stop_; ++attempt) {
    if (bindWindUi()) {
      diag("WindUI symbols found");
      BlockFinderUi::instance().build();
      diag("UI built");
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }
  if (!stop_) diag("WindUI symbols NOT found (is the WindUI levipack installed and enabled?)");
}

// libminecraftpe.so may not be loaded yet when this mod enables, so retry. The block scan runs
// from inside the camera hook (BlockFinderOverlayCamera.cpp -> tickScanner).
void BlockFinderMod::cameraLoop() {
  bool cameraLogged = false;
  bool scannerLogged = false;
  for (int attempt = 0; attempt < 240 && !stop_; ++attempt) {
    installOverlayCameraHook();
    installScannerHook();
    if (overlayCameraReady() && !cameraLogged) {
      cameraLogged = true;
      diag("overlay camera hook installed");
    }
    if (scannerReady() && !scannerLogged) {
      scannerLogged = true;
      diag("block scanner hook installed");
    }
    if (cameraLogged && scannerLogged) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }
  if (stop_) return;
  if (!cameraLogged) diag("overlay camera hook NOT installed (setupCamera signature not found for this game build)");
  if (!scannerLogged) diag("block scanner hook NOT installed (BlockSourceGetBlock signature not found or hook failed)");
}

void BlockFinderMod::countLoop() {
  while (!stop_) {
    BlockFinderUi::instance().setStatus(BlockFinderState::instance().matchCount(), scannerStatus());
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  }
}

void BlockFinderMod::stopWorker() {
  stop_ = true;
  if (worker_.joinable()) worker_.join();
  if (cameraWorker_.joinable()) cameraWorker_.join();
  if (countWorker_.joinable()) countWorker_.join();
}

bool BlockFinderMod::disable() {
  stopWorker();
  setScannerActive(false);
  disableOverlay();
  return true;
}

bool BlockFinderMod::unload() {
  stopWorker();
  return true;
}

} // namespace blockfinder
