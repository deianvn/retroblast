# Licensing transition and historical GPLv2 migration audit

## Current decision — 2026-12-23

The copyright holder confirmed ownership/permission for all original
contributions and authorized **MIT for owner-controlled original RetroBlast
code**, including its original ares adapter. Upstream code/assets retain their
licenses, and grants received with prior GPL-2.0-only releases are not revoked.
Kit2D's MIT option remains selected.

The former GPLv2-only combined-work target is **historical**, not the licensing
model for a prototype containing AGPL-3.0-or-later ClownMDEmu. The user authorized
a **local-only Android prototype**, opt-in with `-PgenesisPrototype=true`
(ARM64 and ARM32), restricted to Android Debug builds with Gradle Release
variants disabled in that mode. This is private testing authorization, not
distribution clearance. Ordinary default/release Android builds retain ares
and exclude ClownMDEmu binaries/notices, including stale prototype staging
inputs. Apple/desktop remain on ares. MIT for the original frontend does not
license a combined binary as MIT.

**Release blocked:** the existing accelerated Mupen64Plus-Next includes
GLideN64, whose own license grants GPL version 2 without an "or later" option.
No compatible upgrade permission has been established. Do not approve the
ClownMDEmu + current GLideN64 combined Android prototype for redistribution.
Do not publicly distribute its APK or submit it to stores. Debug-only build
guards and successful private tests do not resolve the license conflict.
GPLv3/AGPLv3 section 13 does not permit combining GPL-2.0-only code with AGPLv3.
An ares runtime selection does not resolve a conflicting core still shipped in
the same combined application. A copyright-holder permission or a reviewed
dependency/configuration change is needed; RetroBlast cannot relicense upstream.

## Bounded pinned-source compatibility review

The following checks used existing cached source and generated recipes, not just
manifest labels. Both Android ABI caches have the same manifest revisions.
Paths below are relative to the indicated upstream checkout. This checks primary
component grants and key compiled/excluded components, **not every source file,
transitive dependency or final store artifact**.

