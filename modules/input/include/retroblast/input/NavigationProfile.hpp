#pragma once

#include "retroblast/input/MappingWizard.hpp"
#include <algorithm>

namespace retroblast::input {

// Frontend navigation and menu hotkeys are independent of console gameplay mappings.
struct NavigationProfile {
    std::string controllerTypeKey;
    std::string individualDeviceKey;
    PhysicalButton ok {PhysicalButton::South};
    PhysicalButton back {PhysicalButton::East};
    std::vector<PhysicalButton> menuShortcut {}; // Empty retains legacy shortcut defaults.
    bool matches(const DeviceIdentity& device) const noexcept {
        return controllerTypeKey == device.controllerTypeKey && individualDeviceKey == device.individualDeviceKey;
    }
};

class NavigationWizard {
public:
    using Clock = MappingWizard::Clock;
    using TimePoint = MappingWizard::TimePoint;
    static constexpr double kHoldSeconds = MappingWizard::kHoldSeconds;

    void begin(DeviceIdentity device, const DeviceLiveState& live) {
        device_ = std::move(device);
        result_ = {};
        result_.controllerTypeKey = device_.controllerTypeKey;
        result_.individualDeviceKey = device_.individualDeviceKey;
        step_ = 0;
        completed_ = finalCaptured_ = false;
        candidate_.reset();
        release_.clear();
        held_.clear();
        for (std::size_t i = 0; i < live.buttons.size(); ++i) if (live.buttons[i]) held_.push_back(static_cast<PhysicalButton>(i));
        waitingForNeutral_ = std::any_of(live.buttons.begin(), live.buttons.end(), [](bool held) { return held; });
        error_.clear();
    }
    void handleEvent(const WizardCaptureEvent& event, const DeviceLiveState& live, TimePoint now = Clock::now()) {
        if (completed_ || event.sourceDeviceId != device_.runtimeId || event.control.kind != PhysicalControlKind::Button) return;
        tick(now);
        const auto button = event.control.button;
        const auto found = std::find(held_.begin(), held_.end(), button);
        if (event.pressed) {
            if (found != held_.end()) return;
            held_.push_back(button);
        } else if (found != held_.end()) held_.erase(found);
        // Raw receivers also expose named compatibility buttons in live state, without
        // sending separate capture events for those aliases. Reconcile them on release.
        if (!event.pressed && live.connected) {
            std::erase_if(held_, [&](auto held) { return !live.buttons[static_cast<std::size_t>(held)]; });
        }
        if (waitingForNeutral_) {
            if (held_.empty()) waitingForNeutral_ = false;
            return;
        }
        if (!release_.empty()) {
            if (!event.pressed) std::erase(release_, button);
            if (release_.empty()) {
                if (finalCaptured_) completed_ = true;
                else waitingForNeutral_ = !held_.empty();
            }
            return;
        }
        if (step_ == 2) {
            if (event.pressed) {
                candidate_ = button;
                holdStarted_ = now; // Every added button starts a full simultaneous hold.
            } else {
                candidate_.reset();
                waitingForNeutral_ = !held_.empty();
            }
            return;
        }
        if (!event.pressed) {
            if (candidate_ == button) candidate_.reset();
            return;
        }
        if (candidate_) return;
        if (step_ == 1 && button == result_.ok) {
            error_ = "OK and Back must use different buttons.";
            return;
        }
        error_.clear();
        candidate_ = button;
        holdStarted_ = now;
    }
    void tick(TimePoint now = Clock::now()) {
        if (!candidate_ || holdProgress(now) < 1.0) return;
        release_ = held_;
        if (step_ == 0) { result_.ok = *candidate_; step_ = 1; }
        else if (step_ == 1) { result_.back = *candidate_; step_ = 2; }
        else { result_.menuShortcut = held_; finalCaptured_ = true; }
        candidate_.reset();
    }
    double holdProgress(TimePoint now = Clock::now()) const noexcept {
        if (!release_.empty()) return 1.0;
        if (!candidate_) return 0.0;
        return std::clamp(std::chrono::duration<double>(now - holdStarted_).count() / kHoldSeconds, 0.0, 1.0);
    }
    void resetCapture() { candidate_.reset(); waitingForNeutral_ = !held_.empty(); }
    int step() const noexcept { return step_; }
    bool completed() const noexcept { return completed_; }
    const DeviceIdentity& device() const noexcept { return device_; }
    const NavigationProfile& result() const noexcept { return result_; }
    std::string status() const {
        if (waitingForNeutral_) return "Release all buttons to begin.";
        if (!release_.empty()) return "Captured. Release the button to continue.";
        if (!error_.empty()) return error_;
        return candidate_ ? "Keep holding until the bar fills." : "Hold the button for 2 seconds.";
    }
private:
    DeviceIdentity device_;
    NavigationProfile result_;
    std::optional<PhysicalButton> candidate_;
    std::vector<PhysicalButton> release_;
    std::vector<PhysicalButton> held_;
    TimePoint holdStarted_ {};
    int step_ {0};
    bool completed_ {false};
    bool finalCaptured_ {false};
    bool waitingForNeutral_ {false};
    std::string error_;
};
} // namespace retroblast::input
