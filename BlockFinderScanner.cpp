#include "BlockFinderScanner.h"

#include <pl/Mod.hpp>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <pthread.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "BlockFinderOffsets.h"
#include "BlockFinderState.h"

// BlockSource comes from hooking BlockSourceGetBlock (no Actor/Dimension offsets). Block names
// are read through a chain discovered at runtime from the air block's "minecraft:air" string.
// All scan state below is only touched from tickScanner (render thread) under gScanMutex.

namespace blockfinder {
namespace {

using offsets::BlockPos;
using offsets::BlockSourceGetBlockFn;
using Clock = std::chrono::steady_clock;

constexpr const char* kLibrary = "libminecraftpe.so";
constexpr int kMaxMatches = 150;
constexpr int kNear = 48;
constexpr std::uint32_t kFreshFrames = 60;
constexpr std::uint32_t kRelaxAfterFrames = 360;
constexpr std::int64_t kFrameGapResetMs = 1000;
constexpr std::size_t kObjBytes = 0x400;
constexpr int kAirY = 30000;
constexpr int kMaxDiscoverLogs = 4;
constexpr auto kScanInterval = std::chrono::milliseconds(500);

enum Status : int { kStarting, kWaitSource, kFindingNames, kNameFailed, kReady, kHookFailed };
enum class StrLayout { Default, Alternate };

struct Chain {
  int hops = 0;
  std::size_t hop[2] = {0, 0};
  std::size_t str = 0;
  StrLayout layout = StrLayout::Default;
};

BlockSourceGetBlockFn gOriginal = nullptr;
std::atomic_bool gInstalled{false};
std::atomic_bool gHookFailed{false};
std::atomic_bool gActive{true};
std::atomic<int> gStatus{kStarting};

std::atomic<std::uintptr_t> gRenderThread{0};
std::atomic_bool gAnyThread{false};
std::atomic<int> gCamX{0};
std::atomic<int> gCamY{0};
std::atomic<int> gCamZ{0};
std::atomic<std::uint32_t> gFrame{0};
std::atomic<std::uint32_t> gSeenFrame{0};
std::atomic<std::int64_t> gLastTickMs{0};
std::atomic<void*> gSource{nullptr};

std::mutex gScanMutex;
Clock::time_point gLastScan{};
Clock::time_point gLastDiscover{};
std::uint32_t gStartFrame = 0;
void* gLastSource = nullptr;
int gSourceLogs = 0;
int gHeightLogs = 0;
int gDiscoverAttempts = 0;
int gDiscoverLogs = 0;
bool gChainReady = false;
Chain gChain;
const void* gAir = nullptr;
std::string gCacheTarget;
std::unordered_map<const void*, bool> gMatchCache;

void diag(const char* line) {
  auto* mod = ll::mod::NativeMod::current();
  if (!mod) return;
  std::error_code ec;
  std::filesystem::create_directories(mod->getDataDir(), ec);
  std::ofstream out(mod->getDataDir() / "wheres_my_block_is_diag.txt", std::ios::app);
  if (out) out << line << '\n';
}

void diagf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void diagf(const char* fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  diag(buf);
}

unsigned long long addr(const void* p) {
  return static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(p));
}

bool safeRead(const void* address, void* out, std::size_t size) {
  if (!address) return false;
  const auto value = reinterpret_cast<std::uintptr_t>(address);
  struct iovec local{out, size};
  struct iovec remote{reinterpret_cast<void*>(value & 0x00FFFFFFFFFFFFFFull), size};
  const long got = syscall(SYS_process_vm_readv, getpid(), &local, 1UL, &remote, 1UL, 0UL);
  if (got == static_cast<long>(size)) return true;
  if (got >= 0 || errno == EFAULT) return false;
  if (errno != ENOSYS && errno != EPERM) return false;
  if (value < 0x10000 || (value & 0x3) != 0) return false;
  std::memcpy(out, address, size);
  return true;
}

bool plausible(std::uint64_t v) {
  return (v & 0x00FF000000000000ull) == 0 && (v & 0x0000FFFFFFFFFFFFull) >= 0x10000 && (v & 7) == 0;
}

bool within(int a, int b) {
  const std::int64_t d = static_cast<std::int64_t>(a) - b;
  return d >= -kNear && d <= kNear;
}

const void* getBlockDetour(void* source, const BlockPos* pos, std::int32_t layer) {
  if (source && pos && gActive.load(std::memory_order_relaxed)) {
    const bool onRender =
        static_cast<std::uintptr_t>(pthread_self()) == gRenderThread.load(std::memory_order_relaxed);
    if ((onRender || gAnyThread.load(std::memory_order_relaxed)) &&
        within(pos->x, gCamX.load(std::memory_order_relaxed)) &&
        within(pos->y, gCamY.load(std::memory_order_relaxed)) &&
        within(pos->z, gCamZ.load(std::memory_order_relaxed))) {
      gSource.store(source, std::memory_order_relaxed);
      gSeenFrame.store(gFrame.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
  }
  return gOriginal(source, pos, layer);
}

bool readObject(const void* p, std::uint8_t* buf) {
  if (safeRead(p, buf, kObjBytes)) return true;
  bool any = false;
  for (std::size_t o = 0; o < kObjBytes; o += 0x40) {
    if (safeRead(static_cast<const char*>(p) + o, buf + o, 0x40)) {
      any = true;
    } else {
      std::memset(buf + o, 0, 0x40);
    }
  }
  return any;
}

bool readStdString(const void* at, StrLayout layout, std::string& out) {
  unsigned char raw[24];
  if (!safeRead(at, raw, sizeof(raw))) return false;
  std::uint64_t size = 0;
  std::uint64_t ptr = 0;
  const unsigned char* inl = nullptr;
  if (layout == StrLayout::Default) {
    if (raw[0] & 1u) {
      std::memcpy(&size, raw + 8, 8);
      std::memcpy(&ptr, raw + 16, 8);
    } else {
      size = raw[0] >> 1;
      inl = raw + 1;
    }
  } else if (raw[23] & 0x80u) {
    std::memcpy(&ptr, raw, 8);
    std::memcpy(&size, raw + 8, 8);
  } else {
    size = raw[23];
    inl = raw;
  }
  if (size == 0 || size > 128) return false;
  if (inl) {
    if (size > 22) return false;
    out.assign(reinterpret_cast<const char*>(inl), static_cast<std::size_t>(size));
    return true;
  }
  if (!plausible(ptr)) return false;
  std::string buf(static_cast<std::size_t>(size), '\0');
  if (!safeRead(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(ptr)), buf.data(), buf.size())) {
    return false;
  }
  out = std::move(buf);
  return true;
}

bool validName(const std::string& n) {
  if (n.size() < 3 || n.size() > 100) return false;
  const std::size_t colon = n.find(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= n.size()) return false;
  for (const unsigned char c : n) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == ':' || c == '.' ||
                    c == '-';
    if (!ok) return false;
  }
  return true;
}

bool readName(const void* block, const Chain& c, std::string& out) {
  const char* obj = static_cast<const char*>(block);
  for (int i = 0; i < c.hops; ++i) {
    std::uint64_t next = 0;
    if (!safeRead(obj + c.hop[i], &next, sizeof(next)) || !plausible(next)) return false;
    obj = reinterpret_cast<const char*>(static_cast<std::uintptr_t>(next));
  }
  return readStdString(obj + c.str, c.layout, out);
}

void addHits(const std::uint8_t* buf, const Chain& base, std::vector<Chain>& out) {
  static constexpr char kAir[] = "minecraft:air";
  constexpr std::size_t n = sizeof(kAir) - 1;
  for (std::size_t s = 0; s + 24 <= kObjBytes; s += 8) {
    Chain c = base;
    c.str = s;
    if (static_cast<std::size_t>(buf[s]) == (n << 1) && std::memcmp(buf + s + 1, kAir, n) == 0 &&
        buf[s + 1 + n] == 0) {
      c.layout = StrLayout::Default;
      out.push_back(c);
    } else if (std::memcmp(buf + s, kAir, n) == 0 && buf[s + n] == 0 && buf[s + 23] == n) {
      c.layout = StrLayout::Alternate;
      out.push_back(c);
    }
  }
}

// Candidates with 0 and 1 pointer hops (maxHops 1), or additionally 2 hops (maxHops 2).
void discoverCandidates(const void* air, int maxHops, std::vector<Chain>& out) {
  struct Level1 {
    std::size_t off;
    std::vector<std::uint8_t> bytes;
  };
  std::vector<std::uint8_t> b0(kObjBytes);
  if (!readObject(air, b0.data())) return;
  addHits(b0.data(), Chain{}, out);

  std::unordered_set<std::uint64_t> seen;
  std::vector<Level1> level1;
  for (std::size_t a = 0; a < kObjBytes; a += 8) {
    std::uint64_t v = 0;
    std::memcpy(&v, b0.data() + a, 8);
    if (!plausible(v) || !seen.insert(v).second) continue;
    Level1 l{a, std::vector<std::uint8_t>(kObjBytes)};
    if (!readObject(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(v)), l.bytes.data())) continue;
    Chain c;
    c.hops = 1;
    c.hop[0] = a;
    addHits(l.bytes.data(), c, out);
    level1.push_back(std::move(l));
  }
  if (maxHops < 2) return;
  std::vector<std::uint8_t> b2(kObjBytes);
  for (const Level1& l : level1) {
    for (std::size_t b = 0; b < kObjBytes; b += 8) {
      std::uint64_t v = 0;
      std::memcpy(&v, l.bytes.data() + b, 8);
      if (!plausible(v) || !seen.insert(v).second) continue;
      if (!readObject(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(v)), b2.data())) continue;
      Chain c;
      c.hops = 2;
      c.hop[0] = l.off;
      c.hop[1] = b;
      addHits(b2.data(), c, out);
    }
  }
}

