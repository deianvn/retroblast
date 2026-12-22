# GPLv2 migration audit

The requested target is a GPLv2-compatible combined application: permissive,
LGPL 2.1 and MPL 2.0 secondary-license-compatible components can remain under
their upstream terms. “Only GPLv2” does not mean replacing their notices with GPL.

## Original-code licenses

- RetroBlast's original code is licensed under **GPL-2.0-only**, as stated in
  `LICENSE` / `NOTICE` and approved by its copyright holder on 2026-12-22.
- The author's original Kit2D code is dual-licensed under **MIT OR Apache-2.0**
  in both the sibling checkout and the bundled copy. RetroBlast uses the MIT
  option. Both license texts and the selector notice are retained in packages.
- Third-party code retains its upstream grants and notices. No upstream code
  has been relicensed, and previous releases retain the grants they received.

The original-code licensing blockers are resolved. The selected core recipes
exclude the GPLv3 components listed below; enabling additional upstream features
or changing dependencies requires reviewing their component terms again.

## Dependency changes

| Component | Status in the selected build |
|---|---|
| SwanStation (GPLv3) | Removed from core registry, build manifest and generated packages. |
| bsnes2014 (GPLv3) | Replaced with GPL-2.0-or-later Supafaust. |
| BlastEm (GPLv3) | Replaced with the ISC-licensed [ares](https://github.com/ares-emulator/ares/tree/99a40a48677075c4b6b120ef69c656fe48fbed98) Mega Drive engine and RetroBlast's cartridge-only libretro bridge. The build uses synchronous video and interpreter execution; it does not link SLJIT or ship firmware. Preserve the upstream notices and the bridge's CMake source adaptations. |
| Beetle PSX | GPLv2-compatible software configuration. The complete `CDAccess_PBP.c` unit is excluded because it contains GPLv3-only components; no PBP support is offered. Build recipes are generated without modifying upstream C sources. |
| GNU Lightning / Lightrec in the PS1 source trees | Not compiled: `HAVE_LIGHTREC=0`, `DYNAREC=0`. Both tvOS cores use interpreters. |
| ParaLLEl-N64 | Replaced by pinned Mupen64Plus-Next. GLideN64 is accelerated through Kit2D; Angrylion/CXD4 remains an explicit alternative. The GPLv3-only xBRZ implementation and header are excluded, and all related menu choices removed. ParaLLEl RSP/Lightning and Vulkan remain disabled. |
| FCEUmm | GPL-2.0-or-later, exercised under GPLv2 in this distribution. |
| mGBA | MPL-2.0; preserve MPL-covered source and apply its secondary-license combination provisions for a GPLv2 combined distribution. |
| KitFS / SDL3 / SDL3_ttf / zlib / Noto Sans | Existing MIT, zlib and OFL notices retained. |
| libsmb2 | LGPL-2.1-or-later; preserve library source and linking/build materials. |

Old GPLv3 core notices remain in the source repository to document the previous
integration. Generated packages omit those removed cores and their directories.
The ignored upstream caches also retain their original complete source trees;
GPLv3/LGPLv3 texts for excluded optional components do not mean those components
are linked. Preserve corresponding-source and dependency notices for every
actual release, rather than deleting licenses to hide dependencies.

## Verification

- Next runs an original N64 framebuffer program through GLideN64 and Kit2D.
  Tests check emulated RAM, actual red output pixels, background gameplay,
  reset, save/restore, battery memory and close/reload into Angrylion.
- The reproducible Next overlay also fixes an upstream enabled-but-unbound
  coverage vertex attribute on macOS and finishes the non-threaded coroutine
  at game unload, before its GPU context is destroyed. It recreates the coroutine
  for subsequent games. The pinned checkout remains unmodified.
- Kit2D separately tests GPU color/orientation, framebuffer resize, nested context
  restoration and migration between threads. Apple CPU builds have no dynarec;
  Android's own Mupen CPU dynarec is enabled. Store approval and retail-game
  performance still require separate release/device checks.

- The Genesis test runs an original 68000 program, reads both controllers
  through cartridge SRAM and checks audio, video and save-state restoration.
  Android ARM64 and tvOS ARM64 builds use the same pinned engine.

- Both replacement PS1 cores initialize, run original synthetic executables,
  serialize and restore state on macOS.
- Both load synthetic multi-file CUE/BIN, uncompressed CHD v5, and M3U through
  an SMB-scheme test backend that deliberately returns short reads. Disc swapping
  is exercised through the Libretro disk-control interface.
- The user's existing SMB CUE/BIN was opened by PCSX-ReARMed and run for 300
  frames using HLE BIOS, without materializing the disc locally.
- Android ARM64 cores and debug APK compile. Both PS1 tvOS frameworks compile
  without JIT. The unsigned tvOS app is built with optional CURL backends disabled;
  its bundled PS1 frameworks and licenses are staged by Xcode. Device performance,
  retail BIOS boot and store acceptance require
  separate device/release validation.

Primary references: [Libretro core licenses](https://docs.libretro.com/development/licenses/),
[GNU license compatibility](https://www.gnu.org/licenses/license-list.html#apache2),
and [Mozilla MPL/GPL combinations](https://www.mozilla.org/en-US/MPL/2.0/combining-mpl-and-gpl/).