| Component / pinned revision | Evidence and result |
|---|---|
| ClownMDEmu `a4e557c73258e890fd94542d88c6249d8d98ed75` | [`README.md` license section](https://github.com/Clownacy/clownmdemu-libretro/tree/a4e557c73258e890fd94542d88c6249d8d98ed75#licence) explicitly grants AGPLv3 or later; `LICENCE.txt` supplies the text. Its `CMakeLists.txt` links `common` and includes libretro-common. Preserve all recursively pinned submodule sources/notices. |
| Next `8623e490a8773fcb6c10f424cebbdb0ac44e88ea`: Mupen core / Android dynarec / HLE | `mupen64plus-core/src/main/main.c`, `mupen64plus-core/src/device/r4300/new_dynarec/new_dynarec.c` and `mupen64plus-rsp-hle/src/hle.c` expressly grant GPLv2 **or later**. These primary headers resolve the abbreviated GPLv2 wording in their `LICENSES` inventories for those files, not for unrelated components. |
| Same Next pin: GLideN64 | [`GLideN64/LICENSE`](https://github.com/libretro/mupen64plus-libretro-nx/blob/8623e490a8773fcb6c10f424cebbdb0ac44e88ea/GLideN64/LICENSE), line 4: “GLideN64 is licensed under the GNU General Public License version 2.” No later-version option is granted there. `GLideN64/src/GLideN64.cpp` has no overriding grant. Some imported filter/OSAL headers are GPLv2-or-later, but cannot upgrade the whole renderer. **GPLv2-only blocker pending affirmative upstream permission.** |
| Same Next pin: CXD4 / Angrylion | `mupen64plus-rsp-cxd4/rsp.c` expressly dedicates that code under CC0. The compiled Angrylion `interface.c`, `n64video.c` and included `n64video/rdp.c` have no component license header in the inspected paths; the root GPLv2 text and README attribution alone do not prove an or-later grant. **Angrylion provenance/upgrade terms remain unresolved**; do not treat it as an already-cleared replacement. |
| Beetle PSX `5c56f69e7096a232d9f78eea4bade40f330c72b0` | `mednafen/psx/cpu.c` grants GPLv2-or-later. Generated `Makefile.common.gpl2` replaces the complete `CDAccess_PBP.c` unit with `pbp_disabled.c`; `HAVE_LIGHTREC=0`, software rendering. No primary-header upgrade blocker identified in this bounded check. |
| PCSX-ReARMed `e18c57469424764a191275868fa292da5899cb42` | `libpcsxcore/r3000a.c` grants GPLv2-or-later; selected recipe uses `DYNAREC=0`. No primary-header upgrade blocker identified. |
| Supafaust `642d1d1b6684aa7e306a02a89885f3f5456a5157` | `mednafen/snes_faust/snes.cpp` grants GPLv2-or-later. No primary-header upgrade blocker identified. |
| FCEUmm `fb919fb6fa881aaa6279b765d480220579e5c606` | `src/fceu.c` expressly grants GPLv2-or-later. Preserve the LGPL `nes_ntsc` and permissive common-component terms too. |
| mGBA `0756cfb071bf1031b60777cfa02efa360a015c32` | `LICENSE` is MPL-2.0; `src/core/core.c` uses the ordinary MPLv2 file notice. MPL section 3.3 permits eligible secondary-license combinations; inspect the final covered files for incompatible-secondary-license notices before release. |
| libsmb2 `d67e213a5c4e7e4969fd81f0b95e4ca5831fbba1` | `COPYING` distinguishes the LGPL-2.1-or-later client (`lib`, `include`) from BSD examples; `lib/init.c` confirms the later-version grant. Use a compatible GPLv3 combination route where applicable and retain required source/notices/linking materials. |
| ares `99a40a48677075c4b6b120ef69c656fe48fbed98` | `LICENSE` grants ISC for the engine, with separate permissive component notices. The selected MD adapter does not link SLJIT or ship firmware. RetroBlast's original adapter is now MIT. |

`scripts/build_cores.py` selects GLideN64, Angrylion and CXD4 with
`HAVE_THR_AL=1`, `LLE=1`, excludes ParaLLEl RSP/RDP, and enables the Android CPU
dynarec for each ABI. `scripts/build_mupen_next.py` excludes xBRZ source/header
and its menu options in generated overlays. Existing generated Android recipes
were inspected alongside these generators. Excluding xBRZ does **not** change
GLideN64's own grant.

The local benchmark checkout used for the ClownMDEmu check is
`build/clownmdemu-android-benchmark/_deps/clownmdemu-src`; existing core caches
are `.deps/cores/android-*` and `.deps/cores/android-armv7-*`. These are evidence
locations, not a substitute for a complete public corresponding-source release.
No upstream grant was changed, and successful builds/benchmarks are not legal
compatibility tests.

Commercial copyleft sales are permitted only for a compatible, compliant
distribution. Non-commercial-only cores need separate permission. Full source
does not guarantee Google Play or Apple App Store compliance; Apple builds
still contain GPL cores. See [release/signing/store guidance](LICENSES.md),
including conditional GPLv3/AGPLv3 Installation Information obligations.

## Historical GPLv2 target (before the decision above)

The earlier target was a GPLv2-compatible combined application: permissive,
LGPL 2.1 and eligible MPL 2.0 components could retain their upstream terms.
“Only GPLv2” never meant replacing third-party notices with GPL.

## Original-code licenses

- RetroBlast's original code was offered under **GPL-2.0-only**, approved by its
  copyright holder on 2026-12-22. The current authorized grant is MIT; older
  recipients retain their prior grants.
- The author's original Kit2D code is dual-licensed under **MIT OR Apache-2.0**
  in both the sibling checkout and the bundled copy. RetroBlast uses the MIT
  option. Both license texts and the selector notice are retained in packages.
- Third-party code retains its upstream grants and notices. No upstream code
  has been relicensed, and previous releases retain the grants they received.

The original-code blocker for that historical target was resolved. The selected
recipes excluded the GPLv3 components listed below; that is not approval for the
new AGPLv3 Android combination. Re-review changed dependencies and configurations.

## Dependency changes

| Component | Status in the selected build |
|---|---|
| SwanStation (GPLv3) | Removed from core registry, build manifest and generated packages. |
| bsnes2014 (GPLv3) | Replaced with GPL-2.0-or-later Supafaust. |
| BlastEm (GPLv3) | Replaced with the ISC-licensed [ares](https://github.com/ares-emulator/ares/tree/99a40a48677075c4b6b120ef69c656fe48fbed98) Mega Drive engine and RetroBlast's cartridge-only libretro bridge. The build uses synchronous video and interpreter execution; it does not link SLJIT or ship firmware. Preserve the upstream notices and the bridge's CMake source adaptations. |
| Beetle PSX | GPLv2-compatible software configuration. The complete `CDAccess_PBP.c` unit is excluded because it contains GPLv3-only components; no PBP support is offered. Build recipes are generated without modifying upstream C sources. |
| GNU Lightning / Lightrec in the PS1 source trees | Not compiled: `HAVE_LIGHTREC=0`, `DYNAREC=0`. Both tvOS cores use interpreters. |
| ParaLLEl-N64 | Replaced by pinned Mupen64Plus-Next. GLideN64 is accelerated through Kit2D; Angrylion/CXD4 remains an explicit alternative. The GPLv3-only xBRZ implementation and header are excluded, and all related menu choices removed. ParaLLEl RSP/Lightning and Vulkan remain disabled. |
| FCEUmm | GPL-2.0-or-later, exercised under GPLv2 for the historical target. |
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
