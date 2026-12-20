#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"
#include "retroblast/input/MappingProfile.hpp"

#include <optional>
#include <string>
#include <vector>

namespace retroblast::input {

enum class WizardState : std::uint8_t {
    Inactive = 0,
    WaitingForInput,
    WaitingForRelease,
    Review,
    Confirmed,
    Canceled,
};

struct WizardCaptureEvent {
    DeviceRuntimeId sourceDeviceId { 0 };
    PhysicalControl control {};
    bool pressed { false };
    float axisMagnitude { 1.0f };
};

// Guided single-screen controller mapping wizard:
// - Highlights each original action in order
// - Captures press/axis from the selected device only (ignoring drift & other devices)
// - Advances ONLY after release
// - Supports back, skip optional buttons, conflict clearing, single-action retest,
//   and cancel preserving the previous mapping untouched.
class MappingWizard {
public:
    static constexpr float kAxisCaptureThreshold = 0.65f;
    static constexpr float kAxisReleaseThreshold = 0.25f;

    void begin(
        const adapters::ConsoleAdapter& adapter,
        DeviceIdentity targetDevice,
        MappingProfile existingProfile,
        bool saveAsIndividualOverride = false
    );

    // Feeds a raw input event from any connected device.
    // Returns true if the wizard state changed.
    bool handleEvent(const WizardCaptureEvent& event);

    bool goBack();
    bool skipCurrent();
    bool clearCurrentOptional();
    bool retestAction(adapters::ActionId action);
    void setTurboSpeed(TurboSpeed speed);
    TurboSpeed cycleTurboSpeed(int delta = 1);
    bool confirm();
    void cancel();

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

    WizardState state_ { WizardState::Inactive };
    DeviceIdentity targetDevice_ {};
    std::vector<adapters::ActionDescriptor> actions_;
    std::size_t stepIndex_ { 0 };
    bool singleActionRetest_ { false };

    MappingProfile originalProfile_ {};
    MappingProfile workingProfile_ {};

    std::optional<PhysicalControl> pendingReleaseControl_;
    std::optional<adapters::ActionId> lastClearedConflict_;
    std::string lastStatusMessage_;
};

} // namespace retroblast::input
