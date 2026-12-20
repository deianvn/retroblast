#pragma once

#include "retroblast/input/InputTypes.hpp"

#include <optional>
#include <unordered_map>
#include <vector>

namespace retroblast::input {

// Tracks connected runtime controller instances so identical gamepads remain
// distinct regardless of pairing or connection order.
class DeviceRegistry {
public:
    DeviceIdentity registerDevice(DeviceIdentity identity);
    void unregisterDevice(DeviceRuntimeId runtimeId);

    bool isConnected(DeviceRuntimeId runtimeId) const noexcept;
    std::optional<DeviceIdentity> findIdentity(DeviceRuntimeId runtimeId) const;
    std::vector<DeviceIdentity> connectedDevices() const;
    std::vector<DeviceIdentity> connectedGamepads() const;

    void setButtonState(DeviceRuntimeId runtimeId, PhysicalButton button, bool pressed);
    void setAxisState(DeviceRuntimeId runtimeId, PhysicalAxis axis, float normalizedValue);
    DeviceLiveState stateOf(DeviceRuntimeId runtimeId) const;

    void clearAllStates();

private:
    struct Entry {
        DeviceIdentity identity;
        DeviceLiveState state;
        int duplicateNumber { 0 };
    };

    std::unordered_map<DeviceRuntimeId, Entry> devices_;
    std::vector<DeviceRuntimeId> insertionOrder_;
};

} // namespace retroblast::input
