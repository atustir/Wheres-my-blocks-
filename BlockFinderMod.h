#pragma once
#include <atomic>
#include <thread>

#include <pl/Mod.hpp>

namespace blockfinder {

class BlockFinderMod {
public:
  static BlockFinderMod& instance();

  BlockFinderMod();

  bool load();
  bool enable();
  bool disable();
  bool unload();

private:
  void bindLoop();
  void cameraLoop();
  void countLoop();
  void diag(const char* line);
  void stopWorker();

  ll::mod::NativeMod& self_;
  std::thread worker_;
  std::thread cameraWorker_;
  std::thread countWorker_;
  std::atomic<bool> stop_{false};
};

} // namespace blockfinder
