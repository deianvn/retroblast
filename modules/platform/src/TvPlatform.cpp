#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/platform/Kit2dSdlBackend.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace retroblast::platform {
namespace {

std::optional<input::PhysicalButton> mapSdlGamepadButton(Uint8 button) noexcept {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return input::PhysicalButton::South;
    case SDL_GAMEPAD_BUTTON_EAST: return input::PhysicalButton::East;
    case SDL_GAMEPAD_BUTTON_WEST: return input::PhysicalButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH: return input::PhysicalButton::North;
    case SDL_GAMEPAD_BUTTON_BACK: return input::PhysicalButton::Back;
    case SDL_GAMEPAD_BUTTON_GUIDE: return input::PhysicalButton::Guide;
    case SDL_GAMEPAD_BUTTON_START: return input::PhysicalButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return input::PhysicalButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return input::PhysicalButton::RightStick;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return input::PhysicalButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return input::PhysicalButton::RightShoulder;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return input::PhysicalButton::DPadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return input::PhysicalButton::DPadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return input::PhysicalButton::DPadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return input::PhysicalButton::DPadRight;
    case SDL_GAMEPAD_BUTTON_MISC1: return input::PhysicalButton::Misc1;
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return input::PhysicalButton::Touchpad;
    default: return std::nullopt;
    }
}

std::optional<input::PhysicalAxis> mapSdlGamepadAxis(Uint8 axis) noexcept {
    switch (axis) {
    case SDL_GAMEPAD_AXIS_LEFTX: return input::PhysicalAxis::LeftX;
    case SDL_GAMEPAD_AXIS_LEFTY: return input::PhysicalAxis::LeftY;
    case SDL_GAMEPAD_AXIS_RIGHTX: return input::PhysicalAxis::RightX;
    case SDL_GAMEPAD_AXIS_RIGHTY: return input::PhysicalAxis::RightY;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return input::PhysicalAxis::LeftTrigger;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return input::PhysicalAxis::RightTrigger;
    default: return std::nullopt;
    }
}

UiCommand uiCommandForGamepadButton(input::PhysicalButton btn) noexcept {
    switch (btn) {
    case input::PhysicalButton::DPadUp: return UiCommand::Up;
    case input::PhysicalButton::DPadDown: return UiCommand::Down;
    case input::PhysicalButton::DPadLeft: return UiCommand::Left;
    case input::PhysicalButton::DPadRight: return UiCommand::Right;
    case input::PhysicalButton::South: return UiCommand::Select;
    case input::PhysicalButton::East: return UiCommand::Back;
    case input::PhysicalButton::Start: return UiCommand::Start;
    case input::PhysicalButton::Guide: return UiCommand::Menu;
    default: return UiCommand::None;
    }
}

UiCommand uiCommandForKey(SDL_Keycode key) noexcept {
    switch (key) {
    case SDLK_UP: return UiCommand::Up;
    case SDLK_DOWN: return UiCommand::Down;
    case SDLK_LEFT: return UiCommand::Left;
    case SDLK_RIGHT: return UiCommand::Right;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SELECT:
    case SDLK_SPACE:
        return UiCommand::Select;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE:
    case SDLK_AC_BACK:
        return UiCommand::Back;
    case SDLK_M:
    case SDLK_MENU:
    case SDLK_TAB:
        return UiCommand::Menu;
    case SDLK_P:
        return UiCommand::Start;
    default:
        return UiCommand::None;
    }
}

