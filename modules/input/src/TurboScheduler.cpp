#include "retroblast/input/TurboScheduler.hpp"

namespace retroblast::input {

void TurboScheduler::advanceFrame() noexcept {
    ++frameIndex_;
}

void TurboScheduler::reset() noexcept {
    frameIndex_ = 0;
    holdStartFrame_.clear();
}

bool TurboScheduler::evaluate(
    unsigned port,
    adapters::ActionId turboAction,
    bool held,
    TurboSpeed speed
) {
    const Key key { port, turboAction };
    if (!held) {
        holdStartFrame_.erase(key);
        return false;
    }

    auto [it, inserted] = holdStartFrame_.emplace(key, frameIndex_);
    const std::uint64_t elapsed = frameIndex_ - it->second;
    const unsigned halfPeriod = turboHalfPeriodFrames(speed);
    const std::uint64_t phase = elapsed % (static_cast<std::uint64_t>(halfPeriod) * 2);
    return phase < halfPeriod;
}

} // namespace retroblast::input
