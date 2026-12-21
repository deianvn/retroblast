# RetroBlast — TV Emulator Frontend

Licensed under **GPL-3.0-or-later**. See [LICENSE](LICENSE), [NOTICE](NOTICE) and
[third-party licenses and redistribution instructions](docs/LICENSES.md).

KitFS ROM browsing filters files using the selected console adapter's supported
extensions, while keeping ZIPs and folders available. The picker supplies a
custom Play action and keeps folder favourites; file-management actions are
disabled. Folder selection shows directories only. Holding Up/Down continues
moving selection, and Kit2D's optional text module supplies smooth browser fonts.

A controller-first, multi-console emulator frontend built for the living room (**Android TV / Google TV** and **Apple TV / tvOS** only).

## Highlights

- **Shared C++20 + SDL3 + `kit2d` v0.7 + `KitFS` architecture**: Uses `kit2d` (`v0.7`, `KIT2D_BACKEND=external`) for portable 2D UI/viewport primitives and `KitFS` (`KitFS::kitfs` + `KitFS::ui`) for protocol-agnostic Local / WebDAV / FTP / SMB file browsing, direct ROM reading, and per-core ROM folder configuration while keeping libretro emulation timing, GPU streaming frames, audio pacing, and raw multi-gamepad discovery decoupled in RetroBlast's own host and platform layers.
- **Bundled NES core (`libretro-fceumm`)**: Supports dynamic loading (`.dylib` / `.so` / tvOS `.framework`) and static linkage (`-DRETROBLAST_STATIC_CORES=ON`).
- **Non-negotiable living-room UX foundations**:
  - Consistent 28-pixel menu text (twice the former standard size), taller rows, width-aware UTF-8 labels and responsive paging, including the KitFS source browser.
  - Vertical starting menu: NES, SNES, Sega Genesis, Nintendo 64, PlayStation, Game Boy Advance, Game Boy and Game Boy Color, followed by a separated **Reconfigure Navigation** entry at the bottom. Choose a console to load its default core and open **ROMs / Configure Controller / Video / Settings**. Default native builds bundle FCEUmm, bsnes 2014 Performance, BlastEm, mGBA, SwanStation and ParaLLEl-N64.
  - Lists use the available page height instead of a fixed entry limit, with space reserved for an open cheat keyboard.
  - **ROMs**: highlighted full list, Up/Down to select, Right/Left for next/previous page, and **Change Source Directory** (also the Menu shortcut) using KitFS Local / WebDAV / FTP / SMB sources. Listings use directory metadata only; ROM contents and identity are read when a game is selected. Plain ROMs and ZIPs (stored or deflated, including nested filenames) load from their original source into memory; ZIPs with multiple games show a game picker. The bundled FCEUmm core accepts raw ROM bytes. File-based cores with libretro VFS support stream seekable remote files directly through KitFS, including PlayStation CUE track companions. Other file-based cores use a session temporary file; local files stay at their source. No ROM is imported into app storage. Saves remain tied to the decompressed ROM identity, shared by plain and zipped copies.
  - **Video**: per-core saved aspect ratio, integer scaling, nearest/linear filtering, plus the core's advertised video, graphics, system and accuracy options (palette, overscan, NTSC filtering, sprite limits, etc., according to core capabilities). Settings that initialize at ROM load apply on the next launch.
  - New gamepads immediately enter a separate three-step **Navigation** setup for OK, Back and the in-game menu hotkey, each captured by a continuous two-second hold with a filling progress bar. Profiles persist independently of emulator bindings; known controllers reuse their saved navigation on reconnect. During gameplay, setup pauses the game, then opens player-side assignment and returns to the pause dialog; gameplay resumes only when requested.
  - **Configure Controller** detects the entering gamepad and shows two sections on the same page: **Buttons** above and **Analog** below. Up/Down selects a section; OK starts its independent wizard inline. Both diagrams remain visible. Button diagrams omit analog sticks; NES/SNES/Sega/GB/GBC/GBA and N64 show one stick in the analog section, PS1 shows two. PS1 stick clicks (L3/R3) are configured with the sticks. Two-second holds, release protection and a separate review/save apply to each section. Saving or cancelling one preserves the other's bindings. Select and Start remain last in the buttons wizard. Keyboard Escape / remote Back cancels the active wizard; Left/Right moves back/skips.
  - **In-game menu**: **Resume / Save / Load / Reset / Cheats / Close**. Back always resumes the game directly. Reset restarts the game and resumes while preserving saves and reapplying cheats. Cheats are available here for the active game.
  - **Save history**: Save appends a new entry every time; Load lists all entries newest first and first saves current progress as a recovery checkpoint. Retains the latest 20 entries per game by default, removing oldest entries only after the new state is written. Each emulator has its own limit (1–1000) in **Settings**; lowering the limit rotates its existing game histories immediately.
  - **Navigation → Menu Hotkey**: hold one button or any combination together for two seconds, then release; the same capture handles both automatically. Supports L3/R3 and PS4/PS5 touchpad clicks (press until the pad clicks). Saved per controller and used across emulators. Navigation OK/Back buttons can also be assigned to game controls; their menu actions are disabled while recording. Only the single-button in-game menu hotkey is reserved and cannot be assigned. Combination hotkey buttons remain individually available for game controls; the held combination is rejected. Controller menu actions cannot cancel or skip capture. Keyboard Escape / remote Back cancels setup. PS4 touchpad-click availability depends on the receiver mode. Verified on macOS with an 8BitDo USB Wireless Adapter 2: hold **Share + L1 for 3 seconds** to select Switch mode; the PS4 touchpad click is then forwarded as the Switch **Capture** button (`misc1`). Record that button in Navigation → Menu Hotkey by holding the touchpad click for two seconds and releasing. Changing receiver mode changes its reported controller identity, so navigation/game mappings may need to be configured again. See [8BitDo’s mode-switch instructions](https://support.8bitdo.com/Manual/USB-Adapter-2/ps4-switch.html). Direct USB/Bluetooth is another option.
  - **L3/R3 for Select/Start**: stick motion cannot steal those button captures. Unknown joysticks retain distinct raw button identities, and partially mapped SDL gamepads retain their unmapped buttons, including stick clicks.
  - Shared guided Mapping Wizard with original NES controller diagram, two-second holds with a filling progress bar, automatic advance and release protection, drift/other-device filtering, conflict clearing, cancel restoration, and frontend Turbo A/B.
  - PlayStation-style Controller Assignment before every game (independent tracking of identical gamepads such as two DualShock 4 controllers, self-assignment, explicit swap, disconnect/reconnect).
  - **In-game Cheats**: use a custom uppercase `APZLGITYEOXUKSVN` keyboard for NES Game Genie codes. Add consecutive codes to create one composite group, then Start/Back to finish. Select toggles a group, Right appends a code, Left deletes the group, and Menu starts a new group. Saved groups reapply automatically on restart/load.
  - Separated atomic storage for battery saves, visual save states, cheats, profiles, per-core ROM folders/mounts, and tvOS cache-eviction detection.

## Build & Test (Desktop Development Harness)

```sh
git submodule update --init --recursive
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Launch with a user-provided console ROM (local path or KitFS URI) or pre-configured core ROMs folder:

```sh
./build/retroblast --rom /path/to/your-game.nes
./build/retroblast --roms-dir fceumm=/path/to/nes-roms --mount "Retro NAS=smb://192.168.1.50/Games" --fs-encoding cp1251
```

## Platform Targets

- **Android TV / Google TV (ARM64, Leanback TV only)**: see `targets/android-tv/README.md`
- **Apple TV (native tvOS, Metal, GCController)**: see `targets/tvos/README.md`
- **Architecture & Licensing**: see `docs/ARCHITECTURE.md` and `docs/LICENSES.md`

## Additional console cores

| Console | Core | Main formats |
|---|---|---|
| SNES | bsnes 2014 Performance | SFC, SMC, FIG, SWC, ZIP |
| Sega Mega Drive / Genesis | BlastEm | MD, GEN, BIN, SMD, ZIP |
| Game Boy / Game Boy Color | mGBA | GB, GBC, ZIP |
| Game Boy Advance | mGBA | GBA, ZIP |
| PlayStation | SwanStation | CUE + companion tracks, CHD, PBP, ISO, M3U, PS-EXE |
| Nintendo 64 | ParaLLEl-N64 (Angrylion software) | Z64, N64, V64, ZIP |

Each console has separate ROM sources, controller profiles, video settings,
cheats and saves. The pause menu adds **P1/P2/... Analog for D-pad: On/Off**
for assigned controllers with a saved, complete stick mapping. OK toggles it;
Left disables it and Right enables it. Preferences persist per controller and
console, keeping native analog movement on PS1/N64 independent. Unconfigured,
partial and unassigned mappings do not add a menu entry. PS1 uses DualShock with left/right analog axes and L3/R3;
N64 uses a proportional stick plus independent C-buttons (default: right stick).
Controller assignment adapts to one, two or four ports. Select and Start remain
last in the mapping wizard. Native analog inputs use dead-zone calibration.

macOS/Linux native builds download pinned source revisions on their first build
and stage libraries in `build/cores`. Disable this with
`-DRETROBLAST_BUILD_ADDITIONAL_CORES=OFF` to use your own cores, or provide
`-DRETROBLAST_PREBUILT_CORE_DIR=/path/to/cores` for a target-specific build.
Android instructions are in [targets/android-tv/README.md](targets/android-tv/README.md).
The new cores have not yet been packaged as static or signed tvOS frameworks.

PS1 and N64 currently use software rendering. Their performance depends on the
hardware; the frontend does not yet provide libretro OpenGL/Vulkan contexts.
PS1 disc ZIPs are excluded to avoid dropping CUE companion tracks. Keep their
files together, or use CHD. Disc saves are identified by their source URI, so
moving a disc changes its save lookup; cartridge identities use ROM contents.