char translateTextKey(SDL_Keycode key, SDL_Keymod mod) noexcept {
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
    if (key >= SDLK_A && key <= SDLK_Z) {
        const char base = static_cast<char>('a' + (key - SDLK_A));
        return shift ? static_cast<char>(std::toupper(static_cast<unsigned char>(base))) : base;
    }
    if (key >= SDLK_0 && key <= SDLK_9) {
        static constexpr char kShifted[10] = { ')', '!', '@', '#', '$', '%', '^', '&', '*', '(' };
        const int idx = static_cast<int>(key - SDLK_0);
        return shift ? kShifted[idx] : static_cast<char>('0' + idx);
    }
    switch (key) {
    case SDLK_SPACE: return ' ';
    case SDLK_MINUS: return shift ? '_' : '-';
    case SDLK_EQUALS: return shift ? '+' : '=';
    case SDLK_LEFTBRACKET: return shift ? '{' : '[';
    case SDLK_RIGHTBRACKET: return shift ? '}' : ']';
    case SDLK_BACKSLASH: return shift ? '|' : '\\';
    case SDLK_SEMICOLON: return shift ? ':' : ';';
    case SDLK_APOSTROPHE: return shift ? '"' : '\'';
    case SDLK_GRAVE: return shift ? '~' : '`';
    case SDLK_COMMA: return shift ? '<' : ',';
    case SDLK_PERIOD: return shift ? '>' : '.';
    case SDLK_SLASH: return shift ? '?' : '/';
    default: return '\0';
    }
}

std::string classifyControllerType(SDL_Gamepad* pad, const std::string& name) {
    const SDL_GamepadType type = SDL_GetGamepadType(pad);
    switch (type) {
    case SDL_GAMEPAD_TYPE_PS3: return "ps3";
    case SDL_GAMEPAD_TYPE_PS4: return "dualshock4";
    case SDL_GAMEPAD_TYPE_PS5: return "dualsense";
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return "xbox";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "switch_pro";
    default: break;
    }

    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (lower.find("dualshock 4") != std::string::npos || lower.find("ps4") != std::string::npos) {
        return "dualshock4";
    }
    if (lower.find("dualsense") != std::string::npos || lower.find("ps5") != std::string::npos) {
        return "dualsense";
    }
    if (lower.find("xbox") != std::string::npos) {
        return "xbox";
    }
    if (lower.find("remote") != std::string::npos || lower.find("siri") != std::string::npos) {
        return "tv_remote";
    }
    return "generic_gamepad";
}

} // namespace

TvPlatform::TvPlatform() = default;

TvPlatform::~TvPlatform() {
    shutdown();
}

bool TvPlatform::initialize(
    const TvPlatformConfig& config,
    input::DeviceRegistry& registry,
    std::string* errorOut
) {
    shutdown();

    try {
        // Initialize kit2d with SDL3 external backend (video, audio, gamepad, events).
        kit_ = std::make_unique<kit2d::Kit>(
            kit2d::Flags::INIT_VIDEO |
            kit2d::Flags::INIT_AUDIO |
            kit2d::Flags::INIT_GAMECONTROLLER |
            kit2d::Flags::INIT_EVENTS
        );

        std::uint32_t winFlags = kit2d::Flags::WINDOW_ALLOW_HIGHDPI;
        if (config.hidden) {
            winFlags |= kit2d::Flags::WINDOW_HIDDEN;
        } else if (config.fullscreen) {
            winFlags |= kit2d::Flags::WINDOW_FULLSCREEN_DESKTOP;
        } else {
            winFlags |= kit2d::Flags::WINDOW_RESIZABLE;
        }

        window_ = std::make_unique<kit2d::Window>(
            config.windowTitle.c_str(),
            kit2d::Flags::WINDOWPOS_CENTERED,
            kit2d::Flags::WINDOWPOS_CENTERED,
            config.initialWidth,
            config.initialHeight,
            winFlags
        );
    } catch (const std::exception& ex) {
        if (errorOut) {
            *errorOut = ex.what();
        }
        shutdown();
        return false;
    }

    // Enumerate any already-connected gamepads and raw HID joysticks (e.g. adapters in D-Input mode).
    PlatformFrameEvents initialEvents;
    int joyCount = 0;
    std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> joysticks {
        SDL_GetJoysticks(&joyCount),
        SDL_free
    };
    for (int i = 0; i < joyCount; ++i) {
        const SDL_JoystickID id = joysticks.get()[i];
        if (SDL_IsGamepad(id)) {
            openGamepad(id, registry, initialEvents);
        } else {
            openRawJoystick(id, registry, initialEvents);
        }
    }

    return true;
}