std::vector<const void*> collectSamples(void* source) {
  std::vector<const void*> out;
  const int cx = gCamX.load();
  const int cy = gCamY.load();
  const int cz = gCamZ.load();
  for (int dy = -8; dy <= 8 && out.size() < 8; ++dy) {
    for (int dx = -8; dx <= 8 && out.size() < 8; ++dx) {
      for (int dz = -8; dz <= 8 && out.size() < 8; ++dz) {
        const BlockPos p{cx + dx, cy + dy, cz + dz};
        const void* b = gOriginal(source, &p, 0);
        if (b && b != gAir && std::find(out.begin(), out.end(), b) == out.end()) out.push_back(b);
      }
    }
  }
  return out;
}

void logAirDump(const void* air) {
  std::uint8_t raw[0x100];
  if (!safeRead(air, raw, sizeof(raw))) {
    diag("air block dump: unreadable");
    return;
  }
  for (std::size_t row = 0; row < sizeof(raw); row += 16) {
    char line[128];
    int n = std::snprintf(line, sizeof(line), "air+%03zx:", row);
    for (std::size_t i = 0; i < 16 && n > 0 && static_cast<std::size_t>(n) < sizeof(line) - 4; ++i) {
      n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %02x", raw[row + i]);
    }
    diag(line);
  }
}

