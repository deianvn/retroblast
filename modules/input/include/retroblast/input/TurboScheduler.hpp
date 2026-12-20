#pragma once

#include "retroblast/adapters/Types.hpp"
#include "retroblast/input/InputTypes.hpp"

#include <cstdint>
#include <unordered_map>

namespace retroblast::input {

// Deterministic frame-synchronized frontend turbo scheduler.
// Generates oscillating press/release edges for turbo-held actions across all ports
// independently of core-specific turbo limitations.
class TurboScheduler {
public:
    void advanceFrame() noexcept;
    void reset() noexcept;

    bool evaluate(
        unsigned port,
        adapters::ActionId turboAction,
        bool held,
        TurboSpeed speed
    );

    std::uint64_t frameIndex() const noexcept { return frameIndex_; }

private:
    struct Key {
        unsigned port { 0 };
        adapters::ActionId action { adapters::ActionId::TurboA };

        bool operator==(const Key& other) const noexcept {
            return port == other.port && action == other.action;
        }
    };

    struct KeyHash {
        std::size_t operator()(const Key& k) const noexcept {
            return (static_cast<std::size_t>(k.port) << 16) ^ static_cast<std::size_t>(k.action);
        }
    };

    std::uint64_t frameIndex_ { 0 };
    std::unordered_map<Key, std::uint64_t, KeyHash> holdStartFrame_;
};

} // namespace retroblast::input
