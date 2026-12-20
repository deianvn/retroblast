# RetroBlast — TV Emulator Frontend (Phase 0)

A controller-first, multi-console emulator frontend built for the living room (**Android TV / Google TV** and **Apple TV / tvOS** only).

## Highlights

- **Shared C++20 + SDL3 + `kit2d` v0.7 + `KitFS` architecture**: Uses `kit2d` (`v0.7`, `KIT2D_BACKEND=external`) for portable 2D UI/viewport primitives and `KitFS` (`KitFS::kitfs` + `KitFS::ui`) for protocol-agnostic Local / WebDAV / FTP / SMB file browsing, ROM materialization, and per-core ROM folder configuration while keeping libretro emulation timing, GPU streaming frames, audio pacing, and raw multi-gamepad discovery decoupled in RetroBlast's own host and platform layers.
- **Bundled NES core (`libretro-fceumm`)**: Supports dynamic loading (`.dylib` / `.so` / tvOS `.framework`) and static linkage (`-DRETROBLAST_STATIC_CORES=ON`).
- **Non-negotiable living-room UX foundations**:
  - Console-first navigation (`NES` auto-selects FCEUmm), plus TV-first KitFS file browsing to launch ROMs directly or set a ROMs folder per specific core (Local, WebDAV, FTP, SMB).
  - One shared Controls screen & 10-step guided Mapping Wizard with original NES controller diagram, press-then-release capture, drift/other-device filtering, conflict clearing, cancel restoration, and frontend Turbo A/B.
  - PlayStation-style Controller Assignment before every game (independent tracking of identical gamepads such as two DualShock 4 controllers, self-assignment, explicit swap, disconnect/reconnect).
  - Simple grouped NES Game Genie cheats with a custom uppercase `APZLGITYEOXUKSVN` keyboard (no OS keyboard crashes) and automatic reapplication on restart/load.
  - Separated atomic storage for battery saves, visual save states, cheats, profiles, per-core ROM folders/mounts, and tvOS cache-eviction detection.

## Build & Test (Desktop Development Harness)

```sh
git submodule update --init --recursive
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Launch with a user-provided `.nes` ROM (local path or KitFS URI) or pre-configured core ROMs folder:

```sh
./build/retroblast --rom /path/to/your-game.nes
./build/retroblast --roms-dir fceumm=/path/to/nes-roms --mount "Retro NAS=smb://192.168.1.50/Games" --fs-encoding cp1251
```

## Platform Targets

- **Android TV / Google TV (ARM64, Leanback TV only)**: see `targets/android-tv/README.md`
- **Apple TV (native tvOS, Metal, GCController)**: see `targets/tvos/README.md`
- **Architecture & Licensing**: see `docs/ARCHITECTURE.md` and `docs/LICENSES.md`