void TvPlatform::shutdown() {
    closeAudio();

    if (emulatorTexture_) {
        SDL_DestroyTexture(emulatorTexture_);
        emulatorTexture_ = nullptr;
    }
    textureWidth_ = 0;
    textureHeight_ = 0;

    for (auto& [id, pad] : openGamepads_) {
        if (pad) {
            SDL_CloseGamepad(pad);
        }
    }
    openGamepads_.clear();
    for (auto& [id, joy] : openRawJoysticks_) {
        if (joy) {
            SDL_CloseJoystick(joy);
        }
    }
    openRawJoysticks_.clear();
    axisHighState_.clear();
    lastHatState_.clear();

    window_.reset();
    kit_.reset();
}

UiCommand TvPlatform::navigationCommand(input::DeviceRuntimeId device, input::PhysicalButton button, UiCommand fallback) const {
    if (navigationResolver_) {
        if (const auto command = navigationResolver_(device, button)) return *command;
    }
    return fallback;
}

PlatformFrameEvents TvPlatform::pollEvents(input::DeviceRegistry& registry, bool textEntryActive) {
    PlatformFrameEvents events;
    SDL_Event ev {};

    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            events.quitRequested = true;
            break;

        case SDL_EVENT_WILL_ENTER_BACKGROUND:
        case SDL_EVENT_DID_ENTER_BACKGROUND:
            events.enteredBackground = true;
            break;

        case SDL_EVENT_DID_ENTER_FOREGROUND:
            events.enteredForeground = true;
            break;

        case SDL_EVENT_GAMEPAD_ADDED:
            closeRawJoystick(ev.gdevice.which, registry, events);
            openGamepad(ev.gdevice.which, registry, events);
            break;

        case SDL_EVENT_GAMEPAD_REMOVED:
            closeGamepad(ev.gdevice.which, registry, events);
            break;

        case SDL_EVENT_JOYSTICK_ADDED:
            if (!SDL_IsGamepad(ev.jdevice.which)) {
                openRawJoystick(ev.jdevice.which, registry, events);
            }
            break;

        case SDL_EVENT_JOYSTICK_REMOVED:
            if (openRawJoysticks_.find(ev.jdevice.which) != openRawJoysticks_.end()) {
                closeRawJoystick(ev.jdevice.which, registry, events);
            }
            break;

        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP: {
            const auto mappedPad = openGamepads_.find(ev.jbutton.which);
            const bool rawDevice = openRawJoysticks_.contains(ev.jbutton.which);
            if (!rawDevice && mappedPad == openGamepads_.end()) break;
            if (mappedPad != openGamepads_.end()) {
                int count = 0;
                auto** bindings = SDL_GetGamepadBindings(mappedPad->second, &count);
                bool mapped = false;
                for (int i = 0; bindings && i < count; ++i) {
                    if (bindings[i]->input_type == SDL_GAMEPAD_BINDTYPE_BUTTON &&
                        bindings[i]->input.button == ev.jbutton.button &&
                        ((bindings[i]->output_type == SDL_GAMEPAD_BINDTYPE_BUTTON &&
                            mapSdlGamepadButton(static_cast<Uint8>(bindings[i]->output.button)).has_value()) ||
                         (bindings[i]->output_type == SDL_GAMEPAD_BINDTYPE_AXIS &&
                            mapSdlGamepadAxis(static_cast<Uint8>(bindings[i]->output.axis.axis)).has_value()))) {
                        mapped = true;
                        break;
                    }
                }
                SDL_free(bindings);
                if (mapped) break; // The standard gamepad event handles this button once.
            }
            const bool pressed = (ev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN);
            const auto devId = static_cast<input::DeviceRuntimeId>(ev.jbutton.which);
            // Common D-Input / HID button numbering fallback (still remappable via Wizard).
            static constexpr std::array<input::PhysicalButton, 12> kRawMap {
                input::PhysicalButton::West,
                input::PhysicalButton::South,
                input::PhysicalButton::East,
                input::PhysicalButton::North,
                input::PhysicalButton::LeftShoulder,
                input::PhysicalButton::RightShoulder,
                input::PhysicalButton::Back,
                input::PhysicalButton::Start,
                input::PhysicalButton::Back,
                input::PhysicalButton::Start,
                input::PhysicalButton::LeftStick,
                input::PhysicalButton::RightStick,
            };
            // Always retain the physical button identity; guessed navigation labels can alias.
            const auto control = input::PhysicalControl::fromRawButton(ev.jbutton.button);
            registry.setButtonState(devId, control.button, pressed);
            events.wizardEvents.push_back({devId, control, pressed, pressed ? 1.0f : 0.0f});
            UiCommand fallback = UiCommand::None;
            if (rawDevice && ev.jbutton.button < kRawMap.size()) {
                const auto button = kRawMap[ev.jbutton.button];
                registry.setButtonState(devId, button, pressed); // Legacy gameplay bindings.
                fallback = uiCommandForGamepadButton(button);
            }
            if (pressed) {
                const auto command = navigationCommand(devId, control.button, fallback);
                if (command != UiCommand::None) events.uiEvents.push_back({command, devId, false});
            }
            break;
        }

        case SDL_EVENT_JOYSTICK_HAT_MOTION: {
            if (openRawJoysticks_.find(ev.jhat.which) == openRawJoysticks_.end()) {
                break;
            }
            const auto devId = static_cast<input::DeviceRuntimeId>(ev.jhat.which);
            const Uint8 prev = lastHatState_[ev.jhat.which];
            const Uint8 now = ev.jhat.value;
            lastHatState_[ev.jhat.which] = now;

            auto handleDir = [&](Uint8 mask, input::PhysicalButton btn, UiCommand cmd) {
                const bool wasOn = (prev & mask) != 0;
                const bool isOn = (now & mask) != 0;
                if (wasOn == isOn) {
                    return;
                }
                registry.setButtonState(devId, btn, isOn);
                events.wizardEvents.push_back({
                    devId,
                    input::PhysicalControl::fromButton(btn),
                    isOn,
                    isOn ? 1.0f : 0.0f
                });
                if (isOn) {
                    const auto command = navigationCommand(devId, btn, cmd);
                    if (command != UiCommand::None) events.uiEvents.push_back({command, devId, false});
                }
            };
            handleDir(SDL_HAT_UP, input::PhysicalButton::DPadUp, UiCommand::Up);
            handleDir(SDL_HAT_DOWN, input::PhysicalButton::DPadDown, UiCommand::Down);
            handleDir(SDL_HAT_LEFT, input::PhysicalButton::DPadLeft, UiCommand::Left);
            handleDir(SDL_HAT_RIGHT, input::PhysicalButton::DPadRight, UiCommand::Right);
            break;
        }

        case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
            if (openRawJoysticks_.find(ev.jaxis.which) == openRawJoysticks_.end() || ev.jaxis.axis >= 4) {
                break;
            }
            const auto devId = static_cast<input::DeviceRuntimeId>(ev.jaxis.which);
            const auto axis = static_cast<input::PhysicalAxis>(ev.jaxis.axis);
            const float normalized = std::clamp(static_cast<float>(ev.jaxis.value) / 32767.0f, -1.0f, 1.0f);
            registry.setAxisState(devId, axis, normalized);
            const float mag = std::fabs(normalized);
            events.wizardEvents.push_back({
                devId,
                input::PhysicalControl::fromAxis(axis, normalized >= 0.0f),
                mag >= input::MappingWizard::kAxisCaptureThreshold,
                mag
            });
            break;
        }

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            const bool pressed = (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            const auto btnOpt = mapSdlGamepadButton(ev.gbutton.button);
            if (!btnOpt.has_value()) {
                break;
            }
            const auto devId = static_cast<input::DeviceRuntimeId>(ev.gbutton.which);
            registry.setButtonState(devId, *btnOpt, pressed);
            const auto identity = registry.findIdentity(devId);
            const bool remote = identity && identity->kind == input::ControllerKind::TvRemote;

            events.wizardEvents.push_back({
                devId,
                input::PhysicalControl::fromButton(*btnOpt),
                pressed,
                pressed ? 1.0f : 0.0f
            });

            if (pressed) {
                const UiCommand cmd = remote ? uiCommandForGamepadButton(*btnOpt) :
                    navigationCommand(devId, *btnOpt, uiCommandForGamepadButton(*btnOpt));
                if (cmd != UiCommand::None) {
                    events.uiEvents.push_back({ cmd, devId, remote });
                }
            }
            break;
        }

        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            const auto axisOpt = mapSdlGamepadAxis(ev.gaxis.axis);
            if (!axisOpt.has_value()) {
                break;
            }
            const auto devId = static_cast<input::DeviceRuntimeId>(ev.gaxis.which);
            const auto identity = registry.findIdentity(devId);
            const bool remote = identity && identity->kind == input::ControllerKind::TvRemote;
            const float normalized = std::clamp(
                static_cast<float>(ev.gaxis.value) / 32767.0f,
                -1.0f,
                1.0f
            );
            registry.setAxisState(devId, *axisOpt, normalized);

            const bool isTrigger = (*axisOpt == input::PhysicalAxis::LeftTrigger ||
                *axisOpt == input::PhysicalAxis::RightTrigger);
            const float mag = std::fabs(normalized);
            const bool positive = (normalized >= 0.0f);
            events.wizardEvents.push_back({
                devId,
                input::PhysicalControl::fromAxis(*axisOpt, isTrigger ? true : positive),
                mag >= input::MappingWizard::kAxisCaptureThreshold,
                mag
            });

            // Convert left stick edges into TV UI directional navigation.
            if (*axisOpt == input::PhysicalAxis::LeftX || *axisOpt == input::PhysicalAxis::LeftY) {
                auto& high = axisHighState_[ev.gaxis.which];
                const std::size_t negIdx = (*axisOpt == input::PhysicalAxis::LeftX) ? 0 : 2;
                const std::size_t posIdx = negIdx + 1;

                const bool negNow = normalized <= -0.65f;
                const bool posNow = normalized >= 0.65f;
                if (negNow && !high[negIdx]) {
                    events.uiEvents.push_back({
                        *axisOpt == input::PhysicalAxis::LeftX ? UiCommand::Left : UiCommand::Up,
                        devId,
                        remote
                    });
                }
                if (posNow && !high[posIdx]) {
                    events.uiEvents.push_back({
                        *axisOpt == input::PhysicalAxis::LeftX ? UiCommand::Right : UiCommand::Down,
                        devId,
                        remote
                    });
                }
                if (std::fabs(normalized) <= 0.30f) {
                    high[negIdx] = false;
                    high[posIdx] = false;
                } else {
                    high[negIdx] = negNow;
                    high[posIdx] = posNow;
                }
            }
            break;
        }

        case SDL_EVENT_KEY_DOWN: {
            if (textEntryActive) {
                if (ev.key.key == SDLK_BACKSPACE) {
                    events.backspacePressed = true;
                    break;
                }
                if (ev.key.key == SDLK_TAB && !ev.key.repeat) {
                    events.uiEvents.push_back({ UiCommand::Down, 0, true });
                    break;
                }
                if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER ||
                    ev.key.key == SDLK_ESCAPE ||
                    ev.key.key == SDLK_UP || ev.key.key == SDLK_DOWN ||
                    ev.key.key == SDLK_LEFT || ev.key.key == SDLK_RIGHT) {
                    if (!ev.key.repeat) {
                        const UiCommand cmd = uiCommandForKey(ev.key.key);
                        if (cmd != UiCommand::None) {
                            events.uiEvents.push_back({ cmd, 0, true });
                        }
                    }
                    break;
                }
                if ((ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0) {
                    const char ch = translateTextKey(ev.key.key, ev.key.mod);
                    if (ch != '\0') {
                        events.typedChars.push_back(ch);
                        break;
                    }
                }
                break;
            }
            if (ev.key.repeat) {
                break;
            }
            const UiCommand cmd = uiCommandForKey(ev.key.key);
            if (cmd != UiCommand::None) {
                events.uiEvents.push_back({ cmd, 0, true });
            }
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            if (ev.button.which == SDL_TOUCH_MOUSEID) {
                break;
            }
            if (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT) {
                float rx = ev.button.x;
                float ry = ev.button.y;
                if (SDL_Renderer* r = sdlRenderer()) {
                    SDL_RenderCoordinatesFromWindow(r, ev.button.x, ev.button.y, &rx, &ry);
                }
                events.pointerEvents.push_back({
                    rx,
                    ry,
                    ev.button.button == SDL_BUTTON_LEFT,
                    ev.button.button == SDL_BUTTON_RIGHT,
                    0
                });
            }
            break;
        }

        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED: {
            const auto outSz = outputSize();
            const float fx = ev.tfinger.x * static_cast<float>(outSz.x > 0 ? outSz.x : 1280);
            const float fy = ev.tfinger.y * static_cast<float>(outSz.y > 0 ? outSz.y : 720);
            if (ev.type == SDL_EVENT_FINGER_DOWN) {
                if (!hasActiveFinger_) {
                    hasActiveFinger_ = true;
                    activeFingerId_ = ev.tfinger.fingerID;
                    events.touchEvents.push_back({ PlatformTouchPhase::Down, fx, fy });
                }
            } else if (hasActiveFinger_ && ev.tfinger.fingerID == activeFingerId_) {
                if (ev.type == SDL_EVENT_FINGER_MOTION) {
                    events.touchEvents.push_back({ PlatformTouchPhase::Move, fx, fy });
                } else {
                    const auto phase = (ev.type == SDL_EVENT_FINGER_CANCELED)
                        ? PlatformTouchPhase::Cancel
                        : PlatformTouchPhase::Up;
                    hasActiveFinger_ = false;
                    events.touchEvents.push_back({ phase, fx, fy });
                }
            }
            break;
        }

        case SDL_EVENT_MOUSE_WHEEL: {
            if (ev.wheel.y != 0.0f) {
                events.pointerEvents.push_back({
                    0.0f,
                    0.0f,
                    false,
                    false,
                    ev.wheel.y > 0.0f ? 1 : -1
                });
            }
            break;
        }

        default:
            break;
        }
    }

    if (SDL_Window* window = sdlWindow(); window && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) {
        const auto* keyboard = SDL_GetKeyboardState(nullptr);
        bool up = keyboard[SDL_SCANCODE_UP], down = keyboard[SDL_SCANCODE_DOWN];
        for (const auto& [id, pad] : openGamepads_) {
            (void)id;
            up |= SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) ||
                SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) < -18000;
            down |= SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) ||
                SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) > 18000;
        }
        events.verticalNavigation = up == down ? 0 : up ? -1 : 1;
    }
    return events;
}