void acceptChain(const Chain& c, const std::unordered_set<std::string>& names, std::size_t samples, bool weak) {
  gChain = c;
  gChainReady = true;
  std::string list;
  for (const auto& n : names) {
    if (list.size() > 160) break;
    list += (list.empty() ? "" : ", ") + n;
  }
  diagf("name chain%s: hops=%d off=[0x%zx,0x%zx] str=0x%zx layout=%s samples=%zu names={%s}",
        weak ? " (WEAK, <2 distinct names to check)" : "", c.hops, c.hop[0], c.hop[1], c.str,
        c.layout == StrLayout::Default ? "default" : "alternate", samples, list.c_str());
}

bool tryDiscover(void* source) {
  ++gDiscoverAttempts;
  const BlockPos high{gCamX.load(), kAirY, gCamZ.load()};
  const void* air = gOriginal(source, &high, 0);
  if (!air) {
    if (gDiscoverLogs++ < kMaxDiscoverLogs) diag("name chain: air block lookup returned null");
    return false;
  }
  gAir = air;

  std::vector<const void*> samples{air};
  for (const void* s : collectSamples(source)) samples.push_back(s);

  const auto evaluate = [&](const Chain& c, std::unordered_set<std::string>& names) {
    names.clear();
    for (const void* s : samples) {
      std::string n;
      if (!readName(s, c, n) || !validName(n)) return false;
      names.insert(n);
    }
    return true;
  };

  std::vector<Chain> weak;
  std::size_t total = 0;
  for (int maxHops = 1; maxHops <= 2; ++maxHops) {
    std::vector<Chain> cands;
    discoverCandidates(air, maxHops, cands);
    total += cands.size();
    for (const Chain& c : cands) {
      if (maxHops == 2 && c.hops < 2) continue;
      std::unordered_set<std::string> names;
      if (!evaluate(c, names)) continue;
      if (names.size() >= 2) {
        acceptChain(c, names, samples.size(), false);
        return true;
      }
      weak.push_back(c);
    }
  }
  if (!weak.empty() && gDiscoverAttempts >= 5) {
    std::unordered_set<std::string> names;
    evaluate(weak.front(), names);
    acceptChain(weak.front(), names, samples.size(), true);
    return true;
  }
  if (gDiscoverLogs++ < kMaxDiscoverLogs) {
    diagf("name chain NOT found: air=0x%llx candidates=%zu weak=%zu samples=%zu attempt=%d", addr(air), total,
          weak.size(), samples.size(), gDiscoverAttempts);
    if (gDiscoverLogs == 1) logAirDump(air);
  }
  return false;
}

