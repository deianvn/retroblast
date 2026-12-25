#pragma once

#include "retroblast/adapters/Types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace retroblast::input {

using DeviceRuntimeId = std::int64_t;

enum class ControllerKind : std::uint8_t {
    Gamepad = 0,
    TvRemote,
    Keyboard,
};

struct DeviceIdentity {
    DeviceRuntimeId runtimeId { 0 };
    std::string controllerTypeKey;   // e.g. "dualshock4", "xbox", "generic_gamepad"
    std::string individualDeviceKey; // stable hardware/path identity when available, else unique runtime key
    std::string baseName;            // e.g. "DualShock 4"
    std::string displayName;         // e.g. "DualShock 4 #1", "DualShock 4 #2"
    std::uint16_t vendorId { 0 };
    std::uint16_t productId { 0 };
    std::string serial;
    ControllerKind kind { ControllerKind::Gamepad };
};

enum class PhysicalButton : std::uint16_t {
    South = 0, // Cross / A
    East,      // Circle / B
    West,      // Square / X
    North,     // Triangle / Y
    Back,      // Share / View / Select
    Guide,     // PS / Xbox / Home
    Start,     // Options / Menu / Start
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
    Misc1,
    // Distinct HID buttons for unmapped joysticks and incomplete gamepad mappings.
    RawFirst,
    RawLast = RawFirst + 255,
    Touchpad, // PS4/PS5 physical touchpad click; independent of finger touch events.
    KeyFirst,
    KeyLast = KeyFirst + 511, // Physical scan codes, independent of keyboard layout.
    Count,
};

enum class PhysicalAxis : std::uint8_t {
    LeftX = 0,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count,
};

inline std::optional<PhysicalButton> legacyRawButtonAlias(PhysicalButton button) noexcept {
    using B = PhysicalButton;
    constexpr std::array aliases {B::West, B::South, B::East, B::North, B::LeftShoulder,
        B::RightShoulder, B::Back, B::Start, B::Back, B::Start, B::LeftStick, B::RightStick};
    if (button < B::RawFirst || button > B::RawLast) return std::nullopt;
    const auto index = static_cast<std::size_t>(button) - static_cast<std::size_t>(B::RawFirst);
    return index < aliases.size() ? std::optional{aliases[index]} : std::nullopt;
}

enum class PhysicalControlKind : std::uint8_t {
    Button = 0,
    AxisPositive,
    AxisNegative,
};

struct PhysicalControl {
    PhysicalControlKind kind { PhysicalControlKind::Button };
    PhysicalButton button { PhysicalButton::South };
    PhysicalAxis axis { PhysicalAxis::LeftX };

    static PhysicalControl fromButton(PhysicalButton btn) noexcept {
        PhysicalControl c;
        c.kind = PhysicalControlKind::Button;
        c.button = btn;
        return c;
    }

    static PhysicalControl fromRawButton(std::uint8_t index) noexcept {
        return fromButton(static_cast<PhysicalButton>(static_cast<unsigned>(PhysicalButton::RawFirst) + index));
    }

    static PhysicalControl fromAxis(PhysicalAxis ax, bool positive) noexcept {
        PhysicalControl c;
        c.kind = positive ? PhysicalControlKind::AxisPositive : PhysicalControlKind::AxisNegative;
        c.axis = ax;
        return c;
    }

    static PhysicalControl fromScancode(std::uint16_t scancode) noexcept {
        return fromButton(static_cast<PhysicalButton>(static_cast<unsigned>(PhysicalButton::KeyFirst) + scancode));
    }

    std::optional<std::uint16_t> scancode() const noexcept {
        if (kind != PhysicalControlKind::Button || button < PhysicalButton::KeyFirst || button > PhysicalButton::KeyLast)
            return std::nullopt;
        return static_cast<std::uint16_t>(static_cast<unsigned>(button) - static_cast<unsigned>(PhysicalButton::KeyFirst));
    }

    bool operator==(const PhysicalControl& other) const noexcept {
        if (kind != other.kind) {
            return false;
        }
        if (kind == PhysicalControlKind::Button) {
            return button == other.button;
        }
        return axis == other.axis;
    }

    bool operator!=(const PhysicalControl& other) const noexcept {
        return !(*this == other);
    }

    std::string toKey() const;
    static std::optional<PhysicalControl> fromKey(const std::string& key);
    std::string displayLabel(const std::string& controllerTypeKey = "") const;
};

struct AnalogCalibration {
    float stickDeadZone { 0.22f };
    float stickSensitivity { 1.0f };
    float triggerThreshold { 0.45f };

    float applyStick(float rawValue) const noexcept;
    bool isTriggerPressed(float rawValue) const noexcept;
};

enum class TurboSpeed : std::uint8_t {
    Slow = 0,     // 6 Hz at 60 fps (5 frames on, 5 off)
    Medium = 1,   // 10 Hz at 60 fps (3 frames on, 3 off)
    Fast = 2,     // 15 Hz at 60 fps (2 frames on, 2 off)
    VeryFast = 3, // 30 Hz at 60 fps (1 frame on, 1 off)
};

unsigned turboHalfPeriodFrames(TurboSpeed speed) noexcept;
const char* turboSpeedLabel(TurboSpeed speed) noexcept;

struct DeviceLiveState {
    bool connected { false };
    std::array<bool, static_cast<std::size_t>(PhysicalButton::Count)> buttons {};
    std::array<float, static_cast<std::size_t>(PhysicalAxis::Count)> axes {};

    bool isControlActive(const PhysicalControl& control, const AnalogCalibration& calibration) const noexcept;
};

} // namespace retroblast::input
