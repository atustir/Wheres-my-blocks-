#include "BlockFinderOverlayHud.h"

#include <atomic>
#include <mutex>
#include <string_view>
#include <vector>

#include <pl/ModMenu.hpp>

#include "BlockFinderState.h"

namespace blockfinder {

namespace {

constexpr const char* kModuleId = "wheres_my_block_is_overlay";
// Same UNVERIFIED caveats as Route Walker's copy of this file: DrawCommand field meaning
// (kLineEndIsAbsolute), ARGB channel order, and whether this renders at all on the device are
// all untested here too - same mechanism, same risk.
constexpr bool kLineEndIsAbsolute = true;

std::mutex gMutex;
std::atomic<overlay::CameraProvider> gProvider{nullptr};
bool gEnabled = false;
bool gHadContent = false;

pl::modmenu::DrawCommand toCommand(const overlay::Prim& p) {
  pl::modmenu::DrawCommand c;
  c.type = pl::modmenu::DrawCommandType::Line;
  c.x = p.x1;
  c.y = p.y1;
  c.w = kLineEndIsAbsolute ? p.x2 : p.x2 - p.x1;
  c.h = kLineEndIsAbsolute ? p.y2 : p.y2 - p.y1;
  c.x3 = p.x2;
  c.y3 = p.y2;
  c.color = p.color;
  c.size = p.thickness;
  return c;
}

void submit(const std::vector<overlay::Prim>& prims) {
  std::vector<pl::modmenu::DrawCommand> cmds;
  cmds.reserve(prims.size());
  for (const auto& p : prims) cmds.push_back(toCommand(p));
  pl::modmenu::submitDrawCommands(kModuleId, cmds);
}

} // namespace

void setOverlayCameraProvider(overlay::CameraProvider provider) {
  gProvider.store(provider);
}

bool enableOverlay(const std::string& modId) {
  std::lock_guard<std::mutex> lock(gMutex);
  if (gEnabled) return true;
  const bool ok = pl::modmenu::ModuleBuilder(kModuleId, "Where's my block is? overlay")
                      .modId(modId)
                      .description("Outline on every loaded block matching the selected block ID.")
                      .defaultEnabled(true)
                      .hideInHudEditor()
                      .onToggle([](std::string_view, bool) {})
                      .onConfigChanged([](auto&&, auto&&, auto&&) {})
                      .onKeybind([](auto&&...) {})
                      .registerModule();
  if (ok) pl::modmenu::setModuleEnabled(kModuleId, true);
  gEnabled = ok;
  gHadContent = false;
  return ok;
}

void disableOverlay() {
  std::lock_guard<std::mutex> lock(gMutex);
  if (!gEnabled) return;
  pl::modmenu::submitDrawCommands(kModuleId, {});
  pl::modmenu::unregisterModule(kModuleId);
  gEnabled = false;
  gHadContent = false;
}

void tickOverlay() {
  std::lock_guard<std::mutex> lock(gMutex);
  if (!gEnabled) return;
  overlay::Camera cam;
  overlay::CameraProvider provider = gProvider.load();
  if (!provider || !provider(cam)) {
    if (gHadContent) submit({});
    gHadContent = false;
    return;
  }
  const Snapshot snap = BlockFinderState::instance().snapshot();
  if (!snap.settings.enabled) {
    if (gHadContent) submit({});
    gHadContent = false;
    return;
  }
  const std::vector<overlay::Prim> prims = overlay::build(cam, snap.matches, snap.settings.outlineColor);
  if (prims.empty() && !gHadContent) return;
  submit(prims);
  gHadContent = !prims.empty();
}

} // namespace blockfinder
