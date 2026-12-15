#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace blockfinder {

struct BlockPosition {
  int x = 0;
  int y = 0;
  int z = 0;
};

struct Settings {
  bool enabled = true;
  std::string targetBlock = "minecraft:diamond_ore";
  int radius = 12;                       // blocks each axis; UI slider enforces 4-24
  std::uint32_t outlineColor = 0xFF00FF00u; // ARGB, default green
};

struct Snapshot {
  std::vector<BlockPosition> matches;
  Settings settings;
};

class BlockFinderState {
public:
  static BlockFinderState& instance() {
    static BlockFinderState state;
    return state;
  }

  Snapshot snapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return Snapshot{matches_, settings_};
  }

  template <class F>
  void editSettings(F&& fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    fn(settings_);
  }

  void setMatches(std::vector<BlockPosition> matches) {
    std::lock_guard<std::mutex> lock(mutex_);
    matches_ = std::move(matches);
  }

  int matchCount() {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(matches_.size());
  }

private:
  std::mutex mutex_;
  Settings settings_;
  std::vector<BlockPosition> matches_;
};

} // namespace blockfinder
