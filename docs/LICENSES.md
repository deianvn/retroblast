# Third-Party Components & Release Gate License Matrix

Before any public or commercial distribution on Google Play (Android TV) or the Apple TV App Store,
each bundled component and emulator core must satisfy its license obligations and store policies.
**No copyrighted ROMs or BIOS images are shipped in this repository.**

| Component | Source / Pin | License | Release Gate / Distribution Notes |
|---|---|---|---|
| **kit2d** | `third_party/kit2d` (`v0.7`) | See `third_party/kit2d/LICENSE` | Statically linked with `KIT2D_BACKEND=external`. |
| **SDL3** | System >= 3.2.12 or bundled `3.2.12` | zlib | Permissive; preserve copyright notice. |
| **libretro.h** | `third_party/libretro-fceumm/.../libretro.h` | MIT | Permissive API header. |
| **FCEUmm** (Phase 0 NES core) | `third_party/libretro-fceumm` | **GPLv2** | Copyleft. Verify GPLv2 compatibility with App Store / Play Store distribution terms before commercial release, or swap to an LGPL/permissive NES core (e.g., QuickNES LGPLv2.1 or custom MIT/BSD core) via `CoreRegistry`. |
| **Snes9x** (Phase 2 candidate) | Planned | Non-commercial custom license | **Not permitted for commercial use**; review commercial alternatives (e.g., bsnes/Faust/Mesen-S licensing) before Phase 2. |
| **Genesis Plus GX** (Phase 2 candidate) | Planned | Non-commercial custom license | **Not permitted for commercial use**; evaluate licensed alternative before Phase 2. |
| **Mupen64Plus-Next** (Phase 3 candidate) | Planned | GPLv2+ | Copyleft; verify store terms and hardware rendering path. |
| **PlayStation** (Phase 3 candidate) | Planned | Varies by core (GPLv2 / GPLv3 / LGPL) | Verify core license and user-supplied BIOS requirements (never bundle BIOS). |
