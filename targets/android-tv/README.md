# Android TV / Google TV Target

TV-only Android project targeting **ARM64 (`arm64-v8a`)** Android TV / Google TV devices
(such as NVIDIA Shield TV and Xiaomi TV boxes). Phone and tablet targets are excluded.

## Prerequisites

1. Android SDK (API 35) and Android NDK r26+.
2. Stage `kit2d`'s pinned SDL3 Android Java launcher sources once from the repository root:

```sh
cmake -DKIT2D_DEPENDENCY_DIR="$PWD/.deps" -P third_party/kit2d/cmake-modules/PrepareAndroid.cmake
```

This creates `.deps/kit2d-android/java` (`org.libsdl.app.SDLActivity` + `org.kit2d.Kit2DActivity`)
and `.deps/kit2d-android/kit2d-events.pro`.

## Build & Install

```sh
cd targets/android-tv
./gradlew assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

## Phase 0 Device Verification Checklist

- Appears only in the Android TV Leanback launcher (`LEANBACK_LAUNCHER`).
- Navigates Console Library, Game List, Controls Wizard, and Assignment screen via TV remote D-Pad/Select/Back AND Bluetooth gamepads.
- Loads bundled `libfceumm_libretro.so` and runs a user-provided `.nes` ROM with synced video/audio.
- Persists battery saves, save states, cheats, and controller profiles across app suspend/restart.
