# RetroBlast Architecture (Phase 0)

RetroBlast is a controller-first, TV-only multi-console emulator frontend targeting
**Android TV / Google TV** and **Apple TV (tvOS)**.

## Module Boundaries

| Module | Library Target | Responsibilities |
|---|---|---|
| `console-adapters` | `retroblast_console_adapters` | Declarative console profiles, action lists, RetroPad bindings, core registry, cheat validation and grouped cheat translation (NES Game Genie). |
| `input` | `retroblast_input` | Runtime controller identity (distinguishing identical pads), analog calibration, guided mapping wizard, profile precedence resolution, PlayStation-style port assignment, frontend turbo scheduler, and RetroPad routing. |
| `storage` | `retroblast_storage` | Separated storage layout (with tvOS persistent vs cacheable split), protocol-agnostic KitFS (`KitFS::kitfs`) ROM identification & scanning, per-core ROM folder/mount persistence (`CoreStorageConfig`), atomic writes, separate battery save & visual save-state management, cheat/profile/library persistence, and eviction detection. |
| `emulation-host` | `retroblast_emulation_host` | Libretro C API host, dynamic (`dlopen`) and static core backends, dedicated NTSC/PAL execution thread, pixel format conversion (`0RGB1555`/`RGB565`/`XRGB8888` -> RGBA32), bounded PCM audio ring buffer, state serialization, and cheat reapplication. |
| `platform` | `retroblast_platform` | SDL3 TV bootstrap, `kit2d` v0.7 external backend bridge (`Kit2dSdlBackend`), streaming GPU texture upload, `SDL_AudioStream` pacing, raw multi-gamepad + TV remote + keyboard/pointer event pump, and Android TV / tvOS storage paths. |
| `frontend-tv` | `retroblast_frontend_tv` | Directional TV focus navigation, screen stack, embedded KitFS (`KitFS::ui`) file browser & per-core ROM folder picker, Core Folders & Sources manager, shared Controls / Assign Controllers / Cheats / Pause screens, original NES controller diagram, and custom uppercase Game Genie keyboard. |

## How `kit2d` v0.8 Is Used Without Coupling Emulator Timing

`kit2d` (`v0.8`, pinned in `third_party/kit2d`) is compiled with `-DKIT2D_BACKEND=external`.

1. `platform::Kit2dSdlBackend` implements `kit2d::platform::RenderDevice` and lifecycle hooks on top of SDL3's `SDL_Window*` and `SDL_Renderer*`.
2. `frontend-tv` uses `kit2d::Graphics` and `kit2d::Viewport` for TV UI layout, cards, original NES controller diagrams, custom keyboards, and pause overlays.
3. **Emulator execution never runs inside `kit2d::Window::loop()`**: `host::LibretroHost` drives `retro_run()` on its own controlled execution thread paced by exact core-reported NTSC (`60.0988 Hz`) or PAL (`50.0070 Hz`) timing, publishing double-buffered RGBA frames and PCM audio to `platform::TvPlatform`.
4. `platform::TvPlatform` owns `SDL_PollEvent` directly so raw `SDL_JoystickID` instances, vendor/product/serial identifiers, analog axes, and TV remote events reach `input::DeviceRegistry`, `input::MappingWizard`, and `input::PortAssigner` unmodified.
