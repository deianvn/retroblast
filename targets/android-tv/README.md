# Android TV / Google TV Target

TV-only Android project targeting **ARM64 (`arm64-v8a`)** Android TV / Google TV devices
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
./gradlew assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

## Device verification

- Appears only in the Android TV Leanback launcher (`LEANBACK_LAUNCHER`).
- Navigates Console Library, Game List, Controls Wizard, and Assignment screen via TV remote D-Pad/Select/Back AND Bluetooth gamepads.
- Loads bundled FCEUmm (NES), Supafaust (SNES), ares Mega Drive (Sega Genesis), mGBA (GB/GBC/GBA), Beetle PSX / PCSX-ReARMed (PS1) and Mupen64Plus-Next (accelerated GLideN64/OpenGL ES 3 through Kit2D; optional Angrylion/CXD4).
- Verify audio/video, analog controls, saves, cheats and your ROM sources on the target device.
- Persists battery saves, save states, cheats, and controller profiles across app suspend/restart.

The `preBuild` task builds the additional cores from the exact revisions in
`cmake/cores.json` using the selected NDK, then includes their ARM64 shared
libraries in the APK. First builds need internet access and take several minutes;
subsequent builds reuse matching binaries. Source caches are isolated from the
native builds. The frontend and FCEUmm are built by CMake as before.

For a manual core build from the repository root:

```sh
python3 scripts/build_cores.py --platform android --ndk "$ANDROID_NDK_ROOT" \
  --build-dir build/android-cores \
  --output-dir targets/android-tv/app/src/main/jniLibs/arm64-v8a
```

Legal notices and core source revisions are packaged in `assets/licenses`.
Before distributing a release, publish its matching complete source as described
in [docs/LICENSES.md](../../docs/LICENSES.md). No signing keys are stored in the repository.
PS1 and N64 use software rendering; verify performance on the actual TV device.
