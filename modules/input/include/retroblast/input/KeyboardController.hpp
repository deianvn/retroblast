#pragma once

#include "retroblast/input/InputTypes.hpp"

namespace retroblast::input {

inline constexpr DeviceRuntimeId kKeyboardControllers[] {-1001, -1002};

inline DeviceIdentity keyboardController(unsigned side) {
    DeviceIdentity device;
    device.runtimeId = kKeyboardControllers[side == 1 ? 1 : 0];
    device.kind = ControllerKind::Keyboard;
    device.controllerTypeKey = side == 1 ? "keyboard_right" : "keyboard_left";
    device.individualDeviceKey = device.controllerTypeKey;
    device.baseName = side == 1 ? "Keyboard 2 (Right)" : "Keyboard 1 (Left)";
    device.displayName = device.baseName;
    return device;
}

inline bool isKeyboardType(const std::string& type) {
    return type == "keyboard_left" || type == "keyboard_right";
}

} // namespace retroblast::input
