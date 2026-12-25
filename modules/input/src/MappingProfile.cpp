#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/KeyboardController.hpp"

#include <algorithm>

namespace retroblast::input {

bool MappingProfile::isMenuShortcutHeld(const DeviceLiveState& live) const noexcept {
    if (!live.connected) return false;
    auto held = [&](PhysicalButton button) {
        const auto index = static_cast<std::size_t>(button);
        return index < live.buttons.size() && live.buttons[index];
    };
    if (!menuShortcut.empty()) return std::all_of(menuShortcut.begin(), menuShortcut.end(), held);
    return held(pauseButton) || (allowStartSelectPauseChord && held(PhysicalButton::Start) && held(PhysicalButton::Back));
}

std::string MappingProfile::menuShortcutLabel() const {
    if (menuShortcut.empty()) {
        return PhysicalControl::fromButton(pauseButton).displayLabel(controllerTypeKey) +
            (allowStartSelectPauseChord ? " OR Select + Start" : "");
    }
    std::string result;
    for (const auto button : menuShortcut) {
        if (!result.empty()) result += " + ";
        result += PhysicalControl::fromButton(button).displayLabel(controllerTypeKey);
    }
    return result;
}

std::optional<PhysicalControl> MappingProfile::bindingFor(adapters::ActionId action) const {
    const auto it = bindings.find(action);
    if (it == bindings.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::uint8_t MappingProfile::modifiersFor(adapters::ActionId action) const noexcept {
    const auto found = bindingModifiers.find(action);
    return found == bindingModifiers.end() ? 0 : found->second;
}

std::uint8_t MappingProfile::heldModifiers(const DeviceLiveState& live) const noexcept {
    std::uint8_t mask = 0;
    for (std::size_t i = 0; i < modifierButtons.size(); ++i)
        if (modifierButtons[i] && live.buttons[static_cast<std::size_t>(*modifierButtons[i])])
            mask |= static_cast<std::uint8_t>(1u << i);
    return mask;
}

bool MappingProfile::isModifierButton(PhysicalButton button) const noexcept {
    return std::any_of(modifierButtons.begin(), modifierButtons.end(),
        [&](const auto& modifier) { return modifier == button; });
}

bool MappingProfile::isBindingEnabled(adapters::ActionId action, const DeviceLiveState& live, bool rawDevice) const noexcept {
    const auto binding = bindingFor(action);
    if (!binding) return false;
    const auto sameButton = [&](PhysicalButton first, PhysicalButton second) {
        return first == second || (rawDevice &&
            (legacyRawButtonAlias(first) == second || legacyRawButtonAlias(second) == first));
    };
    if (binding->kind == PhysicalControlKind::Button)
        for (const auto modifier : modifierButtons)
            if (modifier && sameButton(binding->button, *modifier)) return false;
    const auto required = modifiersFor(action);
    const auto held = heldModifiers(live);
    if (required) return required == held;
    if (!held) return true;
    for (const auto& [shiftedAction, modifiers] : bindingModifiers) {
        const auto shifted = bindingFor(shiftedAction);
        if (modifiers && shifted && (*shifted == *binding ||
            (shifted->kind == PhysicalControlKind::Button && binding->kind == PhysicalControlKind::Button &&
                sameButton(shifted->button, binding->button)))) return false;
    }
    return true;
}

void MappingProfile::setBinding(adapters::ActionId action, PhysicalControl control, std::uint8_t modifiers) {
    bindings[action] = control;
    if (modifiers) bindingModifiers[action] = modifiers;
    else bindingModifiers.erase(action);
}

void MappingProfile::clearBinding(adapters::ActionId action) {
    bindings.erase(action);
    bindingModifiers.erase(action);
}

bool MappingProfile::hasAnalogDpadBindings() const noexcept { return hasAnalogStickBindings(false); }

bool MappingProfile::hasAnalogStickBindings(bool rightStick) const noexcept {
    using A = adapters::ActionId;
    const auto up = bindingFor(rightStick ? A::RightAnalogUp : A::AnalogUp), down = bindingFor(rightStick ? A::RightAnalogDown : A::AnalogDown);
    const auto left = bindingFor(rightStick ? A::RightAnalogLeft : A::AnalogLeft), right = bindingFor(rightStick ? A::RightAnalogRight : A::AnalogRight);
    if (!up || !down || !left || !right) return false;
    for (const auto& direction : {*up, *down, *left, *right})
        if (direction.kind != PhysicalControlKind::AxisPositive &&
            direction.kind != PhysicalControlKind::AxisNegative) return false;
    const bool sameStick = (up->axis == PhysicalAxis::LeftY && left->axis == PhysicalAxis::LeftX) ||
        (up->axis == PhysicalAxis::RightY && left->axis == PhysicalAxis::RightX);
    return sameStick && up->axis == down->axis && left->axis == right->axis &&
        up->kind != down->kind && left->kind != right->kind;
}

std::optional<adapters::ActionId> MappingProfile::findConflict(
    const PhysicalControl& control,
    std::optional<adapters::ActionId> ignoringAction,
    std::uint8_t modifiers
) const {
    for (const auto& [action, bound] : bindings) {
        if (ignoringAction.has_value() && action == *ignoringAction) {
            continue;
        }
        if (bound == control && modifiersFor(action) == modifiers) {
            return action;
        }
    }
    return std::nullopt;
}

MappingProfile MappingProfile::createDefaultForConsole(
    adapters::ConsoleId console,
    const std::string& controllerTypeKey
) {
    MappingProfile profile;
    profile.console = console;
    profile.controllerTypeKey = controllerTypeKey.empty() ? "generic_gamepad" : controllerTypeKey;
    profile.turboSpeed = TurboSpeed::Medium;
    profile.pauseButton = PhysicalButton::Guide;
    profile.allowStartSelectPauseChord = true;

    // Default ergonomic NES mapping: D-Pad + West(B)/South(A) + North(Turbo B)/East(Turbo A).
    profile.bindings[adapters::ActionId::DPadUp] = PhysicalControl::fromButton(PhysicalButton::DPadUp);
    profile.bindings[adapters::ActionId::DPadDown] = PhysicalControl::fromButton(PhysicalButton::DPadDown);
    profile.bindings[adapters::ActionId::DPadLeft] = PhysicalControl::fromButton(PhysicalButton::DPadLeft);
    profile.bindings[adapters::ActionId::DPadRight] = PhysicalControl::fromButton(PhysicalButton::DPadRight);
    profile.bindings[adapters::ActionId::B] = PhysicalControl::fromButton(PhysicalButton::West);
    profile.bindings[adapters::ActionId::A] = PhysicalControl::fromButton(PhysicalButton::South);
    profile.bindings[adapters::ActionId::Select] = PhysicalControl::fromButton(PhysicalButton::Back);
    profile.bindings[adapters::ActionId::Start] = PhysicalControl::fromButton(PhysicalButton::Start);
    profile.bindings[adapters::ActionId::TurboB] = PhysicalControl::fromButton(PhysicalButton::North);
    profile.bindings[adapters::ActionId::TurboA] = PhysicalControl::fromButton(PhysicalButton::East);

    using A = adapters::ActionId;
    if (console != adapters::ConsoleId::Nes) {
        profile.bindings.erase(A::TurboB); profile.bindings.erase(A::TurboA);
        const auto button = [&](A action, PhysicalButton physical) { profile.bindings[action] = PhysicalControl::fromButton(physical); };
        button(A::B, PhysicalButton::South); button(A::A, PhysicalButton::East);
        button(A::Y, PhysicalButton::West); button(A::X, PhysicalButton::North);
        button(A::L, PhysicalButton::LeftShoulder); button(A::R, PhysicalButton::RightShoulder);
        button(A::L3, PhysicalButton::LeftStick); button(A::R3, PhysicalButton::RightStick);
        profile.bindings[A::L2] = PhysicalControl::fromAxis(PhysicalAxis::LeftTrigger, true);
        profile.bindings[A::R2] = PhysicalControl::fromAxis(PhysicalAxis::RightTrigger, true);
        if (console == adapters::ConsoleId::Genesis) {
            button(A::A, PhysicalButton::West); button(A::B, PhysicalButton::South);
            button(A::R, PhysicalButton::East); button(A::X, PhysicalButton::LeftShoulder);
            button(A::Y, PhysicalButton::North); button(A::Z, PhysicalButton::RightShoulder);
        }
        if (console == adapters::ConsoleId::PlayStation || console == adapters::ConsoleId::N64) {
            const A directions[] = {A::AnalogUp,A::AnalogDown,A::AnalogLeft,A::AnalogRight,
                A::RightAnalogUp,A::RightAnalogDown,A::RightAnalogLeft,A::RightAnalogRight};
            for (unsigned i = 0; i < (console == adapters::ConsoleId::PlayStation ? 8u : 4u); ++i) {
                const auto axis = i < 4 ? (i < 2 ? PhysicalAxis::LeftY : PhysicalAxis::LeftX)
                    : (i < 6 ? PhysicalAxis::RightY : PhysicalAxis::RightX);
                profile.bindings[directions[i]] = PhysicalControl::fromAxis(axis, i % 2 == 1);
            }
        }
        if (console == adapters::ConsoleId::N64) {
            button(A::A, PhysicalButton::South); button(A::B, PhysicalButton::West);
            profile.bindings[A::Z] = PhysicalControl::fromAxis(PhysicalAxis::LeftTrigger, true);
            profile.bindings[A::CameraUp] = PhysicalControl::fromAxis(PhysicalAxis::RightY, false);
            profile.bindings[A::CameraDown] = PhysicalControl::fromAxis(PhysicalAxis::RightY, true);
            profile.bindings[A::CameraLeft] = PhysicalControl::fromAxis(PhysicalAxis::RightX, false);
            profile.bindings[A::CameraRight] = PhysicalControl::fromAxis(PhysicalAxis::RightX, true);
        }
    }
    if (isKeyboardType(profile.controllerTypeKey)) {
        // Physical USB scancodes: both layouts work regardless of OS text layout.
        const bool right = profile.controllerTypeKey == "keyboard_right";
        profile.bindings.clear();
        const auto key = [&](A action, unsigned leftScan, unsigned rightScan) {
            profile.bindings[action] = PhysicalControl::fromScancode(static_cast<std::uint16_t>(right ? rightScan : leftScan));
        };
        key(A::DPadUp,26,82); key(A::DPadDown,22,81); key(A::DPadLeft,4,80); key(A::DPadRight,7,79);
        key(A::A,10,19); key(A::B,9,18); key(A::Select,30,42); key(A::Start,31,40);
        if (console == adapters::ConsoleId::Nes) { key(A::TurboA,23,48); key(A::TurboB,21,47); }
        if (console == adapters::ConsoleId::Snes || console == adapters::ConsoleId::PlayStation || console == adapters::ConsoleId::Genesis) {
            key(A::X,23,48); key(A::Y,21,47);
        }
        if (console != adapters::ConsoleId::Nes && console != adapters::ConsoleId::GameBoy && console != adapters::ConsoleId::GameBoyColor) {
            key(A::L,20,28); key(A::R,8,24);
        }
        if (console == adapters::ConsoleId::Genesis) key(A::Z,6,229);
        if (console == adapters::ConsoleId::PlayStation) { key(A::L2,29,229); key(A::R2,6,228); }
        if (console == adapters::ConsoleId::N64 || console == adapters::ConsoleId::PlayStation) {
            key(A::AnalogUp,26,82); key(A::AnalogDown,22,81); key(A::AnalogLeft,4,80); key(A::AnalogRight,7,79);
        }
        if (console == adapters::ConsoleId::N64) {
            key(A::Z,225,229); key(A::CameraUp,23,11); key(A::CameraDown,5,17);
            key(A::CameraLeft,21,16); key(A::CameraRight,25,56);
        }
        profile.menuShortcut = {PhysicalControl::fromScancode(41).button};
        profile.pauseButton = profile.menuShortcut.front();
        profile.allowStartSelectPauseChord = false;
    }
    return profile;
}

void ProfileStoreMemory::upsert(MappingProfile profile) {
    for (auto& existing : profiles_) {
        if (existing.console == profile.console &&
            existing.controllerTypeKey == profile.controllerTypeKey &&
            existing.individualDeviceKey == profile.individualDeviceKey &&
            existing.gameId == profile.gameId) {
            existing = std::move(profile);
            return;
        }
    }
    profiles_.push_back(std::move(profile));
}

bool ProfileStoreMemory::remove(
    adapters::ConsoleId console,
    const std::string& controllerTypeKey,
    const std::string& individualDeviceKey,
    const std::string& gameId
) {
    const auto prevSize = profiles_.size();
    profiles_.erase(
        std::remove_if(profiles_.begin(), profiles_.end(), [&](const MappingProfile& p) {
            return p.console == console &&
                p.controllerTypeKey == controllerTypeKey &&
                p.individualDeviceKey == individualDeviceKey &&
                p.gameId == gameId;
        }),
        profiles_.end()
    );
    return profiles_.size() != prevSize;
}

MappingProfile ProfileStoreMemory::resolve(
    adapters::ConsoleId console, const DeviceIdentity& device, const std::string& gameId
) const {
    if (const auto* configured = findConfigured(console, device, gameId)) return *configured;
    return MappingProfile::createDefaultForConsole(console, device.controllerTypeKey);
}

const MappingProfile* ProfileStoreMemory::findConfigured(
    adapters::ConsoleId console, const DeviceIdentity& device, const std::string& gameId
) const noexcept {
    if (!device.individualDeviceKey.empty() && !gameId.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, device.individualDeviceKey, gameId)) {
            return match;
        }
    }
    if (!device.individualDeviceKey.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, device.individualDeviceKey, "")) {
            return match;
        }
    }
    if (!gameId.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, "", gameId)) {
            return match;
        }
    }
    if (const auto* match = findExact(console, device.controllerTypeKey, "", "")) {
        return match;
    }
    return nullptr;
}

void ProfileStoreMemory::replaceAll(std::vector<MappingProfile> profiles) {
    profiles_ = std::move(profiles);
}

const MappingProfile* ProfileStoreMemory::findExact(
    adapters::ConsoleId console,
    const std::string& controllerTypeKey,
    const std::string& individualDeviceKey,
    const std::string& gameId
) const noexcept {
    for (const auto& p : profiles_) {
        if (p.console == console &&
            p.controllerTypeKey == controllerTypeKey &&
            p.individualDeviceKey == individualDeviceKey &&
            p.gameId == gameId) {
            return &p;
        }
    }
    return nullptr;
}

} // namespace retroblast::input
