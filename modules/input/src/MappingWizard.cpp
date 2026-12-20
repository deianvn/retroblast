#include "retroblast/input/MappingWizard.hpp"

namespace retroblast::input {

void MappingWizard::begin(
    const adapters::ConsoleAdapter& adapter,
    DeviceIdentity targetDevice,
    MappingProfile existingProfile,
    bool saveAsIndividualOverride
) {
    targetDevice_ = std::move(targetDevice);
    actions_ = adapter.actions();
    originalProfile_ = std::move(existingProfile);
    workingProfile_ = originalProfile_;
    workingProfile_.console = adapter.profile().id;
    workingProfile_.controllerTypeKey = targetDevice_.controllerTypeKey;
    if (saveAsIndividualOverride) {
        workingProfile_.individualDeviceKey = targetDevice_.individualDeviceKey;
    }

    stepIndex_ = 0;
    singleActionRetest_ = false;
    pendingReleaseControl_.reset();
    lastClearedConflict_.reset();
    state_ = actions_.empty() ? WizardState::Review : WizardState::WaitingForInput;
    lastStatusMessage_ = "Waiting for input...";
}

bool MappingWizard::handleEvent(const WizardCaptureEvent& event) {
    if (state_ != WizardState::WaitingForInput && state_ != WizardState::WaitingForRelease) {
        return false;
    }

    // Ignore events from any controller other than the selected target device.
    if (event.sourceDeviceId != targetDevice_.runtimeId) {
        return false;
    }

    if (state_ == WizardState::WaitingForInput) {
        if (!event.pressed) {
            return false;
        }

        // Ignore analog stick drift below the capture threshold.
        if (event.control.kind != PhysicalControlKind::Button &&
            event.axisMagnitude < kAxisCaptureThreshold) {
            return false;
        }

        // Menu safety: keep the dedicated pause/guide button reserved.
        if (event.control.kind == PhysicalControlKind::Button &&
            event.control.button == workingProfile_.pauseButton) {
            lastStatusMessage_ = "Guide button is reserved for the Pause menu.";
            return false;
        }

        const auto actionOpt = currentAction();
        if (!actionOpt.has_value()) {
            state_ = WizardState::Review;
            return true;
        }

        const auto actionId = actionOpt->id;
        lastClearedConflict_ = workingProfile_.findConflict(event.control, actionId);
        if (lastClearedConflict_.has_value()) {
            workingProfile_.bindings.erase(*lastClearedConflict_);
        }
        workingProfile_.bindings[actionId] = event.control;

        pendingReleaseControl_ = event.control;
        state_ = WizardState::WaitingForRelease;
        lastStatusMessage_ = "Captured " + event.control.displayLabel(targetDevice_.controllerTypeKey) +
            " — release to continue";
        return true;
    }

    // State == WaitingForRelease: advance ONLY after the captured input is released.
    if (!pendingReleaseControl_.has_value() || event.control != *pendingReleaseControl_) {
        return false;
    }

    const bool released = (event.control.kind == PhysicalControlKind::Button)
        ? !event.pressed
        : (!event.pressed || event.axisMagnitude <= kAxisReleaseThreshold);
    if (!released) {
        return false;
    }

    pendingReleaseControl_.reset();
    advanceAfterStep();
    return true;
}

bool MappingWizard::goBack() {
    if (state_ == WizardState::Inactive || state_ == WizardState::Confirmed || state_ == WizardState::Canceled) {
        return false;
    }
    pendingReleaseControl_.reset();
    if (state_ == WizardState::Review) {
        if (actions_.empty()) {
            return false;
        }
        stepIndex_ = actions_.size() - 1;
        singleActionRetest_ = false;
        state_ = WizardState::WaitingForInput;
        lastStatusMessage_ = "Waiting for input...";
        return true;
    }
    if (stepIndex_ == 0) {
        return false;
    }
    --stepIndex_;
    singleActionRetest_ = false;
    state_ = WizardState::WaitingForInput;
    lastStatusMessage_ = "Waiting for input...";
    return true;
}

bool MappingWizard::skipCurrent() {
    if (state_ != WizardState::WaitingForInput && state_ != WizardState::WaitingForRelease) {
        return false;
    }
    const auto actionOpt = currentAction();
    if (!actionOpt.has_value()) {
        return false;
    }
    if (actionOpt->required) {
        // Mandatory actions cannot be left unmapped; allow skipping only if already bound.
        if (!workingProfile_.bindingFor(actionOpt->id).has_value()) {
            lastStatusMessage_ = actionOpt->displayName + " is required and cannot be skipped.";
            return false;
        }
    } else {
        workingProfile_.bindings.erase(actionOpt->id);
    }

    pendingReleaseControl_.reset();
    advanceAfterStep();
    return true;
}

bool MappingWizard::clearCurrentOptional() {
    const auto actionOpt = currentAction();
    if (!actionOpt.has_value() || actionOpt->required) {
        return false;
    }
    workingProfile_.bindings.erase(actionOpt->id);
    lastStatusMessage_ = "Cleared optional action " + actionOpt->displayName + ".";
    return true;
}

bool MappingWizard::retestAction(adapters::ActionId action) {
    if (state_ == WizardState::Inactive || state_ == WizardState::Confirmed || state_ == WizardState::Canceled) {
        return false;
    }
    for (std::size_t i = 0; i < actions_.size(); ++i) {
        if (actions_[i].id == action) {
            stepIndex_ = i;
            singleActionRetest_ = (state_ == WizardState::Review);
            pendingReleaseControl_.reset();
            state_ = WizardState::WaitingForInput;
            lastStatusMessage_ = "Retesting " + actions_[i].displayName + "...";
            return true;
        }
    }
    return false;
}

void MappingWizard::setTurboSpeed(TurboSpeed speed) {
    workingProfile_.turboSpeed = speed;
    lastStatusMessage_ = std::string("Turbo repeat speed: ") + turboSpeedLabel(speed);
}

TurboSpeed MappingWizard::cycleTurboSpeed(int delta) {
    constexpr int kCount = 4;
    const int cur = static_cast<int>(workingProfile_.turboSpeed);
    const int next = ((cur + delta) % kCount + kCount) % kCount;
    setTurboSpeed(static_cast<TurboSpeed>(next));
    return workingProfile_.turboSpeed;
}

bool MappingWizard::confirm() {
    if (state_ != WizardState::Review) {
        return false;
    }
    for (const auto& action : actions_) {
        if (action.required && !workingProfile_.bindingFor(action.id).has_value()) {
            lastStatusMessage_ = "Missing required mapping for " + action.displayName + ".";
            return false;
        }
    }
    state_ = WizardState::Confirmed;
    lastStatusMessage_ = "Controller mapping saved.";
    return true;
}

void MappingWizard::cancel() {
    pendingReleaseControl_.reset();
    workingProfile_ = originalProfile_;
    state_ = WizardState::Canceled;
    lastStatusMessage_ = "Mapping canceled; previous layout preserved.";
}

std::optional<adapters::ActionDescriptor> MappingWizard::currentAction() const {
    if (stepIndex_ < actions_.size()) {
        return actions_[stepIndex_];
    }
    return std::nullopt;
}

void MappingWizard::advanceAfterStep() {
    if (singleActionRetest_) {
        singleActionRetest_ = false;
        state_ = WizardState::Review;
        lastStatusMessage_ = "Review layout and confirm.";
        return;
    }
    if (stepIndex_ + 1 < actions_.size()) {
        ++stepIndex_;
        state_ = WizardState::WaitingForInput;
        lastStatusMessage_ = "Waiting for input...";
    } else {
        state_ = WizardState::Review;
        lastStatusMessage_ = "Review layout and confirm.";
    }
}

} // namespace retroblast::input
