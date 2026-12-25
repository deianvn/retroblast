#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"
#include "retroblast/input/MappingProfile.hpp"

#include <optional>
#include <chrono>
#include <string>
#include <vector>

namespace retroblast::input {

enum class WizardState : std::uint8_t {
    Inactive = 0,
    WaitingForInput,
    HoldingInput,
    WaitingForRelease,
    Review,
    Confirmed,
    Canceled,
};

enum class MappingSection { All, Buttons, Analog, Shift1, Shift2 };

inline std::optional<std::size_t> modifierIndex(MappingSection section) noexcept {
    if (section == MappingSection::Shift1) return 0;
    if (section == MappingSection::Shift2) return 1;
    return std::nullopt;
}

struct WizardCaptureEvent {
    DeviceRuntimeId sourceDeviceId { 0 };
    PhysicalControl control {};
    bool pressed { false };
    float axisMagnitude { 1.0f };
};

// Guided single-screen controller mapping wizard:
// - Highlights each original action in order
// - Captures press/axis from the selected device only (ignoring drift & other devices)
// - Requires a continuous two-second hold, then advances and waits for release
// - Supports back, skip optional buttons, conflict clearing, single-action retest,
//   and cancel preserving the previous mapping untouched.
class MappingWizard {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    static constexpr double kHoldSeconds = 2.0;
    static constexpr float kAxisCaptureThreshold = 0.65f;
    static constexpr float kAxisReleaseThreshold = 0.25f;

    void begin(
        const adapters::ConsoleAdapter& adapter,
        DeviceIdentity targetDevice,
        MappingProfile existingProfile,
        bool saveAsIndividualOverride = false,
        bool includeAnalogDpad = false,
        std::vector<PhysicalButton> reservedButtons = {PhysicalButton::Guide},
        std::vector<std::vector<PhysicalButton>> reservedChords = {},
        MappingSection section = MappingSection::All
    );

    // Feeds a raw input event from any connected device.
    // Returns true if the wizard state changed.
    bool handleEvent(const WizardCaptureEvent& event, TimePoint now = Clock::now());
    bool tick(TimePoint now = Clock::now());
    double holdProgress(TimePoint now = Clock::now()) const noexcept;
    bool awaitingRelease() const noexcept { return pendingReleaseControl_.has_value() && state_ != WizardState::HoldingInput; }
    void resetCapture();

    bool goBack();
    bool skipCurrent();
    bool clearCurrentOptional();
    bool retestAction(adapters::ActionId action);
    void setTurboSpeed(TurboSpeed speed);
    TurboSpeed cycleTurboSpeed(int delta = 1);
    bool readyToConfirm();
    bool confirm();
    void cancel();

    MappingSection section() const noexcept { return section_; }
    WizardState state() const noexcept { return state_; }
    const DeviceIdentity& targetDevice() const noexcept { return targetDevice_; }
    std::size_t currentStepIndex() const noexcept { return stepIndex_; }
    std::size_t totalSteps() const noexcept { return actions_.size(); }
    std::optional<adapters::ActionDescriptor> currentAction() const;
    const std::vector<adapters::ActionDescriptor>& actions() const noexcept { return actions_; }

    const MappingProfile& workingProfile() const noexcept { return workingProfile_; }
    const MappingProfile& originalProfile() const noexcept { return originalProfile_; }
    const MappingProfile& resultProfile() const noexcept {
        return state_ == WizardState::Confirmed ? workingProfile_ : originalProfile_;
    }

    const std::string& lastStatusMessage() const noexcept { return lastStatusMessage_; }
    std::optional<adapters::ActionId> lastClearedConflict() const noexcept { return lastClearedConflict_; }

private:
    void advanceAfterStep();
    std::uint8_t heldModifierMask() const noexcept;

    MappingSection section_ {MappingSection::All};
    WizardState state_ { WizardState::Inactive };
    DeviceIdentity targetDevice_ {};
    std::vector<adapters::ActionDescriptor> adapterActions_;
    std::vector<adapters::ActionDescriptor> actions_;
    std::size_t stepIndex_ { 0 };
    bool singleActionRetest_ { false };

    MappingProfile originalProfile_ {};
    MappingProfile workingProfile_ {};

    std::optional<PhysicalControl> pendingReleaseControl_;
    std::uint8_t pendingModifierMask_ {0};
    bool pendingAxisReleased_ {false};
    TimePoint holdStarted_ {};
    std::vector<PhysicalButton> reservedButtons_;
    std::vector<std::vector<PhysicalButton>> reservedChords_;
    std::vector<PhysicalButton> heldButtons_;
    std::vector<PhysicalButton> blockedChord_;
    std::optional<PhysicalButton> cancelHoldButton_;
    std::optional<TimePoint> cancelHoldStarted_;
    std::optional<adapters::ActionId> lastClearedConflict_;
    std::string lastStatusMessage_;
};

} // namespace retroblast::input
