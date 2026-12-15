# Where's my block is?

By **starstruck**. A Levi Launcher mod for Minecraft Bedrock (Android). Target: **1.26.70.3**
(`libminecraftpe.so` 1.26.70.03_RC2); also built against 1.26.66.01_RC0 in v1.0.0. Type a block ID
and every loaded block matching it gets a green (configurable) wireframe outline, visible through
walls.

UI is built with [WindUIBE](https://github.com/RealBatu20/WindUIBE) (MIT), same style as the
author's Route Walker mod.

## Build

Push to GitHub and let `.github/workflows/build.yml` run (Actions tab, or push a `v*` tag for a
release), or locally:

```
cmake -S . -B build-arm64-v8a -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_shared
cmake --build build-arm64-v8a --target levi_package
```

Produces `WheresMyBlockIs.levipack`. The WindUIBE levipack must also be installed and enabled in
Levi Launcher (the UI symbols are looked up at runtime from `libWindUI.so` by `WindUIShim.cpp`).
Upload the whole repo contents and delete the old `BlockFinderGameLink.cpp/.h` from GitHub - they
no longer exist and are no longer in `CMakeLists.txt`.

## How it works (v1.1.0)

1. `setupCamera` hook (same as Freecam / Route Walker): camera position + view direction each
   frame, drives the outline and the scan.
2. `BlockSourceGetBlock` hook: remembers the BlockSource the game itself uses near the camera
   (render thread first, any thread after ~6 s). No Actor/Dimension offsets needed.
3. Scan: calls the original `getBlock` for every position within the radius, every 500 ms.
4. Block names: the offset chain Block -> name is **discovered at runtime** from the air block's
   `minecraft:air` string and validated on real nearby blocks; the result is written to the diag
   file. Verdicts are cached per Block pointer.

## Status

Verified by static analysis of the 70.3 library: the three signatures (each matches exactly
once), the camera layout, and `BlockSourceGetBlock`'s arguments, return value and height fields.
Verified by host simulation (fake heap, tagged pointers, libc++ strings): the capture/discovery/
matching logic. **Not yet run on a device.** The Status line in the mod window says what stage it
is at: waiting for block data / learning block names / ready / cannot read block names.

## Diagnostics

`wheres_my_block_is_diag.txt` in the mod's data dir, in order: enable, overlay module registered,
WindUI symbols found, camera hook installed, scanner hook installed, `BlockSource captured ...`,
`name chain: ...` (or `name chain NOT found` plus a hex dump of the air block). Send it back if
nothing is outlined. Full notes: `Detail.md` in the Drive project folder.
