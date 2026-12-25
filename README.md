# RetroBlast — TV Emulator Frontend

**AI agents and tutorial authors:** start with the maintained
[menu reference and step-by-step tutorial guide](README_AGENTS.md).
[AGENTS.md](AGENTS.md) requires keeping it synchronized with menu changes.

Owner-controlled original code is **MIT**; upstream cores/dependencies retain
their licenses. The combined application is **not all MIT**. ClownMDEmu is an
opt-in **local-only Android Debug prototype** (`-PgenesisPrototype=true`);
public distribution/store submission is **blocked pending license clearance**
because of its AGPLv3/GPLv2 GLideN64 combination. Ordinary Android builds exclude
ClownMDEmu and retain ares. Apple/desktop keep ares and still include GPL cores;
this is not an Apple App Store compliance guarantee. See [LICENSE](LICENSE),
[NOTICE](NOTICE) and [licensing, source and store guidance](docs/LICENSES.md).

KitFS ROM browsing filters files using the selected console adapter's supported
extensions, while keeping ZIPs and folders available. The picker supplies a
custom Play action and keeps folder favourites; file-management actions are
disabled. Folder selection shows directories only. Holding Up/Down continues
moving selection, and Kit2D's optional text module supplies smooth browser fonts.
When KitFS selects its phone layout, touch drags scroll the list pixel by pixel;
release continues with decelerating momentum, bounded by the list ends. TV
controller and keyboard selection navigation remain unchanged.

A controller-first, multi-console emulator frontend built for the living room (**Android TV / Google TV** and **Apple TV / tvOS** only).

## Highlights

