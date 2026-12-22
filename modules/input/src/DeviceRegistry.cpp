#include "retroblast/input/DeviceRegistry.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace retroblast::input {
namespace {

constexpr std::array<std::pair<PhysicalButton, const char*>, 17> kButtonKeys { {
    { PhysicalButton::South, "btn_south" },
    { PhysicalButton::East, "btn_east" },
    { PhysicalButton::West, "btn_west" },
    { PhysicalButton::North, "btn_north" },
    { PhysicalButton::Back, "btn_back" },
    { PhysicalButton::Guide, "btn_guide" },
    { PhysicalButton::Start, "btn_start" },
    { PhysicalButton::LeftStick, "btn_lstick" },
    { PhysicalButton::RightStick, "btn_rstick" },
    { PhysicalButton::LeftShoulder, "btn_l1" },
    { PhysicalButton::RightShoulder, "btn_r1" },
    { PhysicalButton::DPadUp, "btn_dpad_up" },
    { PhysicalButton::DPadDown, "btn_dpad_down" },
    { PhysicalButton::DPadLeft, "btn_dpad_left" },
    { PhysicalButton::DPadRight, "btn_dpad_right" },
    { PhysicalButton::Misc1, "btn_misc1" },
    { PhysicalButton::Touchpad, "btn_touchpad" },
} };

constexpr std::array<std::pair<PhysicalAxis, const char*>, static_cast<std::size_t>(PhysicalAxis::Count)> kAxisKeys { {
    { PhysicalAxis::LeftX, "axis_lx" },
    { PhysicalAxis::LeftY, "axis_ly" },
    { PhysicalAxis::RightX, "axis_rx" },
    { PhysicalAxis::RightY, "axis_ry" },
    { PhysicalAxis::LeftTrigger, "axis_lt" },
    { PhysicalAxis::RightTrigger, "axis_rt" },
} };

bool isPlayStationController(const std::string& typeKey) {
    return typeKey.find("ps") != std::string::npos ||
        typeKey.find("dualshock") != std::string::npos ||
        typeKey.find("dualsense") != std::string::npos;
}

} // namespace

std::string PhysicalControl::toKey() const {
    if (const auto key = scancode()) return "key_scan_" + std::to_string(*key);
    if (kind == PhysicalControlKind::Button) {
        if (button >= PhysicalButton::RawFirst && button <= PhysicalButton::RawLast) {
            return "raw_btn_" + std::to_string(static_cast<unsigned>(button) - static_cast<unsigned>(PhysicalButton::RawFirst));
        }
        for (const auto& [btn, key] : kButtonKeys) {
            if (btn == button) {
                return key;
            }
        }
        return "btn_unknown";
    }
    for (const auto& [ax, key] : kAxisKeys) {
        if (ax == axis) {
            return std::string(key) + (kind == PhysicalControlKind::AxisPositive ? "+" : "-");
        }
    }
    return "axis_unknown";
}