bool isMatch(const void* block, const std::string& target) {
  if (block == gAir) return false;
  const auto it = gMatchCache.find(block);
  if (it != gMatchCache.end()) return it->second;
  std::string name;
  const bool ok = readName(block, gChain, name) && name == target;
  if (gMatchCache.size() > 20000) gMatchCache.clear();
  gMatchCache.emplace(block, ok);
  return ok;
}

std::string normalizeTarget(std::string v) {
  const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
  v.erase(v.begin(), std::find_if(v.begin(), v.end(), notSpace));
  v.erase(std::find_if(v.rbegin(), v.rend(), notSpace).base(), v.end());
  std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return std::tolower(c); });
  if (v.find(':') == std::string::npos) v = "minecraft:" + v;
  return v;
}

} // namespace

void installScannerHook() {
  if (gInstalled.load() || gHookFailed.load()) return;
  const std::vector<std::string> patterns{std::string(offsets::sig::BlockSourceGetBlock)};
  const auto resolved = pl::memory::resolveSignatures(patterns, kLibrary);
  const auto it = resolved.find(patterns[0]);
  if (it == resolved.end() || !it->second) return;
  if (pl::memory::hook(reinterpret_cast<void*>(it->second), reinterpret_cast<void*>(getBlockDetour),
                       reinterpret_cast<void**>(&gOriginal)) != 0) {
    gHookFailed.store(true);
    gStatus.store(kHookFailed);
    diag("BlockSourceGetBlock hook FAILED");
    return;
  }
  gInstalled.store(true);
}

bool scannerReady() { return gInstalled.load(); }

void setScannerActive(bool active) { gActive.store(active); }

const char* scannerStatus() {
  switch (gStatus.load()) {
    case kWaitSource: return "waiting for block data (be in a world)";
    case kFindingNames: return "learning block names";
    case kNameFailed: return "cannot read block names (see diag file)";
    case kReady: return "ready";
    case kHookFailed: return "hook failed (see diag file)";
    default: return "starting";
  }
}

