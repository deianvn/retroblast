# RetroBlast licensing and redistribution

Owner-controlled original RetroBlast code and documentation are Copyright ©
2026 Deyan Rizov and contributors and licensed under **MIT**, authorized by the
copyright holder on **2026-12-23** after confirming ownership/permission for all
original contributions. See [LICENSE](../LICENSE) and [NOTICE](../NOTICE).
This includes RetroBlast's original adapters, not incorporated upstream code.
Third-party code and assets retain their licenses and notices. Previous releases
retain their previously granted rights; this change does not revoke GPL grants
already received. **The complete application binary is not all MIT.**

## Platform and release status

- **Ordinary Android builds:** default and release configurations retain ares
  and exclude the ClownMDEmu binary and its prototype-only notices, including
  stale prototype staging inputs. This is not clearance of all other release
  dependencies or store terms.
- **Private Android prototype:** the user authorized opt-in local testing with
  `-PgenesisPrototype=true`, for ARM64 and ARM32, with ares retained as a
  selectable alternative. This mode is restricted to Android Debug builds;
  Gradle disables Release variants in prototype mode. ClownMDEmu is
  **AGPL-3.0-or-later**. These technical guards do not grant distribution rights.
  Distributing it as part of the combined application would require compatible terms,
  complete Corresponding Source and the applicable GPLv3/AGPLv3 combination
  obligations. Selecting ares at runtime does not remove a shipped core's terms.
- **BLOCKED combination:** the currently compiled Mupen64Plus-Next includes
  GLideN64, whose component-level grant specifies **GPL version 2 without an
  "or later" option**. The manifest's broader top-level label cannot upgrade
  that component. No GPLv3-compatible permission has been established, so the
  private ClownMDEmu + accelerated Next combined Android prototype is **not
  approved for redistribution**, paid or free. Do not publish its APK or submit
  it to either store. Resolve the upstream permission
  or dependency/configuration conflict before release. See the
  [pinned-source compatibility findings](GPLV2-MIGRATION.md).
- **Apple/tvOS and desktop:** keep ares rather than ClownMDEmu. Their remaining
  GPL cores still impose combined-work/source obligations; MIT for the frontend
  does not remove those obligations or guarantee Apple App Store compatibility.

## Included cores and component terms

