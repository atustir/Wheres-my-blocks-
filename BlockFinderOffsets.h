#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

// Verified by byte scan: unique hit in 1.26.66.01_RC0 (0x10371e7c) and 1.26.70.03_RC2 (0xfc9f8c4).
// Re-scan if the game updates (see Detail.md).

namespace blockfinder::offsets {

struct BlockPos {
  int x;
  int y;
  int z;
};

namespace sig {
constexpr std::string_view BlockSourceGetBlock =
    "?? ?? ?? D1 ?? ?? ?? A9 ?? ?? ?? A9 ?? ?? ?? A9 ?? ?? ?? 91 56 D0 3B D5 ?? ?? ?? F9 ?? ?? ?? F9 "
    "?? ?? ?? B9 ?? ?? ?? 79 1F 01 09 6B ?? ?? ?? 54 ?? ?? ?? 79 F3 03 00 AA 1F 01 09 6B ?? ?? ?? 54 E0 03 00 91";
} // namespace sig

// BlockSource int16 height fields, read by BlockSourceGetBlock itself (ldrsh): same in 66.1 and 70.3.
inline constexpr std::size_t BlockSourceMaxHeight = 0x40;
inline constexpr std::size_t BlockSourceMinHeight = 0x42;

// x1 is dereferenced as BlockPos* ([x1,#4] = y); the third argument is ignored by the game.
// y outside the BlockSource height range returns the air Block without touching a chunk.
using BlockSourceGetBlockFn = const void* (*)(void*, const BlockPos*, std::int32_t);

} // namespace blockfinder::offsets