std::optional<PhysicalControl> PhysicalControl::fromKey(const std::string& key) {
    if (key.starts_with("key_scan_")) {
        const auto digits = key.substr(9);
        if (digits.empty() || digits.size() > 3 || !std::all_of(digits.begin(), digits.end(),
                [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        const auto scan = std::stoul(digits);
        return scan > 0 && scan < 512 ? std::optional {fromScancode(static_cast<std::uint16_t>(scan))} : std::nullopt;
    }
    if (key.starts_with("raw_btn_")) {
        const auto digits = key.substr(8);
        if (digits.empty() || digits.size() > 3 || !std::all_of(digits.begin(), digits.end(),
                [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        const auto index = std::stoul(digits);
        return index <= 255 ? std::optional {fromRawButton(static_cast<std::uint8_t>(index))} : std::nullopt;
    }
    for (const auto& [btn, name] : kButtonKeys) {
        if (key == name) {
            return PhysicalControl::fromButton(btn);
        }
    }
    if (key.size() >= 2 && (key.back() == '+' || key.back() == '-')) {
        const bool positive = (key.back() == '+');
        const std::string base = key.substr(0, key.size() - 1);
        for (const auto& [ax, name] : kAxisKeys) {
            if (base == name) {
                return PhysicalControl::fromAxis(ax, positive);
            }
        }
    }
    return std::nullopt;
}

std::string PhysicalControl::displayLabel(const std::string& controllerTypeKey) const {
    if (const auto scan = scancode()) {
        if (*scan >= 4 && *scan <= 29) return std::string(1, static_cast<char>('A' + *scan - 4));
        if (*scan >= 30 && *scan <= 38) return std::to_string(*scan - 29);
        if (*scan == 39) return "0";
        if (*scan >= 58 && *scan <= 69) return "F" + std::to_string(*scan - 57);
        if (*scan >= 89 && *scan <= 97) return "Numpad " + std::to_string(*scan - 88);
        if (*scan >= 104 && *scan <= 115) return "F" + std::to_string(*scan - 91);
        switch (*scan) {
        case 40: return "Enter"; case 41: return "Escape"; case 42: return "Backspace";
        case 43: return "Tab"; case 44: return "Space"; case 45: return "-"; case 46: return "=";
        case 47: return "["; case 48: return "]"; case 49: return "\\"; case 51: return ";";
        case 52: return "'"; case 53: return "`"; case 54: return ","; case 55: return ".";
        case 56: return "/"; case 57: return "Caps Lock"; case 73: return "Insert";
        case 74: return "Home"; case 75: return "Page Up"; case 76: return "Delete";
        case 77: return "End"; case 78: return "Page Down"; case 79: return "Right";
        case 80: return "Left"; case 81: return "Down"; case 82: return "Up";
        case 83: return "Num Lock"; case 84: return "Numpad /"; case 85: return "Numpad *";
        case 86: return "Numpad -"; case 87: return "Numpad +"; case 88: return "Numpad Enter";
        case 98: return "Numpad 0"; case 99: return "Numpad ."; case 101: return "Application";
        case 224: return "Left Ctrl"; case 225: return "Left Shift"; case 226: return "Left Alt";
        case 227: return "Left Meta"; case 228: return "Right Ctrl"; case 229: return "Right Shift";
        case 230: return "Right Alt"; case 231: return "Right Meta";
        default: return "Key " + std::to_string(*scan);
        }
    }
    const bool ps = isPlayStationController(controllerTypeKey);
    if (kind == PhysicalControlKind::Button) {
        if (button >= PhysicalButton::RawFirst && button <= PhysicalButton::RawLast) {
            return "Button " + std::to_string(static_cast<unsigned>(button) - static_cast<unsigned>(PhysicalButton::RawFirst) + 1);
        }
        switch (button) {
        case PhysicalButton::South: return ps ? "Cross" : "A";
        case PhysicalButton::East: return ps ? "Circle" : "B";
        case PhysicalButton::West: return ps ? "Square" : "X";
        case PhysicalButton::North: return ps ? "Triangle" : "Y";
        case PhysicalButton::Back: return ps ? "Share" : "View";
        case PhysicalButton::Guide: return ps ? "PS" : "Guide";
        case PhysicalButton::Start: return ps ? "Options" : "Menu";
        case PhysicalButton::LeftStick: return "L3";
        case PhysicalButton::RightStick: return "R3";
        case PhysicalButton::LeftShoulder: return ps ? "L1" : "LB";
        case PhysicalButton::RightShoulder: return ps ? "R1" : "RB";
        case PhysicalButton::DPadUp: return "D-Pad Up";
        case PhysicalButton::DPadDown: return "D-Pad Down";
        case PhysicalButton::DPadLeft: return "D-Pad Left";
        case PhysicalButton::DPadRight: return "D-Pad Right";
        case PhysicalButton::Misc1: return controllerTypeKey == "switch_pro" ? "Capture" : "Misc";
        case PhysicalButton::Touchpad: return "Touchpad";
        default: break;
        }
        return "Unknown";
    }
    const char* sign = (kind == PhysicalControlKind::AxisPositive) ? "+" : "-";
    switch (axis) {
    case PhysicalAxis::LeftX: return kind == PhysicalControlKind::AxisPositive ? "Left Stick Right" : "Left Stick Left";
    case PhysicalAxis::LeftY: return kind == PhysicalControlKind::AxisPositive ? "Left Stick Down" : "Left Stick Up";
    case PhysicalAxis::RightX: return kind == PhysicalControlKind::AxisPositive ? "Right Stick Right" : "Right Stick Left";
    case PhysicalAxis::RightY: return kind == PhysicalControlKind::AxisPositive ? "Right Stick Down" : "Right Stick Up";
    case PhysicalAxis::LeftTrigger: return ps ? "L2" : "LT";
    case PhysicalAxis::RightTrigger: return ps ? "R2" : "RT";
    case PhysicalAxis::Count: break;
    }
    return std::string("Axis ") + sign;
}

float AnalogCalibration::applyStick(float rawValue) const noexcept {
    const float clamped = std::clamp(rawValue, -1.0f, 1.0f);
    const float dz = std::clamp(stickDeadZone, 0.0f, 0.9f);
    const float absVal = std::fabs(clamped);
    if (absVal <= dz) {
        return 0.0f;
    }
    const float normalized = (absVal - dz) / (1.0f - dz);
    const float scaled = std::clamp(normalized * std::max(stickSensitivity, 0.1f), 0.0f, 1.0f);
    return clamped < 0.0f ? -scaled : scaled;
}

bool AnalogCalibration::isTriggerPressed(float rawValue) const noexcept {
    return rawValue >= std::clamp(triggerThreshold, 0.05f, 0.98f);
}

unsigned turboHalfPeriodFrames(TurboSpeed speed) noexcept {
    switch (speed) {
    case TurboSpeed::Slow: return 5;
    case TurboSpeed::Medium: return 3;
    case TurboSpeed::Fast: return 2;
    case TurboSpeed::VeryFast: return 1;
    }
    return 3;
}

const char* turboSpeedLabel(TurboSpeed speed) noexcept {
    switch (speed) {
    case TurboSpeed::Slow: return "SLOW (6 HZ)";
    case TurboSpeed::Medium: return "MEDIUM (10 HZ)";
    case TurboSpeed::Fast: return "FAST (15 HZ)";
    case TurboSpeed::VeryFast: return "VERY FAST (30 HZ)";
    }
    return "MEDIUM (10 HZ)";
}

bool DeviceLiveState::isControlActive(
    const PhysicalControl& control,
    const AnalogCalibration& calibration
) const noexcept {
    if (!connected) {
        return false;
    }
    if (control.kind == PhysicalControlKind::Button) {
        const auto idx = static_cast<std::size_t>(control.button);
        return idx < buttons.size() && buttons[idx];
    }
    const auto idx = static_cast<std::size_t>(control.axis);
    if (idx >= axes.size()) {
        return false;
    }
    const float raw = axes[idx];
    if (control.axis == PhysicalAxis::LeftTrigger || control.axis == PhysicalAxis::RightTrigger) {
        return control.kind == PhysicalControlKind::AxisPositive && calibration.isTriggerPressed(raw);
    }
    const float calibrated = calibration.applyStick(raw);
    if (control.kind == PhysicalControlKind::AxisPositive) {
        return calibrated >= 0.35f;
    }
    return calibrated <= -0.35f;
}

DeviceIdentity DeviceRegistry::registerDevice(DeviceIdentity identity) {
    if (identity.baseName.empty()) {
        identity.baseName = identity.kind == ControllerKind::TvRemote ? "TV Remote" : "Controller";
    }
    if (identity.controllerTypeKey.empty()) {
        identity.controllerTypeKey = identity.kind == ControllerKind::TvRemote ? "tv_remote" : "generic_gamepad";
    }
    if (identity.individualDeviceKey.empty()) {
        if (!identity.serial.empty()) {
            identity.individualDeviceKey = identity.controllerTypeKey + ":" + identity.serial;
        } else {
            identity.individualDeviceKey = identity.controllerTypeKey + ":runtime-" +
                std::to_string(identity.runtimeId);
        }
    }

    auto existing = devices_.find(identity.runtimeId);
    if (existing != devices_.end()) {
        existing->second.state.connected = true;
        return existing->second.identity;
    }

    // Assign the smallest unused duplicate number among devices sharing baseName.
    std::vector<int> usedNumbers;
    for (const auto& [id, entry] : devices_) {
        if (entry.identity.baseName == identity.baseName) {
            usedNumbers.push_back(entry.duplicateNumber);
        }
    }
    int nextNum = 1;
    while (std::find(usedNumbers.begin(), usedNumbers.end(), nextNum) != usedNumbers.end()) {
        ++nextNum;
    }

    Entry newEntry;
    newEntry.identity = identity;
    newEntry.state.connected = true;
    newEntry.duplicateNumber = nextNum;

    devices_[identity.runtimeId] = newEntry;
    insertionOrder_.push_back(identity.runtimeId);

    // Refresh display names for all devices sharing this baseName so identical pads show #1, #2...
    std::size_t sameBaseCount = 0;
    for (const auto& [id, entry] : devices_) {
        if (entry.identity.baseName == identity.baseName) {
            ++sameBaseCount;
        }
    }
    for (auto& [id, entry] : devices_) {
        if (entry.identity.baseName == identity.baseName) {
            if (sameBaseCount > 1) {
                entry.identity.displayName = entry.identity.baseName + " #" + std::to_string(entry.duplicateNumber);
            } else {
                entry.identity.displayName = entry.identity.baseName;
            }
        }
    }

    return devices_[identity.runtimeId].identity;
}

void DeviceRegistry::unregisterDevice(DeviceRuntimeId runtimeId) {
    auto it = devices_.find(runtimeId);
    if (it == devices_.end()) {
        return;
    }
    const std::string removedBaseName = it->second.identity.baseName;
    devices_.erase(it);
    insertionOrder_.erase(
        std::remove(insertionOrder_.begin(), insertionOrder_.end(), runtimeId),
        insertionOrder_.end()
    );

    std::size_t remaining = 0;
    for (const auto& [id, entry] : devices_) {
        if (entry.identity.baseName == removedBaseName) {
            ++remaining;
        }
    }
    if (remaining == 1) {
        for (auto& [id, entry] : devices_) {
            if (entry.identity.baseName == removedBaseName) {
                entry.identity.displayName = entry.identity.baseName;
            }
        }
    }
}

bool DeviceRegistry::isConnected(DeviceRuntimeId runtimeId) const noexcept {
    const auto it = devices_.find(runtimeId);
    return it != devices_.end() && it->second.state.connected;
}

std::optional<DeviceIdentity> DeviceRegistry::findIdentity(DeviceRuntimeId runtimeId) const {
    const auto it = devices_.find(runtimeId);
    if (it == devices_.end()) {
        return std::nullopt;
    }
    return it->second.identity;
}

std::vector<DeviceIdentity> DeviceRegistry::connectedDevices() const {
    std::vector<DeviceIdentity> result;
    result.reserve(insertionOrder_.size());
    for (DeviceRuntimeId id : insertionOrder_) {
        const auto it = devices_.find(id);
        if (it != devices_.end() && it->second.state.connected) {
            result.push_back(it->second.identity);
        }
    }
    return result;
}

std::vector<DeviceIdentity> DeviceRegistry::connectedGamepads() const {
    std::vector<DeviceIdentity> result;
    for (const auto& dev : connectedDevices()) {
        if (dev.kind == ControllerKind::Gamepad) {
            result.push_back(dev);
        }
    }
    return result;
}

void DeviceRegistry::setButtonState(DeviceRuntimeId runtimeId, PhysicalButton button, bool pressed) {
    auto it = devices_.find(runtimeId);
    if (it == devices_.end()) {
        return;
    }
    const auto idx = static_cast<std::size_t>(button);
    if (idx < it->second.state.buttons.size()) {
        it->second.state.buttons[idx] = pressed;
    }
}

void DeviceRegistry::setAxisState(DeviceRuntimeId runtimeId, PhysicalAxis axis, float normalizedValue) {
    auto it = devices_.find(runtimeId);
    if (it == devices_.end()) {
        return;
    }
    const auto idx = static_cast<std::size_t>(axis);
    if (idx < it->second.state.axes.size()) {
        it->second.state.axes[idx] = std::clamp(normalizedValue, -1.0f, 1.0f);
    }
}

DeviceLiveState DeviceRegistry::stateOf(DeviceRuntimeId runtimeId) const {
    const auto it = devices_.find(runtimeId);
    if (it == devices_.end()) {
        return {};
    }
    return it->second.state;
}

void DeviceRegistry::clearAllStates() {
    for (auto& [id, entry] : devices_) {
        entry.state.buttons.fill(false);
        entry.state.axes.fill(0.0f);
    }
}

} // namespace retroblast::input