Exact existing core repositories/revisions are recorded in
[cores.json](../cmake/cores.json). The private Android ClownMDEmu prototype is pinned
to [`a4e557c73258e890fd94542d88c6249d8d98ed75`](https://github.com/Clownacy/clownmdemu-libretro/tree/a4e557c73258e890fd94542d88c6249d8d98ed75);
retain its recursively pinned submodules too. Manifest metadata is an inventory,
not proof that every compiled component has the same license. Preserve upstream
texts and source notices under [licenses/](../licenses/) and in release packages.

| Console | Core | Upstream license / selected configuration |
|---|---|---|
| NES | FCEUmm | GPL-2.0-or-later; primary source expressly permits later versions. Includes LGPL-2.1-or-later `nes_ntsc` and permissive libretro-common code. |
| SNES | Supafaust | GPL-2.0-or-later, including the primary SNES module. |
| Sega Mega Drive / Genesis | ClownMDEmu, private Android Debug prototype only | AGPL-3.0-or-later; retain frontend, engine, library and submodule notices in the prototype. Distribution blocked in combination with GPLv2 GLideN64. Excluded from ordinary default/release packages. |
| Sega Mega Drive / Genesis | ares Mega Drive | ISC engine with permissive component notices, including MIT QON/QOI; RetroBlast's original adapter is MIT. Remains the ordinary Android/Apple/desktop core and a selectable prototype alternative. |
| Game Boy / Game Boy Color / Game Boy Advance | mGBA | MPL-2.0; preserve covered source/notices and check the secondary-license combination provisions for the actual release. |
| PlayStation | Beetle PSX / PCSX-ReARMed | Primary compiled CPU source is GPL-2.0-or-later. Software/interpreter recipes exclude Beetle's GPLv3 PBP unit and both cores' Lightrec/Lightning components. No proprietary BIOS bundled. |
| Nintendo 64 | Mupen64Plus-Next | Mupen core, Android CPU dynarec and HLE primary headers permit GPL-2.0-or-later; CXD4's `rsp.c` has a CC0 dedication. **GLideN64's overall grant is GPLv2 without an upgrade option.** Angrylion's imported files lack a local component-level grant in the inspected paths and require provenance clarification. xBRZ, ParaLLEl RSP/Lightning and Vulkan remain excluded. |

Snes9x, Genesis Plus GX and PicoDrive are not authorized for this paid bundle:
their non-commercial restrictions require separate permission or a suitable
alternative license. **Copyleft does not mean non-commercial.** MIT, GPL and
AGPL permit charging for compliant copies; publishing source does not override
an upstream non-commercial restriction or cure incompatible component grants.

## Frontend dependencies

| Component | License / notices |
|---|---|
| Kit2D | MIT OR Apache-2.0 for the author's original code; RetroBlast selects MIT. Preserve both texts and selector notice; upstream files retain their terms. |
| KitFS | MIT; preserve copyright and permission notice. |
| SDL3 / optional SDL3_ttf | zlib; retain notices and dependency licenses for the actual package. |
| libsmb2 client library | LGPL-2.1-or-later in `COPYING` and primary library headers; retain source, modifications and applicable linking/relinking materials. The examples have separate BSD terms. |
| zlib | zlib; retain its notice. |
| Noto Sans font, when enabled | SIL OFL-1.1; retain font license and notices. |
| libretro API / common utilities | MIT and other permissive per-file terms; preserve headers and notices. |

## Source, configuration and signing

1. Publish **complete Corresponding Source matching each exact shipped
   binary**, including RetroBlast, modified cores/dependencies, recursive source
   revisions, generated adaptations, build/installation scripts and usable
   rebuild instructions. Keep each release available; a moving main branch or
   an unrelated/newer revision is insufficient. Supply the source archive with
   equivalent access alongside the binary and a clear store/distribution link,
   using the applicable license's permitted delivery method.
2. Ship all applicable license texts/notices, including AGPLv3 when ClownMDEmu
   is included. Retain modification notices. Preserve MPL-covered source and
   rights; check MPL section 3.3/secondary-license eligibility. Satisfy applicable
   LGPL source and linking obligations. GPLv3 section 13 permits compatible GPLv3
   and AGPLv3 combinations; it does **not** make GPL-2.0-only code compatible.
   If a modified AGPL-covered program supports remote network interaction,
   evaluate and meet AGPL section 13's corresponding-source offer requirement.
3. Keep production passwords and release signing private keys private in the
   normal case. Provide a usable unsigned or developer-signed build path and
   instructions for users to generate their **own** Android signing key, sign,
   install and run modified builds, documenting any package-ID/uninstall/data
   consequences. Do not require access to the publisher's private infrastructure.
4. **Conditional Installation Information:** GPLv3 section 6 (also in AGPLv3)
   can require methods, procedures, authorization keys or other information
   needed to install and execute modified versions when conveying covered object
   code in/with/for a User Product under the specified conditions. Assess the
   actual product, distribution and ability to install modified code; it is not
   automatically applicable to every APK. Do not categorically promise that all
   key/authorization information may be withheld when it does apply. If the
   distribution cannot satisfy the applicable obligations, do not distribute it.
5. Analytics project/application identifiers may use documented placeholders or
   disabled analytics in a public rebuild. Client-side analytics IDs are **not
   true secrets** and may be recoverable from a shipped app. Keep genuine
   server-side credentials out of client builds; omitting production identifiers
   must not make the published source or build instructions unusable.

## Store and content checks

Google Play and Apple App Store acceptance, EULAs, DRM, installation restrictions
and contractual terms require a separate release-specific review. Do not impose
additional restrictions conflicting with recipients' GPL/AGPL rights. Apple
builds still include GPL cores even without ClownMDEmu: publishing full source
or changing the original frontend to MIT does **not** guarantee App Store
compliance. Compatible store terms, upstream exceptions/separate permissions,
dependency changes and legal review may be needed. No store publication or
store approval is part of this licensing update.

No commercial games or proprietary console BIOS images are distributed.
Users supply their own compatible BIOS files; PCSX-ReARMed's HLE fallback has
game-dependent compatibility.

This is a bounded component/recipe review, not an exhaustive per-file release
audit or legal opinion. Resolve the explicit blockers and audit the final
compiled sources, notices and store package before publishing.

References: [GPLv2](https://www.gnu.org/licenses/old-licenses/gpl-2.0.html),
[GPLv3 sections 6 and 13](https://www.gnu.org/licenses/gpl-3.0.html),
[AGPLv3](https://www.gnu.org/licenses/agpl-3.0.html),
[GNU compatibility FAQ](https://www.gnu.org/licenses/gpl-faq.html#v2v3Compatibility),
and [MPL combinations](https://www.mozilla.org/en-US/MPL/2.0/combining-mpl-and-gpl/).
