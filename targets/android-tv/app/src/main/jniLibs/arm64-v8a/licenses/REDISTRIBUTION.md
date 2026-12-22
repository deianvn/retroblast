# RetroBlast licensing and redistribution

RetroBlast's original code is Copyright © 2026 Deyan Rizov and contributors and
licensed under **GPL-2.0-only**. See [LICENSE](../LICENSE) and [NOTICE](../NOTICE).
Third-party code retains its original licenses and copyright notices; this does
not relicense an upstream project. The combined GPLv2 distribution includes the
MPL-covered mGBA files under their MPL terms as well.

## Included cores

Exact source URLs and revisions are recorded in [cores.json](../cmake/cores.json).
The build script downloads those revisions, never a floating latest release.
License texts and upstream notices are retained under [licenses/](../licenses/)
and included in native build output and Android assets.

| Console | Core | Upstream license |
|---|---|---|
| NES | FCEUmm | GPL-2.0-or-later; this distribution uses the GPLv2 option. Includes LGPL-2.1-or-later `nes_ntsc` and permissive libretro-common code. |
| SNES | Supafaust | GPL-2.0-or-later; replaces GPLv3 bsnes2014. |
| Sega Mega Drive / Genesis | ares Mega Drive | ISC engine with permissive component notices (including MIT QON/QOI); RetroBlast's original libretro adapter is GPL-2.0-only. See [ares notices](../licenses/ares_md/). |
| Game Boy / Game Boy Color / Game Boy Advance | mGBA | MPL-2.0, including its secondary-license combination provisions; retain covered source and notices. |
| PlayStation | Beetle PSX / PCSX-ReARMed | GPLv2-compatible interpreter/software configurations. Beetle's GPLv3 PBP translation unit and both cores' Lightrec/Lightning components are excluded. No proprietary BIOS is bundled. |
| Nintendo 64 | Mupen64Plus-Next | GPLv2-compatible GLideN64 / Angrylion / HLE / CXD4 configuration. The GPLv3-only xBRZ unit and header are excluded, as are ParaLLEl RSP/Lightning and Vulkan. Generated build overlays preserve upstream notices. |

Snes9x, Genesis Plus GX and PicoDrive are not bundled because their
non-commercial restrictions do not fit the intended paid release.
The original frontend grant is GPL-2.0-only and RetroBlast selects Kit2D's MIT
alternative. See [GPLv2 migration audit](GPLV2-MIGRATION.md) for the selected
configurations and excluded components. Upstream files retain their own grants.

## Frontend dependencies

| Component | License / notices |
|---|---|
| Kit2D | MIT OR Apache-2.0 for the author's original code; RetroBlast selects MIT. Both texts and the selector notice are preserved; third-party files retain their own terms. |
| KitFS | MIT; preserve copyright and permission notice. |
| SDL3 / optional SDL3_ttf | zlib license; retain upstream notices and the licenses for dependencies included by the chosen SDL3_ttf package. |
| libsmb2 client library | LGPL-2.1-or-later; library source, modifications and build/link materials are part of the corresponding-source release. |
| zlib | zlib license; retain its notice. |
| Noto Sans font, when smooth browser fonts are enabled | SIL Open Font License 1.1; font assets include its license and notices. |
| libretro API / common utilities | MIT and other permissive per-file terms; preserve those headers and notices in the source distribution. |

## Releasing a build

1. Ship the license texts and notices with the application. Do not remove
   upstream notices when modifying a core or dependency.
2. Publish the **complete Corresponding Source matching that exact binary**:
   RetroBlast, modified cores and dependencies, exact revisions, build scripts,
   dependency sources and instructions sufficient to rebuild it. Keep each
   released version available; a GitHub main branch that has moved on does not
   describe an older shipped binary. Publish the source archive alongside the
   binary and link it from the store listing or distribution page.
3. Keep mGBA's source files available under MPL-2.0 and preserve its notices.
   GPLv2 governs the combined application; upstream MPL rights remain available.
4. Recipients may use, modify, redistribute and sell their copies under the
   applicable terms. Charging for RetroBlast is permitted. Do not impose an
   additional EULA, DRM or store restriction that removes those rights. Store
   acceptance and store contractual terms need a separate check; a GPL license
   file alone does not establish App Store compatibility.
5. Private signing keys, passwords, production analytics credentials and other
   secrets stay private. Supply non-secret configuration examples and all
   build scripts needed to rebuild the application. Do not publish release
   signing private keys with the source distribution.

No commercial games or proprietary console BIOS images are distributed.
Users may supply their own compatible BIOS files in the configured BIOS folder;
PCSX-ReARMed provides an HLE fallback with game-dependent compatibility.

Authoritative guidance: [GNU GPL compatibility FAQ](https://www.gnu.org/licenses/gpl-faq.html#v2v3Compatibility),
[GPLv2 text](https://www.gnu.org/licenses/old-licenses/gpl-2.0.html), and
[Mozilla's MPL/GPL combination guidelines](https://www.mozilla.org/en-US/MPL/2.0/combining-mpl-and-gpl/).