- **Shared C++20 libraries**: Kit2D owns rendering, texture uploads, audio output, device discovery and input. RetroBlast maps controls, schedules emulation and paces audio. KitFS (`KitFS::core` + `KitFS::ui`) provides local and remote ROM access, filtering, Play actions and directory selection.
- **Bundled NES core (`libretro-fceumm`)**: Supports dynamic loading (`.dylib` / `.so` / tvOS `.framework`) and static linkage (`-DRETROBLAST_STATIC_CORES=ON`).
- **Non-negotiable living-room UX foundations**:
  - Consistent 28-pixel menu text, larger active mapping prompts, taller rows, width-aware UTF-8 labels and responsive paging, including the KitFS source browser. Home/ROM Actions headings align with the page title and share the list's top margin; long ROM-source paths keep their folder suffix instead of covering Actions.
  - Vertical starting menu: NES, SNES, Sega Genesis, Nintendo 64, PlayStation and Game Boy (GB/GBC/GBA). Press **Right** for the home Actions panel: **Settings**, then **Reconfigure Navigation** directly below it. Settings contains the global **Hide Virtual Controllers** option; navigation setup is outside Settings, with no duplicate entry at the bottom of the console list. Choose a console to load its default core and open **ROMs / Configure Controller / Video / Settings**. Default native builds bundle FCEUmm, Supafaust, ares Mega Drive, mGBA, Beetle PSX, PCSX-ReARMed and Mupen64Plus-Next with accelerated GLideN64.
  - **ROMs** uses source directories only. Its right-side Actions panel contains **Change Source Directory**, preselected when no source is configured. Choosing a folder scans its games; there is no individual-ROM browsing menu.
  - Lists use the available page height instead of a fixed entry limit, with space reserved for an open cheat keyboard.
  - **ROMs**: highlighted full list with Up/Down selection and scrolling. Right opens the **Actions** panel with **Change Source Directory**. Left returns to games without paging. Source selection works using KitFS Local / WebDAV / FTP / SMB sources. Listings use directory metadata only; ROM contents and identity are read when a game is selected. Plain ROMs and ZIPs (stored or deflated, including nested filenames) load from their original source into memory; ZIPs with multiple games show a game picker. The bundled FCEUmm core accepts raw ROM bytes. File-based cores with libretro VFS support stream seekable remote files directly through KitFS, including PlayStation CUE track companions. Other file-based cores use a session temporary file; local files stay at their source. No ROM is imported into app storage. Saves remain tied to the decompressed ROM identity, shared by plain and zipped copies.
  - **Video**: per-core saved aspect ratio, integer scaling, nearest/linear filtering, plus the core's advertised video, graphics, system and accuracy options (palette, overscan, NTSC filtering, sprite limits, etc., according to core capabilities). Settings that initialize at ROM load apply on the next launch.
  - Hold any navigation direction to keep moving through menus, game lists, settings and the file browser. A single press moves once; after 350 ms, movement repeats every 85 ms and stops when released. Works with configured D-pads, sticks, keyboards and remotes; controller setup retains its two-second capture behavior.
  - A connected keyboard provides two independent controllers: **Keyboard 1 (Left)** and **Keyboard 2 (Right)**. Open **Configure Controller** using the keyboard to see both setup sections; press OK on a gamepad there to configure that gamepad instead. Record each key with the same two-second hold and release; the last release saves automatically. Escape cancels, F1 returns to the previous prompt and F2 skips. Keys already used by the other keyboard side are protected from accidental overlap.
  - Keyboard defaults: Keyboard 1 uses **WASD**, **F/G**, **R/T** (NES turbo), **1/2** (Select/Start); Keyboard 2 uses **arrows**, **O/P**, **[/]** (NES turbo), **Backspace/Enter** (Select/Start). In player selection, Left/Right choose Players 1/2; four-player games add Up/Down for Players 3/4. Keyboard and controller images move to those positions. Keyboards always require manual assignment; only a sole connected gamepad automatically joins Player 1. Press Enter to play. Either side can be Player 1 or Player 2, and keyboards can play alongside gamepads. Gameplay and navigation mappings persist independently; saved player assignments do not preselect devices. During gameplay Escape opens the pause menu; ordinary menu letter shortcuts remain available as gameplay keys. Native analog directions can also be mapped to keys.
  - New gamepads immediately enter a separate **Navigation** setup for OK, Back, the four D-pad directions and the in-game menu hotkey, each captured by a continuous two-second hold with a filling progress bar. Profiles persist independently of emulator bindings; known controllers reuse their saved navigation on reconnect. During gameplay, setup pauses the game, then opens player-side assignment and returns to the pause dialog; gameplay resumes only when requested.
  - **Configure Controller** detects the entering gamepad and shows **Buttons**, **Analog**, and **Modifier Buttons**. Up/Down selects a section; OK starts its independent setup. Both diagrams remain visible during button/analog recording. Button diagrams omit analog sticks; NES/SNES/Sega/GB/GBC/GBA and N64 show one stick in the analog section, PS1 shows two. Each section saves automatically after the final two-second hold is released; there are no dedicated L3/R3 prompts or normal approval step. Saving or cancelling one preserves the other's bindings. Select and Start remain last in the buttons wizard. Keyboard Escape / remote Back cancels the active wizard; Left/Right moves back/skips.
  - **Modifier Buttons → ALT1 / ALT2**: optionally choose up to two dedicated modifier buttons, then record combinations in normal Buttons setup by holding the modifier(s) with the input for two seconds and releasing all buttons. For example, L+A can send N64 C-Left while A alone still sends A. Modifiers alone send no game action, and a shifted input suppresses its unshifted action. ALT1+ALT2+an input is separate and activates only when explicitly mapped. Menu clears the selected modifier; existing mappings and navigation profiles are retained.
  - **In-game menu**: **Resume / Save / Load / Reset / Cheats / Close**. Back always resumes the game directly. Reset restarts the game and resumes while preserving saves and reapplying cheats. Cheats are available here for the active game.
  - **One-shot resume**: closing a game or normally quitting stores a hidden per-game/core resume. The next successful game start restores it once and deletes it, without adding a Recent entry. If it cannot be restored, the game starts fresh with a warning. Manual saves, archives and battery data remain separate.
  - **Controller visibility**: home **Settings → Hide Virtual Controllers** is global and defaults to On; it is not shown in per-core Settings. It filters names containing `virtual` case-insensitively, applies immediately, and can be turned Off. Filtered inputs retain menu navigation. Status-bar messages disappear after five seconds.
  - **Android exclusive USB input**: eligible USB HID controllers request permission automatically at startup/attach, so the first controller can configure its own navigation without another gamepad. Home **Settings → Exclusive USB Controllers** switches modes or retries permission. Descriptor-based decoding supports standard single-interface gamepad/joystick buttons, absolute axes and hats, not just one USB ID. While captured, inputs bypass Android's app-launch shortcuts. Pause/exit releases the interface and requests kernel-driver reconnection; returning reacquires opted-in models. Android's first permission dialog may still need the TV remote. Composite/proprietary devices and keyboard/media HID layouts are reported as unsupported.
  - **Save history**: Save appends a new entry every time; Load starts on the newest **Recent** save, so OK immediately loads it. Up/Down browses saves; Right switches to the named **Archive**, and Left restores the previous Recent selection. Thumbnails, timestamps and producing core versions identify saves. Loading first saves current progress as a recovery checkpoint. Retains the latest 20 Recent entries per game by default, pruning only after the new state is flushed and verified. Each emulator has its own limit (1–1000) in **Settings**; lowering it rotates existing Recent histories immediately.
  - **Named archive**: after saving, Menu/Start while Save is selected opens **Save Actions → Add to Archive**. Menu/Start (or an available X/Y button) on any Load entry opens **Add to Archive / Rename / Delete**, depending on its pane. Names have useful defaults, quick tags and an on-screen keyboard; hardware typing is supported. Canceling naming leaves the rotating save intact. Archived states are excluded from the Recent limit, sort by name and remain unchanged when loaded; subsequent saves return to Recent. Delete requires explicit confirmation. Empty Archive panes do not take focus, and pane selections survive switching and renaming.
  - Archive promotion and renaming update only a small atomic per-game index; the immutable state, embedded thumbnail and ROM/core metadata stay in their original bundle. New saves have UUID identities and core-version metadata, while existing v1 states remain readable and can be archived without rewriting. Archived states from a different reported core version show a warning before loading. Battery RAM/memory cards remain separate. Archives are local; no cloud sync is configured.
  - **Navigation → Menu Hotkey**: hold one button or any combination together for two seconds, then release; the same capture handles both automatically. Supports L3/R3 and PS4/PS5 touchpad clicks (press until the pad clicks). Saved per controller and used across emulators. Navigation OK/Back buttons can also be assigned to game controls; their menu actions are disabled while recording. Only the single-button in-game menu hotkey is reserved and cannot be assigned. Combination hotkey buttons remain individually available for game controls; the held combination is rejected. Controller menu actions cannot cancel or skip capture. Keyboard Escape / remote Back cancels setup. PS4 touchpad-click availability depends on the receiver mode. Verified on macOS with an 8BitDo USB Wireless Adapter 2: hold **Share + L1 for 3 seconds** to select Switch mode; the PS4 touchpad click is then forwarded as the Switch **Capture** button (`misc1`). Record that button in Navigation → Menu Hotkey by holding the touchpad click for two seconds and releasing. Changing receiver mode changes its reported controller identity, so navigation/game mappings may need to be configured again. See [8BitDo’s mode-switch instructions](https://support.8bitdo.com/Manual/USB-Adapter-2/ps4-switch.html). Direct USB/Bluetooth is another option.
  - **L3/R3 for Select/Start**: stick motion cannot steal those button captures. Unknown joysticks retain distinct raw button identities, and partially mapped gamepads retain their unmapped buttons, including stick clicks.
  - Original console-specific controller diagrams tilt to show the top edge for shoulder prompts. The wizard uses two-second holds with a filling progress bar, automatic advance and release protection, drift/other-device filtering, conflict clearing, cancel restoration, and frontend Turbo A/B.
  - PlayStation-style Controller Assignment before every game (independent tracking of identical gamepads such as two DualShock 4 controllers, self-assignment, explicit swap, disconnect/reconnect).
  - **In-game Cheats**: use a custom uppercase `APZLGITYEOXUKSVN` keyboard for NES Game Genie codes. Add consecutive codes to create one composite group, then Start/Back to finish. Select toggles a group, Right appends a code, Left deletes the group, and Menu starts a new group. Saved groups reapply automatically on restart/load.
  - Separated atomic storage for battery saves, visual save states, cheats, profiles, per-core ROM folders/mounts, and tvOS cache-eviction detection.

## Build & Test (Desktop Development Harness)

The local-only Android Genesis prototype adds the faster ClownMDEmu core without
changing desktop or Apple defaults. It is explicitly opt-in, carries a private
prototype label, and has no Release variant. **Sega Genesis → SETTINGS → GENESIS
CORE** switches back to ares; each core keeps separate saves. See the
[Android prototype instructions](targets/android-tv/README.md#local-only-faster-genesis-prototype).
This prototype is **not cleared for public distribution or store submission**.

Place Kit2D 0.7.1 and KitFS 0.2 next to RetroBlast, or set
`RETROBLAST_KIT2D_SOURCE_DIR` and `RETROBLAST_KITFS_SOURCE_DIR` to their checkouts.
The frontend integration tests expect the installed emulator cores in the build directory.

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

- **Android TV / Google TV (ARM64 + ARM32 universal APK, Leanback TV only)**: see `targets/android-tv/README.md`
- **Apple TV (native tvOS, Metal, GCController)**: see `targets/tvos/README.md`
- **Architecture & Licensing**: see `docs/ARCHITECTURE.md` and `docs/LICENSES.md`

## Additional console cores

| Console | Core | Main formats |
|---|---|---|
| SNES | Supafaust | SFC, SMC, FIG, SWC, ZIP |
| Sega Mega Drive / Genesis | ares Mega Drive | MD, GEN, BIN, interleaved SMD, ZIP |
| Game Boy / Game Boy Color | mGBA | GB, GBC, ZIP |
| Game Boy Advance | mGBA | GBA, ZIP |
| PlayStation | Beetle PSX / PCSX-ReARMed | CUE + companion BIN tracks, CHD, BIN, ISO, M3U, PS-EXE |
| Nintendo 64 | Mupen64Plus-Next (GLideN64; optional Angrylion) | Z64, N64, V64, ZIP |

N64 defaults to GPU-accelerated GLideN64 through Kit2D's independent offscreen
OpenGL Core (macOS) or OpenGL ES 3 (Linux/EGL, Android and tvOS) context. The
completed frame is read back and uploaded through the normal Kit2D video path;
this is not zero-copy rendering. For software rendering, choose Angrylion and
CXD4 in the core's VIDEO options, then restart the game. Resolution changes
also take effect on game restart. Next's extra renderer
thread and GPLv3-only xBRZ filters are unavailable in this build. Apple builds
use a CPU interpreter without JIT; Android ARM64 and ARM32 enable their CPU dynarecs.
The generated ARM coroutine overlays preserve ABI-required floating-point registers;
`tests/Arm32CoroutineTests.c` exercises ARM32 preservation on the target device.
The generic EGL build uses allocated GLES textures and pixel buffers for GLideN64
color-buffer readback. EGL-image support is advertised only when its Android
buffer-initialization reader is compiled; EGL extension availability alone is not
sufficient. This keeps hardware framebuffer-to-RDRAM copies valid on Mali drivers.

Existing N64 ROM folders, indexed titles/favourites, controller mappings and
frontend aspect/scaling/filtering preferences migrate from ParaLLEl. The
cartridge/controller-pak portion of battery saves has the same layout. Old
ParaLLEl save states remain on disk but cannot be loaded by Next. Core-specific
video options are reset rather than guessing incompatible equivalents.

Genesis supports standard cartridges, two six-button pads, save states and
header-declared SRAM. The active game viewport excludes overscan and blanking
artifacts automatically. No BIOS is required. Sega CD, 32X, EEPROM and special
cartridge hardware are outside this adapter's scope. Existing BlastEm ROM
folder settings and controller profiles carry over, not core-specific states.

Game Boy, Game Boy Color and Game Boy Advance share one **Game Boy** menu and
ROM list. The browser accepts GB/GBC/GBA and ZIP files, including mixed-model ZIP
collections. Existing separate source directories remain indexed; selecting a
new shared source applies its model filters to the same folder. Shared controller
setup uses the GBA button layout (including L/R) and applies section edits to all
three models. New video and save-history settings apply to the whole family.
Games keep their original console identity, existing saves, cheats and per-game
controller overrides. Other consoles keep separate settings and libraries. The pause menu adds **P1/P2/... Analog: On/Off** for assigned
controllers with a saved, complete stick mapping. OK toggles it; Left disables
it and Right enables it. Off blocks both native sticks, stick-to-D-pad movement,
and game buttons mapped to stick axes, including N64 C-buttons. Physical D-pad,
face buttons and triggers keep working. Preferences persist per controller and
console without changing another player's setting. Unconfigured, partial and
unassigned mappings do not add a menu entry. PS1 uses DualShock with left/right
analog axes; N64 uses a proportional stick plus C-buttons (default: right stick).
Controller assignment adapts to one, two or four ports. Select and Start remain
last in the buttons wizard. Analog setup records only four directions per stick,
with no L3/R3 prompts; existing stick-click bindings remain available. Each
wizard saves automatically after the final two-second hold is released, then
returns to the controller page. Native analog inputs use dead-zone calibration.

macOS/Linux native builds download pinned source revisions on their first build
and stage libraries in `build/cores`. Disable this with
`-DRETROBLAST_BUILD_ADDITIONAL_CORES=OFF` to use your own cores, or provide
`-DRETROBLAST_PREBUILT_CORE_DIR=/path/to/cores` for a target-specific build.
Android instructions are in [targets/android-tv/README.md](targets/android-tv/README.md).
For ROMs and ZIPs in shared TV storage, accept **ROM folder access** on launch
and enable Android's all-files access on Android 11+. Without that grant, scoped
storage may show folders but hide ROM files. Network and app-owned sources remain
available without it.
The new cores have not yet been packaged as static or signed tvOS frameworks.

PS1 and N64 currently use software rendering. Their performance depends on the
hardware; the frontend does not yet provide libretro OpenGL/Vulkan contexts.
PS1 disc ZIPs are excluded to avoid dropping CUE companion tracks. Keep their
files together, or use CHD. Disc saves are identified by their source URI, so
moving a disc changes its save lookup; cartridge identities use ROM contents.

### PS1 streaming and core selection

PS1 discs stream directly from their source through KitFS's public
`kitfs::Resource::openRead()` / `kitfs::InputStream` API
(`kitfs/include/kitfs/Stream.hpp`). The frontend supplies Libretro VFS v1–v4,
including directory callbacks and 128 KiB read-ahead. BIOS files, memory cards,
and states remain in local storage. Remote discs are never silently copied to
app storage when a core does not negotiate VFS.

PlayStation → Settings → PS1 Core selects Auto, Beetle PSX or PCSX-ReARMed.
Auto uses Beetle with a local 512 KiB `scph5500.bin`, `scph5501.bin` or
`scph5502.bin`; without a BIOS it selects PCSX-ReARMed's HLE implementation.
Android devices below 4 GiB RAM or six logical CPU cores also use PCSX in Auto.
A failed Beetle launch retries PCSX using the same source URI. HLE compatibility
varies by game; providing the appropriate BIOS is recommended.

Beetle uses its software renderer with configurable internal resolution.
GPU rendering is not enabled. Both PS1 builds exclude GNU Lightning/Lightrec;
Beetle also excludes the GPLv3-only PBP translation unit, so PBP is not offered.
Open an M3U playlist to expose its discs in the pause menu; Left/Right or OK on
the Disc entry changes discs while paused. Save states remain tied to their
producing core; existing SwanStation states are retained but not offered by the
replacement cores. PS1 ROM source settings migrate from SwanStation automatically.

See the [licensing transition and historical GPLv2 audit](docs/GPLV2-MIGRATION.md)
for pinned component evidence, the Android AGPLv3/GPLv2 release blocker and
excluded components. Commercial sales are allowed by MIT/GPL/AGPL when their
conditions are met, not by non-commercial-only core grants without permission.
Publish exact matching Corresponding Source and usable rebuild instructions;
signing keys normally stay private, subject to applicable Installation Information
requirements. Analytics IDs may use placeholders but are not true client secrets.
A top-level core license does not describe every optional component, and neither
MIT nor publishing source guarantees Google Play or Apple App Store compliance.
