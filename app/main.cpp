#include "retroblast/frontend/TvFrontendApp.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int listControllersAndExit() {
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
#ifdef SDL_HINT_JOYSTICK_HIDAPI_8BITDO
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_8BITDO, "1");
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_XBOX, "1");

    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_PumpEvents();
    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    std::printf("Detected SDL3 controllers: %d\n", count);
    for (int i = 0; i < count; ++i) {
        const SDL_JoystickID id = ids[i];
        const bool isPad = SDL_IsGamepad(id);
        const char* name = isPad ? SDL_GetGamepadNameForID(id) : SDL_GetJoystickNameForID(id);
        const Uint16 vid = isPad ? SDL_GetGamepadVendorForID(id) : SDL_GetJoystickVendorForID(id);
        const Uint16 pid = isPad ? SDL_GetGamepadProductForID(id) : SDL_GetJoystickProductForID(id);
        std::printf("  [%d] id=%u type=%s VID=%04x PID=%04x name='%s'\n",
            i, static_cast<unsigned>(id), isPad ? "gamepad" : "raw-joystick",
            vid, pid, name ? name : "unknown");
    }
    SDL_free(ids);
    SDL_Quit();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    retroblast::frontend::LaunchOptions options;

#if defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_TV) && TARGET_OS_TV)
    options.fullscreen = true;
#endif

#if defined(RETROBLAST_DEFAULT_NES_CORE_PATH)
    options.corePathOverride = RETROBLAST_DEFAULT_NES_CORE_PATH;
#endif

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--list-controllers") {
            return listControllersAndExit();
        } else if (arg == "--rom" && i + 1 < argc) {
            const std::string value = argv[++i];
            if (value.find("://") != std::string::npos) {
                options.initialRomUri = value;
            } else {
                options.initialRomPath = value;
            }
        } else if (arg == "--roms-dir" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto eq = spec.find('=');
            if (eq != std::string::npos && eq > 0 && eq + 1 < spec.size()) {
                options.coreRomsFolderOverrides.emplace_back(
                    spec.substr(0, eq),
                    spec.substr(eq + 1)
                );
            } else {
                options.coreRomsFolderOverrides.emplace_back("fceumm", spec);
            }
        } else if (arg == "--mount" && i + 1 < argc) {
            const std::string spec = argv[++i];
            const auto eq = spec.find('=');
            if (eq != std::string::npos && eq > 0 && eq + 1 < spec.size()) {
                options.initialMounts.emplace_back(
                    spec.substr(0, eq),
                    spec.substr(eq + 1)
                );
            } else {
                options.initialMounts.emplace_back("Custom Source", spec);
            }
        } else if (arg == "--core" && i + 1 < argc) {
            options.corePathOverride = argv[++i];
        } else if (arg == "--fs-encoding" && i + 1 < argc) {
            options.initialFilenameEncoding = argv[++i];
        } else if (arg == "--data-dir" && i + 1 < argc) {
            options.dataDirOverride = argv[++i];
        } else if (arg == "--fullscreen") {
            options.fullscreen = true;
        } else if (arg == "--hidden") {
            options.hidden = true;
        } else if (arg == "--headless-frames" && i + 1 < argc) {
            options.headlessFrames = std::atoi(argv[++i]);
        }
    }

    retroblast::frontend::TvFrontendApp app;
    std::string error;
    if (!app.initialize(options, &error)) {
        std::fprintf(stderr, "RetroBlast failed to initialize: %s\n", error.c_str());
        return 1;
    }

    return app.run();
}
