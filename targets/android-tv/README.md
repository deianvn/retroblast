# Android TV / Google TV Target

TV-only Android project targeting **ARM64 (`arm64-v8a`) and ARM32 (`armeabi-v7a`)** Android TV / Google TV devices
(such as NVIDIA Shield TV and Xiaomi TV boxes). Phone and tablet targets are excluded.

## Prerequisites

1. JDK 21, Android SDK (API 35), Android NDK 28.2.13676358, SDK CMake/Ninja, Python 3, Git and GNU Make.
2. Stage the matching Kit2D Android launcher from the repository root:

```sh
cmake -DKIT2D_DEPENDENCY_DIR="$PWD/.deps" -DKIT2D_EXTENDED_IMAGES=OFF -P ../kit2d/cmake-modules/PrepareAndroid.cmake
```

This creates `.deps/kit2d-android/java` (`org.libsdl.app.SDLActivity` + `org.kit2d.Kit2DActivity`)
and `.deps/kit2d-android/kit2d-events.pro`.

## Build & Install

```sh
cd targets/android-tv
./gradlew --no-daemon --console=plain :app:assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

The debug output is one universal APK containing both ARM ABIs, not separate APKs.
Native code in the debug APK uses `-O2 -g`: graphics conversion and emulation-host
loops are optimized while symbols, debug signing and debuggability are retained.
Unoptimized native builds can fall behind even when an isolated release-built
core runs in real time.

## Local-only faster Genesis prototype

ClownMDEmu is opt-in and **not cleared for public distribution or store submission**.
Its AGPLv3 terms and the bundled GLideN64 GPLv2 wording require resolution before
a combined release. Changing RetroBlast's original-code license is not clearance
to change any upstream license.

```sh
cd targets/android-tv
./gradlew --no-daemon --console=plain -PgenesisPrototype=true :app:assembleDebug
```

The APK is labelled **RetroBlast TV - PRIVATE PROTOTYPE**. Prototype mode disables
Release variants, and CMake rejects it outside Android Debug builds. Omitting the
property keeps ares and removes any previously staged prototype binary/notices.
Neither Apple targets nor normal release builds include ClownMDEmu.

In the prototype, **Sega Genesis → SETTINGS → GENESIS CORE** switches between
Auto/ClownMDEmu and ares. Each core has separate battery and state histories;
ClownMDEmu uses `core-data/clownmdemu/saves/`. Existing ares progress is retained,
not silently migrated or overwritten. Select ares to resume that old progress.

## One-shot exit resume

From a running game, open **PAUSED**, highlight **CLOSE** and press OK to return
to the library. Close and normal frontend shutdown save battery data plus one
hidden resume for that game/core, not a visible Recent/Archive entry. Start that
same game with the same core next time: it resumes automatically and removes the
hidden file only after gameplay starts. Cancelling ROM loading or backing out of
controller assignment leaves the resume intact.

A corrupt, incompatible or rejected resume starts a fresh game with a status/log
warning, without a blocking prompt. Rejected restoration recreates the core and
reloads the ROM and stored battery data first. If the fresh launch itself fails,
the hidden resume is retained. Manual **SAVE**, load-history checkpoints, Recent,
Archive and existing battery progress are unchanged; old history is not deleted.
ClownMDEmu resumes share its isolated `core-data/clownmdemu/saves/` root and never
load into ares. Pause/background creates no visible history save; Android killing
the process without a normal exit may prevent creation of a new exit resume.

## Local ROM storage access

On launch, **ROM folder access** explains access to ROMs and ZIPs in shared TV
storage. On Android 11 and newer (including Android TV 14), choose **Open settings**
and enable **Allow access to manage all files** for RetroBlast. Some TVs show a
list of apps first; select RetroBlast there. On Android 8–10, choose **Allow** and
grant the system file-read permission. No legacy write permission is requested;
saves and settings remain in app-owned storage.

Return to RetroBlast and reopen the ROM folder. If a previously configured ROM
list is still empty, restart the app to rescan it. Under **NES → ROMS → ACTIONS →
CHANGE SOURCE DIRECTORY**, select the directory containing the ZIPs and activate
**Set as FCEUmm ROMs Folder**. NES `.zip` and `.ZIP` files are supported without
manual extraction.

Choosing **Not now**, denying access or backing out of Android Settings leaves
shared storage restricted; network sources and app-owned folders still work.
Android scoped storage can show directories while hiding non-media files, so
being able to browse folders does not prove that ZIP/ROM access is granted.
If the TV has no matching settings screen, RetroBlast reports that failure rather
than claiming access was enabled.

## Device verification

For IR remote setup, open **RECONFIGURE NAVIGATION**, release the opening button,
then hold and release each requested control for two seconds. A short Back cancels;
a held Back is captured normally. Back can also be the in-game Menu hotkey.
Home/Power/Volume/voice-assistant keys stay under Android control. Configuring the
remote does not create another player-assignment device.

**SETTINGS → HIDE VIRTUAL CONTROLLERS** defaults to **ON**. Any controller whose
name contains `virtual` (case-insensitive) is kept for navigation only, not setup
or player assignment. The global preference is saved and takes effect immediately;
turn it Off to show these controllers again. Real gamepads are not filtered by
their Linux `virtual` path.
Transient status messages clear after five seconds.

- Appears only in the Android TV Leanback launcher (`LEANBACK_LAUNCHER`).
- Navigates Console Library, Game List, Controls Wizard, and Assignment screen via TV remote D-Pad/Select/Back AND Bluetooth gamepads.
- Loads bundled FCEUmm (NES), Supafaust (SNES), ares Mega Drive (Sega Genesis), mGBA (GB/GBC/GBA), Beetle PSX / PCSX-ReARMed (PS1) and Mupen64Plus-Next (accelerated GLideN64/OpenGL ES 3 through Kit2D; optional Angrylion/CXD4).
- Verify audio/video, analog controls, saves, cheats and your ROM sources on the target device.
- Persists battery saves, save states, cheats, and controller profiles across app suspend/restart.

The `preBuild` task builds the additional cores from the exact revisions in
`cmake/cores.json` using the selected NDK, then includes their ARM64 and ARM32 shared
libraries in the APK. First builds need internet access and take several minutes;
subsequent builds reuse matching binaries. Source caches are isolated from the
native builds and between Android ABIs; staged libraries live under
`app/build/generated/emulatorCores/<abi>`. The frontend and FCEUmm are built by CMake
for both ABIs. No console cores are omitted from the ARM32 build.

For a manual core build from the repository root:

```sh
for abi in arm64-v8a armeabi-v7a; do
  build_dir=build/android-cores
  if [ "$abi" = armeabi-v7a ]; then build_dir="$build_dir/$abi"; fi
  python3 scripts/build_cores.py --platform android --abi "$abi" --ndk "$ANDROID_NDK_ROOT" \
    --build-dir "$build_dir" \
    --output-dir "targets/android-tv/app/build/generated/emulatorCores/$abi"
