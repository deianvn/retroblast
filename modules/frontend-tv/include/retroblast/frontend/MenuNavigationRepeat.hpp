#pragma once

#include "retroblast/platform/TvPlatform.hpp"

#include <algorithm>
#include <chrono>
#include <vector>

namespace retroblast::frontend {

// Repeat current direction states, never queued OS repeats or missed frames.
class MenuNavigationRepeat {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    void reset() { held_.clear(); }

    std::vector<platform::PlatformUiEvent> update(
        const std::vector<platform::PlatformUiEvent>& directions,
        const std::vector<platform::PlatformUiEvent>& presses,
        TimePoint now = Clock::now(), bool enabled = true
    ) {
        using platform::UiCommand;
        std::vector<platform::PlatformUiEvent> result;
        if (!enabled) { reset(); return result; }
        auto same = [](const auto& a, const auto& b) {
            return a.command == b.command && a.sourceDeviceId == b.sourceDeviceId;
        };
        auto active = [&](const auto& event) {
            if (event.command < UiCommand::Up || event.command > UiCommand::Right) return false;
            const auto opposite = event.command == UiCommand::Up ? UiCommand::Down :
                event.command == UiCommand::Down ? UiCommand::Up :
                event.command == UiCommand::Left ? UiCommand::Right : UiCommand::Left;
            return std::none_of(directions.begin(), directions.end(), [&](const auto& other) {
                return other.command == opposite && other.sourceDeviceId == event.sourceDeviceId;
            });
        };
        held_.erase(std::remove_if(held_.begin(), held_.end(), [&](const auto& state) {
            return std::none_of(directions.begin(), directions.end(), [&](const auto& event) {
                return same(state.event, event) && active(event);
            });
        }), held_.end());
        for (const auto& event : directions) {
            if (!active(event)) continue;
            auto state = std::find_if(held_.begin(), held_.end(), [&](const auto& item) { return same(item.event, event); });
            const bool pressed = std::any_of(presses.begin(), presses.end(), [&](const auto& press) { return same(press, event); });
            if (state == held_.end()) {
                held_.push_back({event, now + std::chrono::milliseconds(350)});
            } else if (pressed) {
                state->next = now + std::chrono::milliseconds(350);
            } else if (now >= state->next) {
                result.push_back(event);
                state->next = now + std::chrono::milliseconds(85);
            }
        }
        return result;
    }

private:
    struct HeldDirection { platform::PlatformUiEvent event; TimePoint next; };
    std::vector<HeldDirection> held_;
};

} // namespace retroblast::frontend