void TvPlatform::uploadEmulatorFrame(const host::VideoFrame& frame) {
    SDL_Renderer* renderer = sdlRenderer();
    if (!renderer || frame.width == 0 || frame.height == 0 || frame.rgbaPixels.empty()) {
        return;
    }

    if (!emulatorTexture_ || textureWidth_ != frame.width || textureHeight_ != frame.height) {
        if (emulatorTexture_) {
            SDL_DestroyTexture(emulatorTexture_);
            emulatorTexture_ = nullptr;
        }
        emulatorTexture_ = SDL_CreateTexture(
            renderer,
            SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STREAMING,
            static_cast<int>(frame.width),
            static_cast<int>(frame.height)
        );
        if (!emulatorTexture_) {
            return;
        }
        SDL_SetTextureScaleMode(emulatorTexture_, linearFiltering_ ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        textureWidth_ = frame.width;
        textureHeight_ = frame.height;
    }

    SDL_UpdateTexture(
        emulatorTexture_,
        nullptr,
        frame.rgbaPixels.data(),
        static_cast<int>(frame.width * 4)
    );
}

void TvPlatform::setVideoFiltering(bool linear) {
    linearFiltering_ = linear;
    if (emulatorTexture_) SDL_SetTextureScaleMode(emulatorTexture_, linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
}

void TvPlatform::renderEmulatorFrame(int dstX, int dstY, int dstW, int dstH) {
    SDL_Renderer* renderer = sdlRenderer();
    if (!renderer || !emulatorTexture_) {
        return;
    }
    const SDL_FRect dst {
        static_cast<float>(dstX),
        static_cast<float>(dstY),
        static_cast<float>(dstW),
        static_cast<float>(dstH)
    };
    SDL_RenderTexture(renderer, emulatorTexture_, nullptr, &dst);
}

bool TvPlatform::configureAudio(double sampleRateHz, std::string* errorOut) {
    const int rate = std::clamp(static_cast<int>(std::lround(sampleRateHz)), 8000, 192000);
    if (audioStream_ && std::fabs(currentSampleRateHz_ - static_cast<double>(rate)) < 1.0) {
        return true;
    }

    closeAudio();

    SDL_AudioSpec spec {};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = rate;

    audioStream_ = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
        &spec,
        nullptr,
        nullptr
    );
    if (!audioStream_) {
        if (errorOut) {
            *errorOut = SDL_GetError();
        }
        return false;
    }

    currentSampleRateHz_ = static_cast<double>(rate);
    audioPaused_ = false;
    SDL_ResumeAudioStreamDevice(audioStream_);
    return true;
}

void TvPlatform::pumpAudio(host::AudioRingBuffer& ringBuffer) {
    if (!audioStream_ || audioPaused_) {
        return;
    }

    // Keep queued latency bounded (~90 ms max) so audio stays synchronized on 50/60 Hz TVs.
    const int maxQueuedBytes = static_cast<int>(currentSampleRateHz_ * 0.090) * 4;
    const int queuedBytes = SDL_GetAudioStreamQueued(audioStream_);
    if (queuedBytes >= maxQueuedBytes) {
        return;
    }

    const std::size_t desiredFrames = static_cast<std::size_t>((maxQueuedBytes - queuedBytes) / 4);
    if (desiredFrames == 0) {
        return;
    }

    audioScratch_.resize(desiredFrames * 2);
    const std::size_t popped = ringBuffer.popFrames(audioScratch_.data(), desiredFrames);
    if (popped > 0) {
        SDL_PutAudioStreamData(
            audioStream_,
            audioScratch_.data(),
            static_cast<int>(popped * 2 * sizeof(std::int16_t))
        );
    }
}

void TvPlatform::setAudioPaused(bool paused) {
    audioPaused_ = paused;
    if (!audioStream_) {
        return;
    }
    if (paused) {
        SDL_PauseAudioStreamDevice(audioStream_);
        SDL_ClearAudioStream(audioStream_);
    } else {
        SDL_ResumeAudioStreamDevice(audioStream_);
    }
}

void TvPlatform::closeAudio() {
    if (audioStream_) {
        SDL_DestroyAudioStream(audioStream_);
        audioStream_ = nullptr;
    }
    currentSampleRateHz_ = 0.0;
    audioPaused_ = false;
}

kit2d::Point TvPlatform::outputSize() const {
    if (!Kit2dSdlBridge::activeRenderer()) {
        return { 1280, 720 };
    }
    return graphics_.getOutputSize();
}

SDL_Renderer* TvPlatform::sdlRenderer() const noexcept {
    return Kit2dSdlBridge::activeRenderer();
}

SDL_Window* TvPlatform::sdlWindow() const noexcept {
    return Kit2dSdlBridge::activeWindow();
}

void TvPlatform::openGamepad(
    SDL_JoystickID id,
    input::DeviceRegistry& registry,
    PlatformFrameEvents& out
) {
    if (openGamepads_.find(id) != openGamepads_.end()) {
        return;
    }
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) {
        return;
    }
    openGamepads_[id] = pad;
    const auto identity = registry.registerDevice(buildDeviceIdentity(pad, id));
    SDL_Log("RetroBlast: Gamepad connected: %s (VID=%04x PID=%04x type=%s)",
        identity.displayName.c_str(), identity.vendorId, identity.productId, identity.controllerTypeKey.c_str());
    out.connectedDevices.push_back(identity);
}

