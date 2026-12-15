#include "BlockFinderUi.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <unordered_map>

#include "BlockFinderState.h"

namespace blockfinder {

namespace {

constexpr const char* kColorGreen = "Green";
constexpr const char* kColorRed = "Red";
constexpr const char* kColorYellow = "Yellow";
constexpr const char* kColorCyan = "Cyan";
constexpr const char* kColorWhite = "White";

using Handler = std::function<void(const char*)>;

std::mutex gHandlersMutex;
std::unordered_map<int, Handler> gHandlers;

void dispatch(int id, const char* value, void*) {
  Handler handler;
  {
    std::lock_guard<std::mutex> lock(gHandlersMutex);
    auto it = gHandlers.find(id);
    if (it == gHandlers.end()) return;
    handler = it->second;
  }
  handler(value ? value : "");
}

void bindHandler(WindUI::Element element, Handler handler) {
  {
    std::lock_guard<std::mutex> lock(gHandlersMutex);
    gHandlers[element.ID()] = std::move(handler);
  }
  element.OnChange(dispatch);
}

bool parseBool(const char* v) {
  return std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0 || std::strcmp(v, "on") == 0;
}

double parseNumber(const char* v, double fallback) {
  char* end = nullptr;
  double d = std::strtod(v, &end);
  return (end != v && std::isfinite(d)) ? d : fallback;
}

std::uint32_t colorFromName(const std::string& v) {
  if (v == kColorRed) return 0xFFFF3B30u;
  if (v == kColorYellow) return 0xFFFFD60Au;
  if (v == kColorCyan) return 0xFF32ADE6u;
  if (v == kColorWhite) return 0xFFFFFFFFu;
  return 0xFF00FF00u; // Green, default
}

} // namespace

BlockFinderUi& BlockFinderUi::instance() {
  static BlockFinderUi ui;
  return ui;
}

void BlockFinderUi::build() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (built_) return;
  built_ = true;

  window_ = WindUI::CreateWindow(WindUI::WindowConfig{}
      .Title("Where's my block is?").Icon("home").Author("starstruck").Folder("WheresMyBlockIs")
      .Size(680, 440).MinSize(340, 260).MaxSize(1000, 720).Resizable(true).Theme("Dark")
      .SideBarWidth(170).HideSearchBar(true).Acrylic(false).NewElements(true)
      .Transparent(true).AutoScale(true));

  buildDetectTab();
  buildAboutTab();
  window_.Tag(WindUI::ElementConfig{}.Title("v1.1.0"));
}

void BlockFinderUi::buildDetectTab() {
  auto tab = window_.Tab(WindUI::TabConfig{}.Title("Detect").Icon("home").ShowTabTitle(true));

  auto toggles = tab.Group();
  bindHandler(toggles.Toggle(WindUI::ElementConfig{}.Title("Enable detection")
      .Desc("Scan loaded blocks around you and outline every match")
      .Value(true).Flag("wmb.enabled")), [](const char* v) {
    bool on = parseBool(v);
    BlockFinderState::instance().editSettings([&](Settings& s) { s.enabled = on; });
  });

  auto target = tab.Section(WindUI::SectionConfig{}.Title("Target block").Opened(true));
  bindHandler(target.Input(WindUI::ElementConfig{}.Title("Block ID")
      .Desc("Any block ID in the game, e.g. minecraft:diamond_ore. The minecraft: prefix is added for you if left out")
      .Placeholder("minecraft:diamond_ore").Value("minecraft:diamond_ore").Flag("wmb.block")),
      [](const char* v) {
    std::string block = v;
    BlockFinderState::instance().editSettings([&](Settings& s) { s.targetBlock = block; });
  });

  auto scan = tab.Section(WindUI::SectionConfig{}.Title("Scan").Opened(true));
  bindHandler(scan.Slider(WindUI::ElementConfig{}.Title("Scan radius (blocks)")
      .Desc("Bigger radius finds more blocks but costs more each scan")
      .Range(4, 24, 12, 1).Flag("wmb.radius")), [](const char* v) {
    int radius = static_cast<int>(std::lround(parseNumber(v, 12)));
    radius = radius < 4 ? 4 : (radius > 24 ? 24 : radius);
    BlockFinderState::instance().editSettings([&](Settings& s) { s.radius = radius; });
  });
  bindHandler(scan.Dropdown(WindUI::ElementConfig{}.Title("Outline color")
      .Values(std::vector<std::string>{kColorGreen, kColorRed, kColorYellow, kColorCyan, kColorWhite})
      .Value(kColorGreen).Flag("wmb.color")), [](const char* v) {
    std::uint32_t color = colorFromName(v);
    BlockFinderState::instance().editSettings([&](Settings& s) { s.outlineColor = color; });
  });

  auto status = tab.Section(WindUI::SectionConfig{}.Title("Status").Opened(true));
  countLabel_ = status.Paragraph(WindUI::ElementConfig{}.Title("Blocks found: 0")
      .Desc("Match count and scanner state, updated about once a second"));
}

void BlockFinderUi::buildAboutTab() {
  auto tab = window_.Tab(WindUI::TabConfig{}.Title("About").Icon("bird").ShowTabTitle(true));
  tab.Paragraph(WindUI::ElementConfig{}.Title("Where's my block is?")
      .Desc("By starstruck. Outlines every loaded block matching the Block ID you set, visible through walls. "
            "Built for Minecraft 1.26.70.3. If nothing is found, check the Status line and "
            "wheres_my_block_is_diag.txt."));
}

void BlockFinderUi::setStatus(int matchCount, const char* scannerState) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!built_ || countLabel_.ID() == 0) return;
  // SetTitle is proven on Route Walker's ProgressBar; UNVERIFIED on a Paragraph.
  countLabel_.SetTitle("Blocks found: " + std::to_string(matchCount) + "  |  " + (scannerState ? scannerState : ""));
}

} // namespace blockfinder
