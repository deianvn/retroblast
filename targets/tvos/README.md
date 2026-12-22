# Apple TV (tvOS) Target

Native **tvOS (`appletvos`, `arm64`)** target for Apple TV 4K (2nd generation and newer).
iPhone and iPad (`iOS`) builds are explicitly rejected at CMake configure time and in `Info.plist`.

## Configure & Build (Xcode Generator)

### Option A: Static NES Core (Phase 0 Default)

```sh
cmake -S . -B build-tvos -G Xcode \
  -DCMAKE_TOOLCHAIN_FILE=targets/tvos/toolchain-tvos.cmake \
  -DRETROBLAST_STATIC_CORES=ON
cmake --build build-tvos --config Release -- -destination 'generic/platform=tvOS'
```

### Option B: Embedded Signed Framework (Multi-Core Evaluation)

```sh
cmake -S . -B build-tvos-fw -G Xcode \
  -DCMAKE_TOOLCHAIN_FILE=targets/tvos/toolchain-tvos.cmake \
  -DRETROBLAST_STATIC_CORES=OFF \
  -DRETROBLAST_TVOS_EMBEDDED_FRAMEWORKS=ON
```

## tvOS Constraints Verified in Phase 0

- **Metal rendering**: SDL3 renderer uses Metal on tvOS (`UIRequiredDeviceCapabilities` includes `metal`).
- **Storage eviction**: Large ROM/BIOS files are placed under `NSCachesDirectory`, while small saves, cheats, controller profiles, and library index live under `NSApplicationSupportDirectory` (with `LibraryIndex::verifyFilesAndFlagEvicted()` detecting OS purges cleanly).
- **Controllers & Remote**: `Info.plist` enables `ExtendedGamepad` and `MicroGamepad` (`GCSupportsControllerUserInteraction = true`, `GCSupportsMultipleMicroGamepads = true`).
- **Signing & App Review**: No user-facing core downloader; bundled cores must be signed with the app's team certificate and reviewed against each core's license (see `docs/LICENSES.md`).

## PS1, Genesis and N64 cores

With `RETROBLAST_BUILD_ADDITIONAL_CORES=ON` (default), Mupen64Plus-Next, ares Mega Drive, Beetle PSX and
PCSX-ReARMed are built as separate bundled frameworks. This also works when
FCEUmm is linked statically: the libretro exports stay isolated in their frameworks.
Xcode embeds and signs each framework on copy with the app's selected team.
No runtime core download, JIT entitlement or executable-memory allocation is
needed by these interpreter builds. Next uses GLideN64 through Kit2D's offscreen
OpenGL ES 3 context; the frontend can still use its usual Metal renderer.
OpenGL ES is deprecated on Apple platforms, and device performance must be tested.
Set `DEVELOPER_DIR` to the Xcode
installation when the system's active developer directory is CommandLineTools.

To build just these frameworks:

```sh
python3 scripts/build_cores.py --platform tvos --only mednafen_psx pcsx_rearmed ares_md mupen64plus_next \
  --build-dir build/tvos-cores --output-dir build/tvos-frameworks
```

This describes technical packaging, not App Store or licensing approval. See
[the GPLv2 migration audit](../../docs/GPLV2-MIGRATION.md).

When a tvOS libcurl package is unavailable, pass `-DKITFS_ENABLE_CURL=OFF` to
build the SMB/local-storage configuration. This disables optional HTTP/FTP
backends; SMB still uses the bundled libsmb2 implementation. The unsigned
validation build uses this setting and does not establish on-device playback
performance or store eligibility.