void TvPlatform::closeGamepad(
    SDL_JoystickID id,
    input::DeviceRegistry& registry,
    PlatformFrameEvents& out
) {
    auto it = openGamepads_.find(id);
    if (it != openGamepads_.end()) {
        if (it->second) {
            SDL_CloseGamepad(it->second);
        }
        openGamepads_.erase(it);
    }
    axisHighState_.erase(id);
    const auto devId = static_cast<input::DeviceRuntimeId>(id);
    registry.unregisterDevice(devId);
    out.disconnectedDevices.push_back(devId);
}

void TvPlatform::openRawJoystick(
    SDL_JoystickID id,
    input::DeviceRegistry& registry,
    PlatformFrameEvents& out
) {
    if (openGamepads_.find(id) != openGamepads_.end() ||
        openRawJoysticks_.find(id) != openRawJoysticks_.end()) {
        return;
    }
    SDL_Joystick* joy = SDL_OpenJoystick(id);
    if (!joy) {
        return;
    }
    openRawJoysticks_[id] = joy;
    const auto identity = registry.registerDevice(buildRawJoystickIdentity(joy, id));
    SDL_Log("RetroBlast: Raw joystick connected (unmapped fallback): %s (VID=%04x PID=%04x)",
        identity.displayName.c_str(), identity.vendorId, identity.productId);
    out.connectedDevices.push_back(identity);
}

