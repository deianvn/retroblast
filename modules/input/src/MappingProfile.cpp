#include "retroblast/input/MappingProfile.hpp"

#include <algorithm>

namespace retroblast::input {

std::optional<PhysicalControl> MappingProfile::bindingFor(adapters::ActionId action) const {
    const auto it = bindings.find(action);
    if (it == bindings.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<adapters::ActionId> MappingProfile::findConflict(
    const PhysicalControl& control,
    std::optional<adapters::ActionId> ignoringAction
) const {
    for (const auto& [action, bound] : bindings) {
        if (ignoringAction.has_value() && action == *ignoringAction) {
            continue;
        }
        if (bound == control) {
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
    adapters::ConsoleId console,
    const DeviceIdentity& device,
    const std::string& gameId
) const {
    if (!device.individualDeviceKey.empty() && !gameId.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, device.individualDeviceKey, gameId)) {
            return *match;
        }
    }
    if (!device.individualDeviceKey.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, device.individualDeviceKey, "")) {
            return *match;
        }
    }
    if (!gameId.empty()) {
        if (const auto* match = findExact(console, device.controllerTypeKey, "", gameId)) {
            return *match;
        }
    }
    if (const auto* match = findExact(console, device.controllerTypeKey, "", "")) {
        return *match;
    }
    return MappingProfile::createDefaultForConsole(console, device.controllerTypeKey);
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
