#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/input/TurboScheduler.hpp"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>

namespace retroblast::input {

struct RoutedPortSnapshot {
    std::uint16_t retroPadBitmask { 0 };
    bool pauseRequested { false };
};

// Bridges live physical controllers, port assignments, per-device mapping profiles,
// and frontend turbo into thread-safe per-port libretro RetroPad state.
class InputRouter {
public:
    static constexpr std::size_t kMaxPorts = 4;

    void configureSession(
        const adapters::ConsoleAdapter& adapter,
        const std::string& gameId
    );

    // Called once per emulated frame (or on input poll) to snapshot all ports cleanly.
    void updateFrame(
        const DeviceRegistry& registry,
        const PortAssigner& assigner,
        const ProfileStoreMemory& profiles
    );

    void resetTurbo();

    std::int16_t queryLibretroInput(
        unsigned port,
        unsigned device,
        unsigned index,
        unsigned id
    ) const;

    std::uint16_t portBitmask(unsigned port) const;
    bool consumePauseRequest();

private:
    mutable std::mutex mutex_;
    const adapters::ConsoleAdapter* adapter_ { nullptr };
    std::string gameId_;
    TurboScheduler turbo_;
    std::array<RoutedPortSnapshot, kMaxPorts> snapshots_ {};
    bool previousPauseHeld_ { false };
    bool pauseEdgePending_ { false };
};

} // namespace retroblast::input
