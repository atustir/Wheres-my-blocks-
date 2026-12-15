#include "BlockFinderOverlayCamera.h"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>
#include <vector>

#include "BlockFinderOverlayHud.h"
#include "BlockFinderScanner.h"

// Copied from Route Walker's RouteOverlayCamera.cpp. Signatures and detectLayout() checked against
// libminecraftpe.so 1.26.66.01_RC0 and 1.26.70.03_RC2 (70.3: owner 0x1100 -> pointA 0x61c). Read-only.
//
// Still open, same as Route Walker: fovYDeg/width/height have no confirmed source and are left
// at BlockFinderOverlayMath.h's compiled-in defaults (70 deg, 1920x1080). If the outlines are
// off-centre or the wrong size on the device, start there.

namespace blockfinder {
namespace {

constexpr const char* kLibrary = "libminecraftpe.so";

namespace sig {
constexpr std::string_view SetupCamera =
    "FF 03 04 D1 EE 3B 00 FD ED 33 08 6D EB 2B 09 6D E9 23 0A 6D FD 7B 0B A9 FA 67 0C A9 F8 5F 0D A9 "
    "F6 57 0E A9 F4 4F 0F A9 FD C3 02 91 59 D0 3B D5 F3 03 00 AA E0 03 01 AA 28 17 40 F9 F7 03 01 AA";
constexpr std::string_view MatrixTop = "0A ?? 42 A9 E8 03 00 AA 0B 04 40 F9 29 01 0A 8B";
} // namespace sig

namespace off {
constexpr std::size_t PointABase = 0x61c; // float[3], camera world position (Freecam's gPointAOffset)
constexpr std::size_t OwnerBase = 0x1100;
} // namespace off

using SetupCameraFn = void (*)(void*, void*, float);
using MatrixTopFn = float* (*)(void*);

SetupCameraFn gOriginal = nullptr;
MatrixTopFn gMatrixTop = nullptr;
std::size_t gPointAOffset = 0;
std::atomic_bool gInstalled{false};

std::mutex gMutex;
double gX = 0, gY = 0, gZ = 0, gYawDeg = 0, gPitchDeg = 0;
bool gValid = false;
std::chrono::steady_clock::time_point gLastUpdate{};
constexpr auto kStaleAfter = std::chrono::milliseconds(1500);

template <typename T>
T* field(void* base, std::size_t byteOffset) {
  return reinterpret_cast<T*>(static_cast<char*>(base) + byteOffset);
}

bool safeRead(const void* address, void* out, std::size_t size) {
  if (!address) return false;
  struct iovec local{out, size};
  struct iovec remote{const_cast<void*>(address), size};
  const long got = syscall(SYS_process_vm_readv, getpid(), &local, 1UL, &remote, 1UL, 0UL);
  if (got == static_cast<long>(size)) return true;
  if (got >= 0 || errno == EFAULT) return false;
  if (errno != ENOSYS && errno != EPERM) return false;
  const auto value = reinterpret_cast<std::uintptr_t>(address);
  if (value < 0x10000 || (value & 0x3) != 0) return false;
  std::memcpy(out, address, size);
  return true;
}

bool detectLayout(std::uintptr_t setupCamera) {
  const auto* code = reinterpret_cast<const std::uint32_t*>(setupCamera);
  constexpr std::size_t kWords = 0x700 / 4;
  std::size_t ownerOffset = 0;
  for (std::size_t i = 0; i < kWords; ++i) {
    const std::uint32_t w = code[i];
    if (!ownerOffset && (w & 0xFFC003E0u) == (0xF9400000u | (19u << 5))) {
      const std::size_t imm = ((w >> 10) & 0xFFFu) * 8u;
      if (imm == off::OwnerBase || imm == off::OwnerBase - 8) ownerOffset = imm;
    }
  }
  if (!ownerOffset) return false;
  const std::size_t shift = ownerOffset - off::OwnerBase;
  gPointAOffset = off::PointABase + shift;
  return true;
}

void setupCameraDetour(void* camera, void* context, float extra) {
  if (gOriginal) gOriginal(camera, context, extra);
  if (!camera || !context || !gMatrixTop || !gPointAOffset) return;

  float* m = gMatrixTop(context);
  if (!m) return;
  float pos[3];
  if (!safeRead(field<float>(camera, gPointAOffset), pos, sizeof(pos))) return;
  if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;

  constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
  const double fx = -static_cast<double>(m[2]);
  const double fy = -static_cast<double>(m[6]);
  const double fz = -static_cast<double>(m[10]);
  const double pitch = std::asin(std::clamp(-fy, -1.0, 1.0));
  const double yaw = std::atan2(-fx, fz);

  {
    std::lock_guard<std::mutex> lock(gMutex);
    gX = pos[0];
    gY = pos[1];
    gZ = pos[2];
    gYawDeg = yaw * kRadToDeg;
    gPitchDeg = pitch * kRadToDeg;
    gValid = true;
    gLastUpdate = std::chrono::steady_clock::now();
  }
  // Driven here (render thread, every frame) rather than a game-tick hook, same reasoning as
  // Route Walker's overlay: smoother, and no engine/tick hook is needed for this feature.
  // The scan itself is internally rate-limited (see BlockFinderScanner.cpp) so it does not run
  // on every single frame despite being called from here.
  tickScanner(gX, gY, gZ);
  tickOverlay();
}

} // namespace

bool overlayCameraReady() { return gInstalled.load(); }

bool overlayCamera(overlay::Camera& out) {
  std::lock_guard<std::mutex> lock(gMutex);
  if (!gValid || std::chrono::steady_clock::now() - gLastUpdate > kStaleAfter) return false;
  out.x = gX;
  out.y = gY;
  out.z = gZ;
  out.yawDeg = gYawDeg;
  out.pitchDeg = gPitchDeg;
  return true;
}

void installOverlayCameraHook() {
  if (gInstalled.load()) return;

  const std::vector<std::string> patterns{std::string(sig::SetupCamera), std::string(sig::MatrixTop)};
  const auto resolved = pl::memory::resolveSignatures(patterns, kLibrary);
  const auto find = [&](std::string_view pattern) -> std::uintptr_t {
    const auto it = resolved.find(std::string(pattern));
    return it != resolved.end() ? it->second : 0;
  };
  const std::uintptr_t setupCamera = find(sig::SetupCamera);
  const std::uintptr_t matrixTop = find(sig::MatrixTop);
  if (!setupCamera || !matrixTop || !detectLayout(setupCamera)) return;

  gMatrixTop = reinterpret_cast<MatrixTopFn>(matrixTop);
  if (pl::memory::hook(reinterpret_cast<void*>(setupCamera), reinterpret_cast<void*>(setupCameraDetour),
                        reinterpret_cast<void**>(&gOriginal)) != 0) {
    return;
  }
  gInstalled.store(true);
}

} // namespace blockfinder
