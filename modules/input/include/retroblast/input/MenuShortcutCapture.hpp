#pragma once

#include "retroblast/input/MappingWizard.hpp"

#include <algorithm>
#include <vector>

namespace retroblast::input {

// Capture one button or buttons held together, committing only after release.
class MenuShortcutCapture {
public:
    void begin(DeviceRuntimeId device, bool combination, const DeviceLiveState& live) {
        device_ = device;
        combination_ = combination;
        held_.clear();
        buttons_.clear();
        for (std::size_t i = 0; i < live.buttons.size(); ++i) {
            if (live.buttons[i]) held_.push_back(static_cast<PhysicalButton>(i));
        }
        waitingForNeutral_ = !held_.empty();
        releasing_ = completed_ = false;
        active_ = true;
        status_ = waitingForNeutral_ ? "Release all buttons to begin." : prompt();
    }

    void observeNeutral(const DeviceLiveState& live) {
        if (active_ && waitingForNeutral_ && std::none_of(live.buttons.begin(), live.buttons.end(), [](bool held) { return held; })) {
            held_.clear();
            waitingForNeutral_ = false;
            status_ = prompt();
        }
    }

    bool handleEvent(const WizardCaptureEvent& event) {
        if (!active_ || event.sourceDeviceId != device_ || event.control.kind != PhysicalControlKind::Button) return false;
        const auto button = event.control.button;
        const auto found = std::find(held_.begin(), held_.end(), button);
        if (event.pressed) {
            if (found != held_.end()) return false;
            held_.push_back(button);
        } else {
            if (found == held_.end()) return false;
            held_.erase(found);
        }
        if (waitingForNeutral_) {
            if (held_.empty()) { waitingForNeutral_ = false; status_ = prompt(); }
            return true;
        }
        if (event.pressed && !releasing_) {
            if (buttons_.empty() || (combination_ && held_.size() > buttons_.size())) buttons_ = held_;
            status_ = "Release the buttons to finish.";
        } else if (!event.pressed) {
            releasing_ = true;
            if (held_.empty()) {
                if (buttons_.size() >= (combination_ ? 2u : 1u)) {
                    completed_ = true;
                    active_ = false;
                    status_ = "Shortcut captured.";
                } else {
                    buttons_.clear();
                    releasing_ = false;
                    status_ = "Hold at least two buttons together, then release.";
                }
            }
        }
        return true;
    }

    void cancel() { active_ = completed_ = false; held_.clear(); buttons_.clear(); }
    bool active() const noexcept { return active_; }
    bool completed() const noexcept { return completed_; }
    const std::vector<PhysicalButton>& buttons() const noexcept { return buttons_; }
    const std::string& statusMessage() const noexcept { return status_; }

private:
    std::string prompt() const { return combination_ ? "Hold the shortcut buttons together, then release." : "Press and release the shortcut button."; }
    DeviceRuntimeId device_ {0};
    bool combination_ {false};
    bool active_ {false};
    bool completed_ {false};
    bool waitingForNeutral_ {false};
    bool releasing_ {false};
    std::vector<PhysicalButton> held_;
    std::vector<PhysicalButton> buttons_;
    std::string status_;
};
} // namespace retroblast::input
