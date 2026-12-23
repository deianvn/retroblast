#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/input/RemoteController.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace retroblast::platform {

namespace {

std::optional<input::PhysicalButton> physicalButton(kit2d::ControllerButton button) noexcept {
    switch (button) {
    case kit2d::ControllerButton::A: return input::PhysicalButton::South;
    case kit2d::ControllerButton::B: return input::PhysicalButton::East;
    case kit2d::ControllerButton::X: return input::PhysicalButton::West;
    case kit2d::ControllerButton::Y: return input::PhysicalButton::North;
    case kit2d::ControllerButton::Back: return input::PhysicalButton::Back;
    case kit2d::ControllerButton::Guide: return input::PhysicalButton::Guide;
    case kit2d::ControllerButton::Start: return input::PhysicalButton::Start;
    case kit2d::ControllerButton::LeftStick: return input::PhysicalButton::LeftStick;
    case kit2d::ControllerButton::RightStick: return input::PhysicalButton::RightStick;
    case kit2d::ControllerButton::LeftShoulder: return input::PhysicalButton::LeftShoulder;
    case kit2d::ControllerButton::RightShoulder: return input::PhysicalButton::RightShoulder;
    case kit2d::ControllerButton::DPadUp: return input::PhysicalButton::DPadUp;
    case kit2d::ControllerButton::DPadDown: return input::PhysicalButton::DPadDown;
    case kit2d::ControllerButton::DPadLeft: return input::PhysicalButton::DPadLeft;
    case kit2d::ControllerButton::DPadRight: return input::PhysicalButton::DPadRight;
    case kit2d::ControllerButton::Misc1: return input::PhysicalButton::Misc1;
    case kit2d::ControllerButton::Touchpad: return input::PhysicalButton::Touchpad;
    default: return std::nullopt;
    }
}

std::optional<input::PhysicalAxis> physicalAxis(kit2d::ControllerAxis axis) noexcept {
    switch (axis) {
    case kit2d::ControllerAxis::LeftX: return input::PhysicalAxis::LeftX;
    case kit2d::ControllerAxis::LeftY: return input::PhysicalAxis::LeftY;
    case kit2d::ControllerAxis::RightX: return input::PhysicalAxis::RightX;
    case kit2d::ControllerAxis::RightY: return input::PhysicalAxis::RightY;
    case kit2d::ControllerAxis::LeftTrigger: return input::PhysicalAxis::LeftTrigger;
    case kit2d::ControllerAxis::RightTrigger: return input::PhysicalAxis::RightTrigger;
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

std::string classifyControllerType(kit2d::ControllerType type, const std::string& name) {
    switch (type) {
    case kit2d::ControllerType::PlayStation3: return "ps3";
    case kit2d::ControllerType::PlayStation4: return "dualshock4";
    case kit2d::ControllerType::PlayStation5: return "dualsense";
    case kit2d::ControllerType::Xbox: return "xbox";
    case kit2d::ControllerType::Switch: return "switch_pro";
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

UiCommand axisDirection(input::PhysicalAxis axis, bool positive) {
    if (axis == input::PhysicalAxis::LeftX) return positive ? UiCommand::Right : UiCommand::Left;
    if (axis == input::PhysicalAxis::LeftY) return positive ? UiCommand::Down : UiCommand::Up;
    return UiCommand::None;
}

} // namespace

bool TvPlatform::isVirtualController(const kit2d::ControllerInfo& info) {
    std::string name = info.name;
    std::transform(name.begin(), name.end(), name.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return name.find("virtual") != std::string::npos;
}

void TvPlatform::setHideVirtualControllers(bool hide) {
    if (hideVirtualControllers_ == hide) return;
    hideVirtualControllers_ = hide;
    controllerVisibilityChanged_ = true;
}

void TvPlatform::synchronizeControllerVisibility(input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    if (!controllerVisibilityChanged_) return;
    controllerVisibilityChanged_ = false;
    for (const auto& info : window_->controllers()) {
        if (!isVirtualController(info)) continue;
        if (hideVirtualControllers_) {
            if (registry.isConnected(info.id)) {
                registry.unregisterDevice(info.id);
                events.disconnectedDevices.push_back(info.id);
            }
            connectController(info, registry, events);
        } else if (navigationOnlyDevices_.erase(info.id)) {
            axisHighState_.erase(info.id);
            lastHatState_.erase(info.id);
            connectController(info, registry, events);
        }
    }
}

void TvPlatform::connectController(const kit2d::ControllerInfo& info, input::DeviceRegistry& registry,
                                   PlatformFrameEvents& events) {
    if (hideVirtualControllers_ && isVirtualController(info)) {
        if (navigationOnlyDevices_.try_emplace(info.id).second)
            kit2d::logInfo(("Synthetic TV input kept for navigation only: " + info.name).c_str());
        return;
    }
    events.connectedDevices.push_back(registry.registerDevice(buildDeviceIdentity(info)));
}

input::DeviceIdentity TvPlatform::buildDeviceIdentity(const kit2d::ControllerInfo& info) {
    input::DeviceIdentity device;
    device.runtimeId = info.id;
    device.baseName = info.name.empty() ? (info.mapped ? "Controller" : "USB Controller") : info.name;
    device.vendorId = info.vendor;
    device.productId = info.product;
    device.serial = info.serial;
    device.controllerTypeKey = info.mapped ? classifyControllerType(info.type, device.baseName) : "generic_gamepad";
    device.kind = device.controllerTypeKey == "tv_remote" ? input::ControllerKind::TvRemote : input::ControllerKind::Gamepad;
    const std::string prefix = info.mapped ? device.controllerTypeKey : "rawjoy";
    if (!info.serial.empty()) {
        device.individualDeviceKey = prefix + ":" + info.serial;
    } else {
        char vidPid[32];
        std::snprintf(vidPid, sizeof(vidPid), "%04x:%04x", info.vendor, info.product);
        device.individualDeviceKey = prefix + ":" + vidPid + ":" +
            (info.path.empty() ? std::to_string(info.id) : info.path);
    }
    return device;
}

UiCommand TvPlatform::navigationCommand(input::DeviceRuntimeId device, input::PhysicalButton button, UiCommand fallback) const {
    if (navigationControlResolver_) {
        if (const auto command = navigationControlResolver_(device, input::PhysicalControl::fromButton(button))) return *command;
    }
    if (navigationResolver_) {
        if (const auto command = navigationResolver_(device, button)) return *command;
    }
    return fallback;
}

UiCommand TvPlatform::navigationControlCommand(input::DeviceRuntimeId device, const input::PhysicalControl& control,
                                                UiCommand fallback) const {
    if (control.kind == input::PhysicalControlKind::Button)
        return navigationCommand(device, control.button, fallback);
    if (navigationControlResolver_) {
        if (const auto command = navigationControlResolver_(device, control)) return *command;
    }
    return fallback;
}

void TvPlatform::routeController(const kit2d::ControlEvent& event, input::DeviceRegistry& registry,
                                 PlatformFrameEvents& events) {
    if (const auto* added = std::get_if<kit2d::ControllerInfo>(&event)) {
        connectController(*added, registry, events);
    } else if (const auto* removed = std::get_if<kit2d::DeviceRemoved>(&event)) {
        axisHighState_.erase(removed->id);
        lastHatState_.erase(removed->id);
        if (navigationOnlyDevices_.erase(removed->id)) return;
        registry.unregisterDevice(removed->id);
        events.disconnectedDevices.push_back(removed->id);
    } else if (const auto* button = std::get_if<kit2d::ButtonEvent>(&event)) {
        if (const auto code = physicalButton(button->button))
            routeButton(button->id, *code, button->pressed, registry, events);
    } else if (const auto* raw = std::get_if<kit2d::RawButtonEvent>(&event)) {
        routeRawButton(*raw, registry, events);
    } else if (const auto* axis = std::get_if<kit2d::AxisEvent>(&event)) {
        if (const auto code = physicalAxis(axis->axis))
            routeAxis(axis->id, *code, axis->value, false, registry, events);
    } else if (const auto* rawAxis = std::get_if<kit2d::RawAxisEvent>(&event)) {
        if (rawAxis->axis < static_cast<unsigned>(input::PhysicalAxis::Count))
            routeAxis(rawAxis->id, static_cast<input::PhysicalAxis>(rawAxis->axis), rawAxis->value, true, registry, events);
    } else if (const auto* hat = std::get_if<kit2d::HatEvent>(&event)) {
        using Button = input::PhysicalButton;
        constexpr std::array buttons {Button::DPadUp, Button::DPadDown, Button::DPadLeft, Button::DPadRight};
        const std::array held {hat->up, hat->down, hat->left, hat->right};
        auto& previous = lastHatState_[hat->id];
        for (std::size_t i = 0; i < held.size(); ++i)
            if (previous[i] != held[i]) routeButton(hat->id, buttons[i], held[i], registry, events);
        previous = held;
    }
}

void TvPlatform::routeButton(input::DeviceRuntimeId device, input::PhysicalButton button, bool pressed,
                             input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    if (const auto remote = navigationOnlyDevices_.find(device); remote != navigationOnlyDevices_.end()) {
        const auto command = uiCommandForGamepadButton(button);
        if (command >= UiCommand::Up && command <= UiCommand::Right)
            remote->second[static_cast<std::size_t>(command) - static_cast<std::size_t>(UiCommand::Up)] = pressed;
        if (pressed && command != UiCommand::None) events.uiEvents.push_back({command, device, true});
        return;
    }
    if (!registry.isConnected(device)) return;
    registry.setButtonState(device, button, pressed);
    events.wizardEvents.push_back({device, input::PhysicalControl::fromButton(button), pressed, pressed ? 1.0f : 0.0f});
    if (!pressed) return;
    const auto identity = registry.findIdentity(device);
    const bool remote = identity && identity->kind == input::ControllerKind::TvRemote;
    const auto fallback = uiCommandForGamepadButton(button);
    const auto command = remote ? fallback : navigationCommand(device, button, fallback);
    if (command != UiCommand::None) events.uiEvents.push_back({command, device, remote});
}

void TvPlatform::routeRawButton(const kit2d::RawButtonEvent& event, input::DeviceRegistry& registry,
                                PlatformFrameEvents& events) {
    // Preserve each HID button for remapping even if legacy game bindings share an alias.
    using Button = input::PhysicalButton;
    constexpr std::array legacy {
        Button::West, Button::South, Button::East, Button::North, Button::LeftShoulder, Button::RightShoulder,
        Button::Back, Button::Start, Button::Back, Button::Start, Button::LeftStick, Button::RightStick
    };
    if (navigationOnlyDevices_.contains(event.id)) {
        if (!event.mappedDevice && event.button < legacy.size())
            routeButton(event.id, legacy[event.button], event.pressed, registry, events);
        return;
    }
    if (!registry.isConnected(event.id)) return;
    const auto control = input::PhysicalControl::fromRawButton(event.button);
    registry.setButtonState(event.id, control.button, event.pressed);
    events.wizardEvents.push_back({event.id, control, event.pressed, event.pressed ? 1.0f : 0.0f});
    UiCommand fallback = UiCommand::None;
    if (!event.mappedDevice && event.button < legacy.size()) {
        const auto alias = legacy[event.button];
        registry.setButtonState(event.id, alias, event.pressed);
        fallback = uiCommandForGamepadButton(alias);
    }
    if (!event.pressed) return;
    const auto command = navigationCommand(event.id, control.button, fallback);
    if (command != UiCommand::None) events.uiEvents.push_back({command, event.id, false});
}

void TvPlatform::routeAxis(input::DeviceRuntimeId device, input::PhysicalAxis axis, float value, bool raw,
                           input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    if (navigationOnlyDevices_.contains(device)) {
        routeAxisNavigation(device, axis, value, true, events);
        return;
    }
    if (!registry.isConnected(device)) return;
    const auto identity = registry.findIdentity(device);
    const bool remote = identity && identity->kind == input::ControllerKind::TvRemote;
    const bool trigger = axis == input::PhysicalAxis::LeftTrigger || axis == input::PhysicalAxis::RightTrigger;
    const auto control = input::PhysicalControl::fromAxis(axis, (!raw && trigger) || value >= 0);
    const float magnitude = std::fabs(value);
    registry.setAxisState(device, axis, value);
    events.wizardEvents.push_back({device, control, magnitude >= input::MappingWizard::kAxisCaptureThreshold, magnitude});
    routeAxisNavigation(device, axis, value, remote, events);
}

void TvPlatform::routeAxisNavigation(input::DeviceRuntimeId device, input::PhysicalAxis axis, float value,
                                     bool remote, PlatformFrameEvents& events) {
    auto& high = axisHighState_[device];
    const auto index = static_cast<std::size_t>(axis) * 2;
    for (unsigned positive = 0; positive < 2; ++positive) {
        const bool active = positive ? value >= 0.65f : value <= -0.65f;
        if (active && !high[index + positive]) {
            const auto control = input::PhysicalControl::fromAxis(axis, positive);
            const auto command = navigationControlCommand(device, control, axisDirection(axis, positive));
            if (command != UiCommand::None) events.uiEvents.push_back({command, device, remote});
        }
        high[index + positive] = active;
    }
}

void TvPlatform::collectHeldDirections(input::DeviceRegistry& registry, PlatformFrameEvents& events) const {
    auto hold = [&](UiCommand command, input::DeviceRuntimeId id, bool remote) {
        if (command < UiCommand::Up || command > UiCommand::Right) return;
        const auto duplicate = std::any_of(events.heldDirections.begin(), events.heldDirections.end(),
            [&](const auto& other) { return other.command == command && other.sourceDeviceId == id; });
        if (!duplicate) events.heldDirections.push_back({command, id, remote});
    };
    constexpr std::array directionCommands {UiCommand::Up, UiCommand::Down, UiCommand::Left, UiCommand::Right};
    for (unsigned key = 0; key < 256; ++key) {
        const auto control = input::PhysicalControl::fromRawButton(static_cast<std::uint8_t>(key));
        if (remoteNavigationState_.buttons[static_cast<std::size_t>(control.button)])
            hold(remoteNavigationCommand(static_cast<std::uint8_t>(key)), input::kTvRemoteController, true);
    }
    constexpr std::array axisCommands {UiCommand::Left, UiCommand::Right, UiCommand::Up, UiCommand::Down};
    for (const auto& [id, directions] : navigationOnlyDevices_) {
        for (std::size_t i = 0; i < directions.size(); ++i)
            if (directions[i]) hold(directionCommands[i], id, true);
        if (const auto axes = axisHighState_.find(id); axes != axisHighState_.end())
            for (std::size_t i = 0; i < axisCommands.size(); ++i)
                if (axes->second[i]) hold(axisCommands[i], id, true);
    }

    using Key = kit2d::Key;
    const auto& keyboard = window_->getInput().keys;
    auto arrow = [&](Key key, UiCommand command) {
        if (keyboard.isPressed(key) && !keyboardDirection(registry, kit2d::scanCode(key))) hold(command, 0, true);
    };
    arrow(Key::Up, UiCommand::Up);
    arrow(Key::Down, UiCommand::Down);
    arrow(Key::Left, UiCommand::Left);
    arrow(Key::Right, UiCommand::Right);
    for (const auto& device : registry.connectedDevices()) {
        const auto live = registry.stateOf(device.runtimeId);
        const bool remote = device.kind == input::ControllerKind::TvRemote;
        auto mapped = [&](const input::PhysicalControl& control, UiCommand fallback) {
            const auto command = remote ? fallback : navigationControlCommand(device.runtimeId, control, fallback);
            hold(command, device.runtimeId, remote);
        };
        for (std::size_t i = 0; i < live.buttons.size(); ++i) {
            if (!live.buttons[i]) continue;
            const auto button = static_cast<input::PhysicalButton>(i);
            mapped(input::PhysicalControl::fromButton(button), uiCommandForGamepadButton(button));
        }
        for (std::size_t i = 0; i < live.axes.size(); ++i) {
            if (std::fabs(live.axes[i]) < 0.65f) continue;
            const auto axis = static_cast<input::PhysicalAxis>(i);
            const bool positive = live.axes[i] > 0;
            mapped(input::PhysicalControl::fromAxis(axis, positive), axisDirection(axis, positive));
        }
    }
}

} // namespace retroblast::platform
