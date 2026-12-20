#include "retroblast/input/InputRouter.hpp"

#include <libretro.h>

namespace retroblast::input {

void InputRouter::configureSession(
    const adapters::ConsoleAdapter& adapter,
    const std::string& gameId
) {
    std::lock_guard<std::mutex> lock(mutex_);
    adapter_ = &adapter;
    gameId_ = gameId;
    turbo_.reset();
    snapshots_.fill({});
    previousPauseHeld_ = false;
    pauseEdgePending_ = false;
}

void InputRouter::updateFrame(
    const DeviceRegistry& registry,
    const PortAssigner& assigner,
    const ProfileStoreMemory& profiles
) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!adapter_) {
        return;
    }

    const auto consoleId = adapter_->profile().id;
    const auto& actions = adapter_->actions();
    bool anyPauseHeld = false;

    for (unsigned port = 0; port < kMaxPorts; ++port) {
        RoutedPortSnapshot snapshot {};
        const auto devIdOpt = assigner.deviceForPort(static_cast<int>(port));
        if (!devIdOpt.has_value()) {
            snapshots_[port] = snapshot;
            continue;
        }

        const auto identityOpt = registry.findIdentity(*devIdOpt);
        if (!identityOpt.has_value()) {
            snapshots_[port] = snapshot;
            continue;
        }

        const DeviceLiveState live = registry.stateOf(*devIdOpt);
        if (!live.connected) {
            snapshots_[port] = snapshot;
            continue;
        }

        const MappingProfile profile = profiles.resolve(consoleId, *identityOpt, gameId_);

        // Evaluate regular actions first.
        for (const auto& actionDesc : actions) {
            if (actionDesc.isTurbo) {
                continue;
            }
            const auto bindingOpt = profile.bindingFor(actionDesc.id);
            if (!bindingOpt.has_value()) {
                continue;
            }
            const bool active = live.isControlActive(*bindingOpt, profile.calibration);
            if (active && actionDesc.retroPadId >= 0 && actionDesc.retroPadId < 16) {
                snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << actionDesc.retroPadId);
            }
        }

        // Also allow left analog stick to mirror D-Pad directions when D-Pad is bound to buttons.
        const float lx = profile.calibration.applyStick(live.axes[static_cast<std::size_t>(PhysicalAxis::LeftX)]);
        const float ly = profile.calibration.applyStick(live.axes[static_cast<std::size_t>(PhysicalAxis::LeftY)]);
        if (lx <= -0.45f) {
            const int id = adapter_->retroPadIdForAction(adapters::ActionId::DPadLeft);
            if (id >= 0 && id < 16) snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << id);
        } else if (lx >= 0.45f) {
            const int id = adapter_->retroPadIdForAction(adapters::ActionId::DPadRight);
            if (id >= 0 && id < 16) snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << id);
        }
        if (ly <= -0.45f) {
            const int id = adapter_->retroPadIdForAction(adapters::ActionId::DPadUp);
            if (id >= 0 && id < 16) snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << id);
        } else if (ly >= 0.45f) {
            const int id = adapter_->retroPadIdForAction(adapters::ActionId::DPadDown);
            if (id >= 0 && id < 16) snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << id);
        }

        // Evaluate frontend turbo actions and OR onto their target RetroPad bits.
        for (const auto& actionDesc : actions) {
            if (!actionDesc.isTurbo || !actionDesc.turboTarget.has_value()) {
                continue;
            }
            const auto bindingOpt = profile.bindingFor(actionDesc.id);
            const bool held = bindingOpt.has_value() && live.isControlActive(*bindingOpt, profile.calibration);
            const bool pulse = turbo_.evaluate(port, actionDesc.id, held, profile.turboSpeed);
            if (pulse) {
                const int targetRetroId = adapter_->retroPadIdForAction(*actionDesc.turboTarget);
                if (targetRetroId >= 0 && targetRetroId < 16) {
                    snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << targetRetroId);
                }
            }
        }

        // Menu safety: reserved pause button or Start+Select chord.
        const bool guidePressed = live.buttons[static_cast<std::size_t>(profile.pauseButton)];
        const bool chordPressed = profile.allowStartSelectPauseChord &&
            live.buttons[static_cast<std::size_t>(PhysicalButton::Start)] &&
            live.buttons[static_cast<std::size_t>(PhysicalButton::Back)];
        snapshot.pauseRequested = guidePressed || chordPressed;
        if (snapshot.pauseRequested) {
            anyPauseHeld = true;
        }

        snapshots_[port] = snapshot;
    }

    if (anyPauseHeld && !previousPauseHeld_) {
        pauseEdgePending_ = true;
    }
    previousPauseHeld_ = anyPauseHeld;
    turbo_.advanceFrame();
}

void InputRouter::resetTurbo() {
    std::lock_guard<std::mutex> lock(mutex_);
    turbo_.reset();
}

std::int16_t InputRouter::queryLibretroInput(
    unsigned port,
    unsigned device,
    unsigned index,
    unsigned id
) const {
    if (device != RETRO_DEVICE_JOYPAD || index != 0 || port >= kMaxPorts) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const std::uint16_t mask = snapshots_[port].retroPadBitmask;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
        return static_cast<std::int16_t>(mask);
    }
    if (id < 16) {
        return (mask & static_cast<std::uint16_t>(1u << id)) ? 1 : 0;
    }
    return 0;
}

std::uint16_t InputRouter::portBitmask(unsigned port) const {
    if (port >= kMaxPorts) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshots_[port].retroPadBitmask;
}

bool InputRouter::consumePauseRequest() {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool pending = pauseEdgePending_;
    pauseEdgePending_ = false;
    return pending;
}

} // namespace retroblast::input