done
```

Legal notices and core source revisions are packaged in `assets/licenses`.

### ARM32 Genesis coroutine regression

The Genesis core's raw ARM context-switch routine must be compiled in ARM mode,
even when its callers use Thumb. The build applies this only to `libco.c` on
`armeabi-v7a`; compiling that file as Thumb can crash at the first core frame.
The ARM32 overlay also preserves the ABI's VFP registers across switches, so
core execution cannot overwrite the host's floating-point timing state.
After building the ARM32 core, run the focused regression on an ARM32 device:

```sh
cmake -S cores/ares-md -B build/android-cores/armeabi-v7a/ares_md -DARES_MD_BUILD_TESTS=ON
cmake --build build/android-cores/armeabi-v7a/ares_md --target ares-md-arm32-coroutine-tests
adb push build/android-cores/armeabi-v7a/ares_md/ares-md-arm32-coroutine-tests /data/local/tmp/
adb shell chmod 700 /data/local/tmp/ares-md-arm32-coroutine-tests
adb shell /data/local/tmp/ares-md-arm32-coroutine-tests
```

The test performs 1,000 round-trip switches through the same libco source as the
Genesis core and checks caller and coroutine floating-point register values.
It does not read user ROMs or modify app data.

Before distributing a release, publish its matching complete source as described
in [docs/LICENSES.md](../../docs/LICENSES.md). No signing keys are stored in the repository.
PS1 uses software rendering; N64 defaults to accelerated OpenGL ES 3. Verify
compatibility and performance on the actual TV device.