void TvPlatform::closeRawJoystick(
    SDL_JoystickID id,
    input::DeviceRegistry& registry,
    PlatformFrameEvents& out
) {
    auto it = openRawJoysticks_.find(id);
    if (it == openRawJoysticks_.end()) {
        return;
    }
    if (it->second) {
        SDL_CloseJoystick(it->second);
    }
    openRawJoysticks_.erase(it);
    lastHatState_.erase(id);
    const auto devId = static_cast<input::DeviceRuntimeId>(id);
    registry.unregisterDevice(devId);
    out.disconnectedDevices.push_back(devId);
}

input::DeviceIdentity TvPlatform::buildRawJoystickIdentity(SDL_Joystick* joy, SDL_JoystickID id) const {
    input::DeviceIdentity identity;
    identity.runtimeId = static_cast<input::DeviceRuntimeId>(id);
    const char* rawName = SDL_GetJoystickName(joy);
    identity.baseName = (rawName && rawName[0] != '\0') ? rawName : "USB Controller";
    identity.vendorId = SDL_GetJoystickVendor(joy);
    identity.productId = SDL_GetJoystickProduct(joy);
    const char* rawSerial = SDL_GetJoystickSerial(joy);
    if (rawSerial && rawSerial[0] != '\0') {
        identity.serial = rawSerial;
    }
    identity.controllerTypeKey = "generic_gamepad";
    identity.kind = input::ControllerKind::Gamepad;

    if (!identity.serial.empty()) {
        identity.individualDeviceKey = "rawjoy:" + identity.serial;
    } else {
        char vidPid[32];
        std::snprintf(vidPid, sizeof(vidPid), "%04x:%04x", identity.vendorId, identity.productId);
        const char* path = SDL_GetJoystickPath(joy);
        identity.individualDeviceKey = std::string("rawjoy:") + vidPid + ":" +
            (path && path[0] ? std::string(path) : std::to_string(identity.runtimeId));
    }
    return identity;
}

