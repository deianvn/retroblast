#include "retroblast/input/PortAssigner.hpp"

#include <algorithm>

namespace retroblast::input {

void PortAssigner::configure(
    std::uint8_t maxPorts,
    bool allowTvRemoteGameplay,
    const std::vector<DeviceIdentity>& connectedDevices
) {
    maxPorts_ = std::clamp<std::uint8_t>(maxPorts, 1, 4);
    allowTvRemoteGameplay_ = allowTvRemoteGameplay;
    connectedDevices_ = connectedDevices;
    ports_.clear();
    ports_.reserve(maxPorts_);
    for (int i = 0; i < maxPorts_; ++i) {
        PortSlotState slot;
        slot.portIndex = i;
        ports_.push_back(std::move(slot));
    }
}

void PortAssigner::prepopulatePreferences(const std::vector<SavedPortPreference>&) {
    // Every launch starts with explicit choices. Legacy saved assignments must
    // never select a keyboard or guess between multiple connected gamepads.
    for (auto& port : ports_) {
        port.assignedDeviceId.reset();
        port.awaitingReconnect = false;
        port.expectedIndividualKey.clear();
        port.expectedControllerTypeKey.clear();
        port.expectedDisplayName.clear();
    }
    const DeviceIdentity* onlyGamepad = nullptr;
    for (const auto& device : connectedDevices_) {
        if (device.kind != ControllerKind::Gamepad) continue;
        if (onlyGamepad) return;
        onlyGamepad = &device;
    }
    if (onlyGamepad && !ports_.empty()) ports_[0].assignedDeviceId = onlyGamepad->runtimeId;
}

std::vector<SavedPortPreference> PortAssigner::exportPreferences() const {
    std::vector<SavedPortPreference> prefs;
    for (const auto& port : ports_) {
        if (!port.assignedDeviceId.has_value()) {
            continue;
        }
        const auto* dev = findDevice(*port.assignedDeviceId);
        if (!dev) {
            continue;
        }
        prefs.push_back({ port.portIndex, dev->individualDeviceKey, dev->controllerTypeKey });
    }
    return prefs;
}

AssignmentResult PortAssigner::moveDirection(DeviceRuntimeId deviceId, int targetPort, int oppositePort) {
    if (!findDevice(deviceId)) return AssignmentResult::DeviceNotFound;
    // Moving inward returns to the centre. Any outward direction chooses its
    // player directly; repeated presses toward that player leave it in place.
    if (portForDevice(deviceId) == oppositePort) return assignToPort(deviceId, std::nullopt);
    if (targetPort >= maxPorts_) return AssignmentResult::InvalidPort;
    return assignToPort(deviceId, targetPort);
}

AssignmentResult PortAssigner::moveLeft(DeviceRuntimeId deviceId) { return moveDirection(deviceId, 0, 1); }
AssignmentResult PortAssigner::moveRight(DeviceRuntimeId deviceId) { return moveDirection(deviceId, 1, 0); }
AssignmentResult PortAssigner::moveUp(DeviceRuntimeId deviceId) { return moveDirection(deviceId, 2, 3); }
AssignmentResult PortAssigner::moveDown(DeviceRuntimeId deviceId) { return moveDirection(deviceId, 3, 2); }

AssignmentResult PortAssigner::assignToPort(
    DeviceRuntimeId deviceId,
    std::optional<int> targetPort,
    bool allowSwap
) {
    const auto* dev = findDevice(deviceId);
    if (!dev) {
        return AssignmentResult::DeviceNotFound;
    }

    if (!targetPort.has_value()) {
        const int existing = findSlotForDevice(deviceId);
        if (existing >= 0) {
            ports_[static_cast<std::size_t>(existing)].assignedDeviceId.reset();
        }
        return AssignmentResult::Success;
    }

    if (dev->kind == ControllerKind::TvRemote && !allowTvRemoteGameplay_) {
        return AssignmentResult::RemoteNotSupportedForGameplay;
    }

    const int portIdx = *targetPort;
    if (portIdx < 0 || portIdx >= static_cast<int>(ports_.size())) {
        return AssignmentResult::InvalidPort;
    }

    auto& dest = ports_[static_cast<std::size_t>(portIdx)];
    if (dest.assignedDeviceId.has_value() && *dest.assignedDeviceId == deviceId) {
        return AssignmentResult::Success;
    }

    const int srcPort = findSlotForDevice(deviceId);
    if (dest.assignedDeviceId.has_value()) {
        if (!allowSwap) {
            // Occupied slots require an explicit swap or move; never silently replace a player.
            return AssignmentResult::SlotOccupied;
        }
        const DeviceRuntimeId displaced = *dest.assignedDeviceId;
        dest.assignedDeviceId = deviceId;
        dest.awaitingReconnect = false;
        if (srcPort >= 0) {
            ports_[static_cast<std::size_t>(srcPort)].assignedDeviceId = displaced;
        }
        return AssignmentResult::Success;
    }

    if (srcPort >= 0) {
        ports_[static_cast<std::size_t>(srcPort)].assignedDeviceId.reset();
    }
    dest.assignedDeviceId = deviceId;
    dest.awaitingReconnect = false;
    dest.expectedIndividualKey.clear();
    dest.expectedControllerTypeKey.clear();
    dest.expectedDisplayName.clear();
    return AssignmentResult::Success;
}

void PortAssigner::onDeviceConnected(const DeviceIdentity& identity) {
    if (!findDevice(identity.runtimeId)) {
        connectedDevices_.push_back(identity);
    }

    if (identity.kind == ControllerKind::Keyboard) return;

    // Reconnect into any awaiting slot whose device identity matches (regardless of reconnect order).
    for (auto& port : ports_) {
        if (!port.awaitingReconnect) {
            continue;
        }
        const bool exactMatch = !port.expectedIndividualKey.empty() &&
            port.expectedIndividualKey == identity.individualDeviceKey;
        if (exactMatch) {
            port.assignedDeviceId = identity.runtimeId;
            port.awaitingReconnect = false;
            port.expectedIndividualKey.clear();
            port.expectedControllerTypeKey.clear();
            port.expectedDisplayName.clear();
            return;
        }
    }
}

bool PortAssigner::onDeviceDisconnected(DeviceRuntimeId deviceId) {
    std::optional<DeviceIdentity> removedIdentity;
    for (const auto& dev : connectedDevices_) {
        if (dev.runtimeId == deviceId) {
            removedIdentity = dev;
            break;
        }
    }

    connectedDevices_.erase(
        std::remove_if(connectedDevices_.begin(), connectedDevices_.end(),
            [deviceId](const DeviceIdentity& d) { return d.runtimeId == deviceId; }),
        connectedDevices_.end()
    );

    const int slot = findSlotForDevice(deviceId);
    if (slot < 0) {
        return false;
    }

    auto& port = ports_[static_cast<std::size_t>(slot)];
    port.assignedDeviceId.reset();
    port.awaitingReconnect = true;
    if (removedIdentity.has_value()) {
        port.expectedIndividualKey = removedIdentity->individualDeviceKey;
        port.expectedControllerTypeKey = removedIdentity->controllerTypeKey;
        port.expectedDisplayName = removedIdentity->displayName;
    }
    return true;
}

AssignmentResult PortAssigner::replaceDisconnectedPort(int portIndex, DeviceRuntimeId replacementDeviceId) {
    if (portIndex < 0 || portIndex >= static_cast<int>(ports_.size())) {
        return AssignmentResult::InvalidPort;
    }
    return assignToPort(replacementDeviceId, portIndex, false);
}

std::optional<int> PortAssigner::portForDevice(DeviceRuntimeId deviceId) const noexcept {
    const int idx = findSlotForDevice(deviceId);
    return idx >= 0 ? std::optional<int>(idx) : std::nullopt;
}

std::optional<DeviceRuntimeId> PortAssigner::deviceForPort(int portIndex) const noexcept {
    if (portIndex < 0 || portIndex >= static_cast<int>(ports_.size())) {
        return std::nullopt;
    }
    return ports_[static_cast<std::size_t>(portIndex)].assignedDeviceId;
}

std::vector<DeviceIdentity> PortAssigner::unassignedDevices() const {
    std::vector<DeviceIdentity> result;
    for (const auto& dev : connectedDevices_) {
        if (!portForDevice(dev.runtimeId).has_value()) {
            result.push_back(dev);
        }
    }
    return result;
}

bool PortAssigner::hasAnyReconnectPending() const noexcept {
    for (const auto& port : ports_) {
        if (port.awaitingReconnect) {
            return true;
        }
    }
    return false;
}

bool PortAssigner::canStartGame() const noexcept {
    if (ports_.empty() || !ports_[0].assignedDeviceId.has_value()) {
        return false;
    }
    const auto* p1 = findDevice(*ports_[0].assignedDeviceId);
    if (!p1) {
        return false;
    }
    if (p1->kind == ControllerKind::TvRemote && !allowTvRemoteGameplay_) {
        return false;
    }
    return !hasAnyReconnectPending();
}

const DeviceIdentity* PortAssigner::findDevice(DeviceRuntimeId deviceId) const noexcept {
    for (const auto& dev : connectedDevices_) {
        if (dev.runtimeId == deviceId) {
            return &dev;
        }
    }
    return nullptr;
}

int PortAssigner::findSlotForDevice(DeviceRuntimeId deviceId) const noexcept {
    for (const auto& port : ports_) {
        if (port.assignedDeviceId.has_value() && *port.assignedDeviceId == deviceId) {
            return port.portIndex;
        }
    }
    return -1;
}

} // namespace retroblast::input