void tickScanner(double camX, double camY, double camZ) {
  gRenderThread.store(static_cast<std::uintptr_t>(pthread_self()), std::memory_order_relaxed);
  gCamX.store(static_cast<int>(std::floor(camX)), std::memory_order_relaxed);
  gCamY.store(static_cast<int>(std::floor(camY)), std::memory_order_relaxed);
  gCamZ.store(static_cast<int>(std::floor(camZ)), std::memory_order_relaxed);
  const std::uint32_t frame = gFrame.fetch_add(1, std::memory_order_relaxed) + 1;
  const std::int64_t nowMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
  const std::int64_t prevMs = gLastTickMs.exchange(nowMs, std::memory_order_relaxed);
  if (prevMs != 0 && nowMs - prevMs > kFrameGapResetMs) {
    gSource.store(nullptr);
    gSeenFrame.store(0);
  }

  if (!gActive.load() || !gInstalled.load()) return;
  std::unique_lock<std::mutex> lock(gScanMutex, std::try_to_lock);
  if (!lock.owns_lock()) return;

  const auto now = Clock::now();
  if (now - gLastScan < kScanInterval) return;
  gLastScan = now;

  const Snapshot snap = BlockFinderState::instance().snapshot();
  if (!snap.settings.enabled) return;

  if (gStartFrame == 0) gStartFrame = frame;
  void* source = gSource.load();
  if (!source || frame - gSeenFrame.load() > kFreshFrames) {
    gStatus.store(kWaitSource);
    if (!gAnyThread.load() && frame - gStartFrame > kRelaxAfterFrames) {
      gAnyThread.store(true);
      diag("no BlockSource seen from the render thread near the camera - now accepting any thread");
    }
    return;
  }
  std::int16_t maxH = 0;
  std::int16_t minH = 0;
  if (!safeRead(static_cast<const char*>(source) + offsets::BlockSourceMaxHeight, &maxH, sizeof(maxH)) ||
      !safeRead(static_cast<const char*>(source) + offsets::BlockSourceMinHeight, &minH, sizeof(minH)) ||
      minH >= maxH || maxH - minH > 2048 || ((maxH - minH) & 15) != 0) {
    if (gHeightLogs++ < 3) {
      diagf("BlockSource 0x%llx failed height sanity check (min=%d max=%d) - not scanning it", addr(source), minH, maxH);
    }
    gSource.store(nullptr);
    gStatus.store(kWaitSource);
    return;
  }
  if (source != gLastSource) {
    gLastSource = source;
    gMatchCache.clear();
    if (gSourceLogs++ < 6) {
      diagf("BlockSource captured: 0x%llx (%s) heights %d..%d", addr(source),
            gAnyThread.load() ? "any thread" : "render thread", minH, maxH);
    }
  }

  if (!gChainReady) {
    const auto interval = std::chrono::milliseconds(gDiscoverAttempts < 5 ? 2000 : 10000);
    if (now - gLastDiscover < interval) return;
    gLastDiscover = now;
    gStatus.store(gDiscoverAttempts >= 3 ? kNameFailed : kFindingNames);
    if (!tryDiscover(source)) return;
  }
  gStatus.store(kReady);

  const std::string target = normalizeTarget(snap.settings.targetBlock);
  if (target != gCacheTarget) {
    gCacheTarget = target;
    gMatchCache.clear();
  }
  const int radius = std::clamp(snap.settings.radius, 4, 24);
  const int cx = static_cast<int>(std::floor(camX));
  const int cy = static_cast<int>(std::floor(camY));
  const int cz = static_cast<int>(std::floor(camZ));

  std::vector<BlockPosition> matches;
  for (int by = cy - radius; by <= cy + radius && static_cast<int>(matches.size()) < kMaxMatches; ++by) {
    for (int bx = cx - radius; bx <= cx + radius && static_cast<int>(matches.size()) < kMaxMatches; ++bx) {
      for (int bz = cz - radius; bz <= cz + radius && static_cast<int>(matches.size()) < kMaxMatches; ++bz) {
        const BlockPos pos{bx, by, bz};
        const void* block = gOriginal(source, &pos, 0);
        if (block && isMatch(block, target)) matches.push_back(BlockPosition{bx, by, bz});
      }
    }
  }
  BlockFinderState::instance().setMatches(std::move(matches));
}

} // namespace blockfinder
