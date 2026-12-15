#pragma once
#include <mutex>
#include <string>

#include "WindUI.hpp"

namespace blockfinder {

class BlockFinderUi {
public:
  static BlockFinderUi& instance();

  void build();
  void setStatus(int matchCount, const char* scannerState);

private:
  void buildDetectTab();
  void buildAboutTab();

  std::mutex mutex_;
  bool built_ = false;
  WindUI::Window window_;
  WindUI::Element countLabel_;
};

} // namespace blockfinder
