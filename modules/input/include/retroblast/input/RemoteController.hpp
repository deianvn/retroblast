#pragma once

#include "retroblast/input/InputTypes.hpp"

namespace retroblast::input {

inline constexpr DeviceRuntimeId kTvRemoteController = -1003;

enum class RemoteKey : std::uint8_t {
    Back = 4, Up = 19, Down = 20, Left = 21, Right = 22, Select = 23,
    Space = 62, Enter = 66, Menu = 82, Escape = 111, NumpadEnter = 160
};

inline PhysicalControl remoteKeyControl(RemoteKey key) {
    return PhysicalControl::fromRawButton(static_cast<std::uint8_t>(key));
}

inline DeviceIdentity tvRemoteController() {
    DeviceIdentity device;
    device.runtimeId = kTvRemoteController;
    device.kind = ControllerKind::TvRemote;
    device.controllerTypeKey = "android_tv_remote";
    device.individualDeviceKey = "android_tv_remote_keys";
    device.baseName = device.displayName = "TV Remote";
    return device;
}

} // namespace retroblast::input