input::DeviceIdentity TvPlatform::buildDeviceIdentity(SDL_Gamepad* pad, SDL_JoystickID id) const {
    input::DeviceIdentity identity;
    identity.runtimeId = static_cast<input::DeviceRuntimeId>(id);

    const char* rawName = SDL_GetGamepadName(pad);
    identity.baseName = (rawName && rawName[0] != '\0') ? rawName : "Controller";
    identity.vendorId = SDL_GetGamepadVendor(pad);
    identity.productId = SDL_GetGamepadProduct(pad);
    const char* rawSerial = SDL_GetGamepadSerial(pad);
    if (rawSerial && rawSerial[0] != '\0') {
        identity.serial = rawSerial;
    }
    identity.controllerTypeKey = classifyControllerType(pad, identity.baseName);
    identity.kind = (identity.controllerTypeKey == "tv_remote")
        ? input::ControllerKind::TvRemote
        : input::ControllerKind::Gamepad;

    if (!identity.serial.empty()) {
        identity.individualDeviceKey = identity.controllerTypeKey + ":" + identity.serial;
    } else {
        char vidPid[32];
        std::snprintf(vidPid, sizeof(vidPid), "%04x:%04x", identity.vendorId, identity.productId);
        const char* path = SDL_GetGamepadPath(pad);
        identity.individualDeviceKey = identity.controllerTypeKey + ":" + vidPid + ":" +
            (path && path[0] ? std::string(path) : std::to_string(identity.runtimeId));
    }
    return identity;
}

} // namespace retroblast::platform
