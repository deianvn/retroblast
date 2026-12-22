#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/input/KeyboardController.hpp"

namespace retroblast::platform {

namespace {

UiCommand uiCommandForKey(kit2d::Key key) noexcept {
    switch (key) {
    case kit2d::Key::Up: return UiCommand::Up;
    case kit2d::Key::Down: return UiCommand::Down;
    case kit2d::Key::Left: return UiCommand::Left;
    case kit2d::Key::Right: return UiCommand::Right;
    case kit2d::Key::Enter:
    case kit2d::Key::KeypadEnter:
    case kit2d::Key::Select:
    case kit2d::Key::Space:
        return UiCommand::Select;
    case kit2d::Key::Escape:
    case kit2d::Key::Backspace:
    case kit2d::Key::Back:
        return UiCommand::Back;
    case kit2d::Key::M:
    case kit2d::Key::Menu:
    case kit2d::Key::Tab:
        return UiCommand::Menu;
    case kit2d::Key::P:
        return UiCommand::Start;
    default:
        return UiCommand::None;
    }
}

} // namespace

void TvPlatform::syncKeyboards(input::DeviceRegistry& registry, PlatformFrameEvents& events, bool present) {
    for (unsigned side = 0; side < 2; ++side) {
        const auto device = input::keyboardController(side);
        if (present && !registry.isConnected(device.runtimeId)) {
            events.connectedDevices.push_back(registry.registerDevice(device));
        } else if (!present && registry.isConnected(device.runtimeId)) {
            registry.unregisterDevice(device.runtimeId);
            events.disconnectedDevices.push_back(device.runtimeId);
        }
    }
}

std::optional<PlatformUiEvent> TvPlatform::keyboardDirection(input::DeviceRegistry& registry, std::uint16_t scancode) const {
    for (const auto id : input::kKeyboardControllers) {
        if (!registry.isConnected(id)) continue;
        const auto command = navigationControlCommand(id, input::PhysicalControl::fromScancode(scancode), UiCommand::None);
        if (command >= UiCommand::Up && command <= UiCommand::Right) return PlatformUiEvent{command, id, false};
    }
    return std::nullopt;
}

void TvPlatform::releaseKeys(input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    for (const auto id : input::kKeyboardControllers) {
        const auto live = registry.stateOf(id);
        for (std::size_t i = static_cast<std::size_t>(input::PhysicalButton::KeyFirst); i < live.buttons.size(); ++i) {
            if (!live.buttons[i]) continue;
            const auto control = input::PhysicalControl::fromButton(static_cast<input::PhysicalButton>(i));
            registry.setButtonState(id, control.button, false);
            events.wizardEvents.push_back({id, control, false, 0});
        }
    }
}

void TvPlatform::routeKey(const kit2d::KeyEvent& key, KeyboardInputMode mode, bool editing,
                          input::DeviceRegistry& registry, PlatformFrameEvents& events) {
    if (!key.repeat && key.scanCode > 0 && key.scanCode < 512) {
        const auto control = input::PhysicalControl::fromScancode(key.scanCode);
        for (const auto id : input::kKeyboardControllers) {
            if (!registry.isConnected(id)) continue;
            registry.setButtonState(id, control.button, key.pressed);
            events.wizardEvents.push_back({id, control, key.pressed, key.pressed ? 1.0f : 0.0f});
        }
    }
    if (!key.pressed) return;
    using Key = kit2d::Key;
    if (mode != KeyboardInputMode::Menus) {
        if (key.repeat) return;
        if (key.scanCode == kit2d::scanCode(Key::Escape) || key.key == Key::Back)
            events.uiEvents.push_back({UiCommand::Back, 0, true});
        if (mode == KeyboardInputMode::Gameplay && key.key == Key::Menu)
            events.uiEvents.push_back({UiCommand::Menu, 0, true});
        if (mode == KeyboardInputMode::Capture && key.scanCode == kit2d::scanCode(Key::F1))
            events.uiEvents.push_back({UiCommand::Left, 0, true});
        if (mode == KeyboardInputMode::Capture && key.scanCode == kit2d::scanCode(Key::F2))
            events.uiEvents.push_back({UiCommand::Right, 0, true});
        return;
    }
    if (!editing && !key.repeat) {
        if (auto direction = keyboardDirection(registry, key.scanCode)) {
            events.uiEvents.push_back(*direction);
            return;
        }
    }
    const auto command = uiCommandForKey(events.text.commandKey(key, editing));
    if (command != UiCommand::None) events.uiEvents.push_back({command, 0, true});
}

} // namespace retroblast::platform
