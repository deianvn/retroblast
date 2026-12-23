#pragma once

#include "retroblast/input/InputTypes.hpp"

#include <optional>
#include <string>
#include <vector>

namespace retroblast::input {

enum class AssignmentResult : std::uint8_t {
    Success = 0,
    DeviceNotFound,
    InvalidPort,
    SlotOccupied,
    RemoteNotSupportedForGameplay,
};

struct PortSlotState {
    int portIndex { 0 };
    std::optional<DeviceRuntimeId> assignedDeviceId;
    bool awaitingReconnect { false };
    std::string expectedIndividualKey;
    std::string expectedControllerTypeKey;
    std::string expectedDisplayName;
};

struct SavedPortPreference {
    int portIndex { 0 };
    std::string individualDeviceKey;
    std::string controllerTypeKey;
};

// PlayStation-style controller assignment before every game:
// - Supports self-assignment (each controller moves itself between Unassigned and ports)
// - Explicit remote assignment and explicit slot swap (never silently replaces a player)
// - Tracks disconnects and allows reconnect/replacement in any order
// - Only a sole connected gamepad is selected automatically, always for Player 1
class PortAssigner {
public:
    void configure(
        std::uint8_t maxPorts,
        bool allowTvRemoteGameplay,
        const std::vector<DeviceIdentity>& connectedDevices
    );

    // Saved assignments are ignored; keyboards always require manual selection.
    void prepopulatePreferences(const std::vector<SavedPortPreference>& preferences);
    std::vector<SavedPortPreference> exportPreferences() const;

    // Self-assignment navigation:
    // Left = P1, Right = P2, Up = P3, Down = P4; inward returns to Unassigned.
    AssignmentResult moveLeft(DeviceRuntimeId deviceId);
    AssignmentResult moveRight(DeviceRuntimeId deviceId);
    AssignmentResult moveUp(DeviceRuntimeId deviceId);
    AssignmentResult moveDown(DeviceRuntimeId deviceId);

    AssignmentResult assignToPort(
        DeviceRuntimeId deviceId,
        std::optional<int> targetPort,
        bool allowSwap = false
    );

    void onDeviceConnected(const DeviceIdentity& identity);
    // Returns true if an actively assigned player disconnected (game should pause).
    bool onDeviceDisconnected(DeviceRuntimeId deviceId);

    AssignmentResult replaceDisconnectedPort(int portIndex, DeviceRuntimeId replacementDeviceId);

    std::optional<int> portForDevice(DeviceRuntimeId deviceId) const noexcept;
    std::optional<DeviceRuntimeId> deviceForPort(int portIndex) const noexcept;
    std::vector<DeviceIdentity> unassignedDevices() const;
    const std::vector<PortSlotState>& ports() const noexcept { return ports_; }

    bool hasAnyReconnectPending() const noexcept;
    bool canStartGame() const noexcept;
    std::uint8_t maxPorts() const noexcept { return maxPorts_; }

private:
    AssignmentResult moveDirection(DeviceRuntimeId deviceId, int targetPort, int oppositePort);
    const DeviceIdentity* findDevice(DeviceRuntimeId deviceId) const noexcept;
    int findSlotForDevice(DeviceRuntimeId deviceId) const noexcept;

    std::uint8_t maxPorts_ { 2 };
    bool allowTvRemoteGameplay_ { false };
    std::vector<DeviceIdentity> connectedDevices_;
    std::vector<PortSlotState> ports_;
};

} // namespace retroblast::input
