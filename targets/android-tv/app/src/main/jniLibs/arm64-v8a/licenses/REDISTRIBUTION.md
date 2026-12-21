# RetroBlast licensing and redistribution

RetroBlast's original code is Copyright © 2026 Deyan Rizov and contributors and
licensed under **GPL-3.0-or-later**. See [LICENSE](../LICENSE) and [NOTICE](../NOTICE).
Third-party code retains its original licenses and copyright notices; this does
not relicense an upstream project. The combined GPLv3 distribution includes the
MPL-covered mGBA files under their MPL terms as well.

## Included cores

Exact source URLs and revisions are recorded in [cores.json](../cmake/cores.json).
The build script downloads those revisions, never a floating latest release.
License texts and upstream notices are retained under [licenses/](../licenses/)
and included in native build output and Android assets.

| Console | Core | Upstream license |
|---|---|---|
| NES | FCEUmm | GPL-2.0-or-later; its source headers allow the GPLv3 option. Includes LGPL-2.1-or-later `nes_ntsc` and permissive libretro-common code. |
| SNES | bsnes 2014 Performance | GPLv3; retain its GPL and component notices. |
| Sega Mega Drive / Genesis | BlastEm | GPLv3; retain its GPL and component notices. |
| Game Boy / Game Boy Color / Game Boy Advance | mGBA | MPL-2.0; retain MPL notices and provide the matching covered source. Its permissive dependency notices are also retained. |
| PlayStation | SwanStation | GPLv3, with separately licensed dependencies. Includes **MIT-licensed PCSX-Redux OpenBIOS**, not a proprietary Sony BIOS. |
| Nintendo 64 | ParaLLEl-N64 | GPL-2.0-or-later core code and bundled component terms; includes the software Angrylion renderer. Preserve the component notices in `licenses/parallel-n64`. |

**Gambatte is not bundled:** its GPLv2-only files are incompatible with this
GPLv3 combined distribution. mGBA supplies GB/GBC support instead. Snes9x,
Genesis Plus GX and PicoDrive are not bundled because their non-commercial
restrictions do not fit the intended paid release.

## Frontend dependencies

| Component | License / notices |
|---|---|
| Kit2D | Apache-2.0; its license is preserved. Apache-2.0 code can be included in GPLv3 works. |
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
   GPLv3 governs the combined application; upstream MPL rights remain available.
4. Recipients may use, modify, redistribute and sell their copies under the
   applicable terms. Charging for RetroBlast is permitted. Do not impose an
   additional EULA, DRM or store restriction that removes those rights. Store
   acceptance and store contractual terms need a separate check; a GPL license
   file alone does not establish App Store compatibility.
5. Private signing keys, passwords, production analytics credentials and other
   secrets stay private. Supply non-secret configuration examples. GPLv3 may
   require Installation Information for a covered User Product; do not assume
   that calling a required authorization key a secret removes that obligation.
   Ordinary app source publication does not require publishing your release
   certificate's private key.

No commercial games or proprietary console BIOS images are distributed.
Users may supply their own compatible BIOS files in the configured BIOS folder;
SwanStation's embedded OpenBIOS provides an open replacement with compatibility
that can differ from the original BIOS.

Authoritative guidance: [GNU GPL compatibility FAQ](https://www.gnu.org/licenses/gpl-faq.html#v2v3Compatibility),
[GPLv3 text](https://www.gnu.org/licenses/gpl-3.0.html), and
[Mozilla's MPL/GPL combination guidelines](https://www.mozilla.org/en-US/MPL/2.0/combining-mpl-and-gpl/).
