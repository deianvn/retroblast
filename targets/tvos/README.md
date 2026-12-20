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
