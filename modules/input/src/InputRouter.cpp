#include "retroblast/input/InputRouter.hpp"

#include <libretro.h>
#include <algorithm>
#include <cmath>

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
    suppressPause_ = false;
    previousPauseHeld_ = false;
    pauseEdgePending_ = false;
}

void InputRouter::setNavigationProfiles(std::vector<NavigationProfile> profiles) {
    std::lock_guard<std::mutex> lock(mutex_);
    navigationProfiles_ = std::move(profiles);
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
        const bool rawDevice = identityOpt->individualDeviceKey.starts_with("rawjoy:");

        const auto stickMovement = [](const PhysicalControl& control) {
            return control.kind != PhysicalControlKind::Button &&
                (control.axis == PhysicalAxis::LeftX || control.axis == PhysicalAxis::LeftY ||
                 control.axis == PhysicalAxis::RightX || control.axis == PhysicalAxis::RightY);
        };

        // Evaluate regular actions first.
        for (const auto& actionDesc : actions) {
            if (actionDesc.isTurbo) {
                continue;
            }
            const auto bindingOpt = profile.bindingFor(actionDesc.id);
            if (!bindingOpt.has_value() || !profile.isBindingEnabled(actionDesc.id, live, rawDevice)) {
                continue;
            }
            if (!profile.analogEnabled && (actionDesc.isAnalog || stickMovement(*bindingOpt))) continue;
            const bool active = live.isControlActive(*bindingOpt, profile.calibration);
            if (actionDesc.isAnalog) {
                using A = adapters::ActionId;
                const bool right = actionDesc.id >= A::RightAnalogUp && actionDesc.id <= A::RightAnalogRight;
                const auto offset = static_cast<unsigned>(actionDesc.id) - static_cast<unsigned>(right ? A::RightAnalogUp : A::AnalogUp);
                if (offset < 4) {
                    float magnitude = active ? 1.0f : 0.0f;
                    if (bindingOpt->kind != PhysicalControlKind::Button) {
                        const float value = profile.calibration.applyStick(live.axes[static_cast<std::size_t>(bindingOpt->axis)]);
                        magnitude = std::max(0.0f, bindingOpt->kind == PhysicalControlKind::AxisPositive ? value : -value);
                    }
                    const unsigned axis = offset < 2 ? 1 : 0;
                    const float sign = (offset == 0 || offset == 2) ? -1.0f : 1.0f;
                    const int value = snapshot.analog[right ? 1 : 0][axis] + static_cast<int>(std::lround(sign * magnitude * 32767));
                    snapshot.analog[right ? 1 : 0][axis] = static_cast<std::int16_t>(std::clamp(value, -32767, 32767));
                }
            }
            if (active && actionDesc.retroPadId >= 0 && actionDesc.retroPadId < 16) {
                snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << actionDesc.retroPadId);
            }
        }

        // User-configured stick directions supplement, never replace, the D-pad.
        if (profile.analogEnabled && profile.analogDpadEnabled && profile.hasAnalogDpadBindings()) {
            const adapters::ActionId analog[] = { adapters::ActionId::AnalogUp, adapters::ActionId::AnalogDown,
                adapters::ActionId::AnalogLeft, adapters::ActionId::AnalogRight };
            const adapters::ActionId dpad[] = { adapters::ActionId::DPadUp, adapters::ActionId::DPadDown,
                adapters::ActionId::DPadLeft, adapters::ActionId::DPadRight };
            for (int i = 0; i < 4; ++i) {
                const auto binding = profile.bindingFor(analog[i]);
                const int id = adapter_->retroPadIdForAction(dpad[i]);
                if (binding && profile.isBindingEnabled(analog[i], live, rawDevice) && binding->kind != PhysicalControlKind::Button &&
                    live.isControlActive(*binding, profile.calibration) && id >= 0 && id < 16) {
                    snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << id);
                }
            }
        }

        // Evaluate frontend turbo actions and OR onto their target RetroPad bits.
        for (const auto& actionDesc : actions) {
            if (!actionDesc.isTurbo || !actionDesc.turboTarget.has_value()) {
                continue;
            }
            const auto bindingOpt = profile.bindingFor(actionDesc.id);
            const bool held = bindingOpt.has_value() && profile.isBindingEnabled(actionDesc.id, live, rawDevice) &&
                (profile.analogEnabled || !stickMovement(*bindingOpt)) &&
                live.isControlActive(*bindingOpt, profile.calibration);
            const bool pulse = turbo_.evaluate(port, actionDesc.id, held, profile.turboSpeed);
            if (pulse) {
                const int targetRetroId = adapter_->retroPadIdForAction(*actionDesc.turboTarget);
                if (targetRetroId >= 0 && targetRetroId < 16) {
                    snapshot.retroPadBitmask |= static_cast<std::uint16_t>(1u << targetRetroId);
                }
            }
        }

        const auto navigation = std::find_if(navigationProfiles_.begin(), navigationProfiles_.end(),
            [&](const auto& saved) { return saved.matches(*identityOpt); });
        snapshot.pauseRequested = navigation != navigationProfiles_.end() && !navigation->menuShortcut.empty()
            ? std::all_of(navigation->menuShortcut.begin(), navigation->menuShortcut.end(), [&](PhysicalButton button) {
                return live.isControlActive(PhysicalControl::fromButton(button), profile.calibration);
            }) : profile.isMenuShortcutHeld(live);
        // Do not deliver a recognized menu chord to the running game.
        if (snapshot.pauseRequested) { snapshot.retroPadBitmask = 0; snapshot.analog = {}; }
        if (snapshot.pauseRequested) {
            anyPauseHeld = true;
        }

        snapshots_[port] = snapshot;
    }

    if (suppressPause_) {
        if (!anyPauseHeld) suppressPause_ = false;
    } else if (anyPauseHeld && !previousPauseHeld_) {
        pauseEdgePending_ = true;
    }
    previousPauseHeld_ = anyPauseHeld;
    turbo_.advanceFrame();
}

void InputRouter::suppressPauseUntilReleased() {
    std::lock_guard<std::mutex> lock(mutex_);
    suppressPause_ = true;
    pauseEdgePending_ = false;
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
    if (port >= kMaxPorts) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    device &= RETRO_DEVICE_MASK;
    if (device == RETRO_DEVICE_ANALOG && index < 2 && id < 2) return snapshots_[port].analog[index][id];
    if (device != RETRO_DEVICE_JOYPAD || index != 0) return 0;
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
