#include "retroblast/input/MappingWizard.hpp"

#include <algorithm>

namespace retroblast::input {
namespace {
bool analogComponent(adapters::ActionId id) {
    using A = adapters::ActionId;
    return (id >= A::AnalogUp && id <= A::AnalogRight) ||
        (id >= A::RightAnalogUp && id <= A::RightAnalogRight) || id == A::L3 || id == A::R3;
}
}


void MappingWizard::begin(
    const adapters::ConsoleAdapter& adapter,
    DeviceIdentity targetDevice,
    MappingProfile existingProfile,
    bool saveAsIndividualOverride,
    bool includeAnalogDpad,
    std::vector<PhysicalButton> reservedButtons,
    std::vector<std::vector<PhysicalButton>> reservedChords,
    MappingSection section
) {
    section_ = section;
    targetDevice_ = std::move(targetDevice);
    adapterActions_ = adapter.actions();
    actions_ = adapterActions_;
    // Stick clicks keep their existing/default bindings but need no setup steps.
    std::erase_if(actions_, [](const auto& action) {
        return action.id == adapters::ActionId::L3 || action.id == adapters::ActionId::R3;
    });
    originalProfile_ = std::move(existingProfile);
    workingProfile_ = originalProfile_;
    reservedButtons_ = std::move(reservedButtons);
    reservedChords_ = std::move(reservedChords);
    heldButtons_.clear();
    blockedChord_.clear();
    cancelHoldButton_.reset();
    cancelHoldStarted_.reset();
    std::erase_if(workingProfile_.bindings, [&](const auto& binding) {
        const bool selected = !modifierIndex(section_) && (section_ == MappingSection::All ||
            (analogComponent(binding.first) == (section_ == MappingSection::Analog)));
        return selected && binding.second.kind == PhysicalControlKind::Button &&
            std::find(reservedButtons_.begin(), reservedButtons_.end(), binding.second.button) != reservedButtons_.end();
    });
    std::erase_if(workingProfile_.bindingModifiers,
        [&](const auto& binding) { return !workingProfile_.bindings.contains(binding.first); });
    workingProfile_.console = adapter.profile().id;
    workingProfile_.controllerTypeKey = targetDevice_.controllerTypeKey;
    if (saveAsIndividualOverride) {
        workingProfile_.individualDeviceKey = targetDevice_.individualDeviceKey;
    }

    if (const auto modifier = modifierIndex(section_)) {
        const auto id = *modifier == 0 ? adapters::ActionId::Shift1 : adapters::ActionId::Shift2;
        actions_ = {{id, adapters::actionKey(id), *modifier == 0 ? "ALT1" : "ALT2",
            false, false, std::nullopt, false, -1}};
    } else {
        const bool nativeAnalog = std::any_of(actions_.begin(), actions_.end(),
            [](const auto& action) { return action.isAnalog; });
        if (!nativeAnalog && section_ != MappingSection::Buttons) {
            if (section_ == MappingSection::All) workingProfile_.analogDpadEnabled = includeAnalogDpad;
            else if (!originalProfile_.hasAnalogDpadBindings()) workingProfile_.analogDpadEnabled = true;
            const adapters::ActionId analog[] = { adapters::ActionId::AnalogUp, adapters::ActionId::AnalogDown,
                adapters::ActionId::AnalogLeft, adapters::ActionId::AnalogRight };
            const char* labels[] = { "Stick Up (D-pad)", "Stick Down (D-pad)", "Stick Left (D-pad)", "Stick Right (D-pad)" };
            for (int i = 0; i < 4; ++i) {
                if (section_ == MappingSection::All) workingProfile_.clearBinding(analog[i]);
                if (includeAnalogDpad || section_ == MappingSection::Analog) {
                    actions_.push_back({ analog[i], adapters::actionKey(analog[i]), labels[i], true,
                        false, std::nullopt, true, -1 });
                }
            }
        }

        if (section_ != MappingSection::All) {
            std::erase_if(actions_, [&](const auto& action) {
                return analogComponent(action.id) != (section_ == MappingSection::Analog);
            });
            if (section_ == MappingSection::Analog) {
                for (auto& action : actions_) if (action.isAnalog) action.required = true;
                std::stable_partition(actions_.begin(), actions_.end(), [](const auto& action) { return action.isAnalog; });
            }
        }

        // Keep Select, then Start, last even when optional stick steps were appended.
        const auto order = [](const auto& action) {
            if (action.id == adapters::ActionId::Select) return 1;
            if (action.id == adapters::ActionId::Start) return 2;
            return 0;
        };
        std::stable_sort(actions_.begin(), actions_.end(), [&](const auto& left, const auto& right) {
            return order(left) < order(right);
        });
    }

    stepIndex_ = 0;
    singleActionRetest_ = false;
    pendingReleaseControl_.reset();
    pendingModifierMask_ = 0;
    pendingAxisReleased_ = false;
    lastClearedConflict_.reset();
    state_ = actions_.empty() ? WizardState::Review : WizardState::WaitingForInput;
    lastStatusMessage_ = "Hold an input for 2 seconds.";
}

std::uint8_t MappingWizard::heldModifierMask() const noexcept {
    std::uint8_t mask = 0;
    for (std::size_t i = 0; i < workingProfile_.modifierButtons.size(); ++i)
        if (workingProfile_.modifierButtons[i] &&
            std::find(heldButtons_.begin(), heldButtons_.end(), *workingProfile_.modifierButtons[i]) != heldButtons_.end())
            mask |= static_cast<std::uint8_t>(1u << i);
    return mask;
}

bool MappingWizard::handleEvent(const WizardCaptureEvent& event, TimePoint now) {
    if (state_ != WizardState::WaitingForInput && state_ != WizardState::HoldingInput &&
        state_ != WizardState::WaitingForRelease && !(state_ == WizardState::Review && awaitingRelease())) {
        return false;
    }

    // Ignore events from any controller other than the selected target device.
    if (event.sourceDeviceId != targetDevice_.runtimeId) {
        return false;
    }

    if (event.control.kind == PhysicalControlKind::Button) {
        if (event.pressed) {
            if (std::find(heldButtons_.begin(), heldButtons_.end(), event.control.button) == heldButtons_.end())
                heldButtons_.push_back(event.control.button);
        } else std::erase(heldButtons_, event.control.button);
    }
    if (cancelHoldButton_) {
        if (tick(now)) return true;
        if (std::find(heldButtons_.begin(), heldButtons_.end(), *cancelHoldButton_) == heldButtons_.end()) {
            cancelHoldButton_.reset();
            cancelHoldStarted_.reset();
            lastStatusMessage_ = "Reserved for the in-game menu shortcut. Hold 2 seconds to cancel.";
            return false;
        }
    }
    if (!blockedChord_.empty()) {
        if (tick(now)) return true;
        const bool allHeld = std::all_of(blockedChord_.begin(), blockedChord_.end(), [&](auto button) {
            return std::find(heldButtons_.begin(), heldButtons_.end(), button) != heldButtons_.end();
        });
        const bool anyHeld = std::any_of(blockedChord_.begin(), blockedChord_.end(), [&](auto button) {
            return std::find(heldButtons_.begin(), heldButtons_.end(), button) != heldButtons_.end();
        });
        if (!anyHeld) {
            blockedChord_.clear();
            cancelHoldStarted_.reset();
            lastStatusMessage_ = "Hold an input for 2 seconds.";
        } else if (allHeld) {
            if (!cancelHoldStarted_) {
                cancelHoldStarted_ = now;
                lastStatusMessage_ = "Keep holding menu combination for 2 seconds to cancel.";
            }
        } else {
            cancelHoldStarted_.reset();
            lastStatusMessage_ = "Menu combination reserved. Release all buttons.";
        }
        return true;
    }
    if (state_ == WizardState::WaitingForInput || state_ == WizardState::HoldingInput) {
        for (const auto& chord : reservedChords_) {
            if (chord.size() > 1 && std::all_of(chord.begin(), chord.end(), [&](auto button) {
                return std::find(heldButtons_.begin(), heldButtons_.end(), button) != heldButtons_.end();
            })) {
                resetCapture();
                blockedChord_ = chord;
                cancelHoldButton_.reset();
                cancelHoldStarted_ = now;
                lastStatusMessage_ = "Keep holding menu combination for 2 seconds to cancel.";
                return true;
            }
        }
        if (targetDevice_.kind != ControllerKind::Keyboard &&
            event.control.kind == PhysicalControlKind::Button && event.pressed &&
            std::find(reservedButtons_.begin(), reservedButtons_.end(), event.control.button) != reservedButtons_.end()) {
            resetCapture();
            cancelHoldButton_ = event.control.button;
            cancelHoldStarted_ = now;
            lastStatusMessage_ = "Keep holding menu combination for 2 seconds to cancel.";
            return false;
        }
    }
    if (!modifierIndex(section_) && event.control.kind == PhysicalControlKind::Button &&
        workingProfile_.isModifierButton(event.control.button)) {
        if (state_ == WizardState::HoldingInput) {
            if (const auto action = currentAction(); action && action->isAnalog) return true;
            pendingModifierMask_ = heldModifierMask();
            holdStarted_ = now;
            lastStatusMessage_ = "Combination changed. Hold all inputs for 2 seconds.";
            return true;
        }
        if (!awaitingRelease()) return true;
    }
    const bool completedHold = tick(now);
    if (state_ == WizardState::HoldingInput) {
        const auto& candidate = *pendingReleaseControl_;
        const bool sameControl = candidate.kind == PhysicalControlKind::Button
            ? event.control == candidate
            : event.control.kind != PhysicalControlKind::Button && event.control.axis == candidate.axis;
        if (sameControl && ((candidate.kind == PhysicalControlKind::Button && !event.pressed) ||
            (candidate.kind != PhysicalControlKind::Button &&
                (event.control.kind != candidate.kind || event.axisMagnitude < kAxisCaptureThreshold)))) {
            resetCapture();
            lastStatusMessage_ = "Hold for the full 2 seconds. Try again.";
            return true;
        }
        return completedHold;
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

        // The configured single-button in-game hotkey cannot become a gameplay binding.
        if (event.control.kind == PhysicalControlKind::Button &&
            std::find(reservedButtons_.begin(), reservedButtons_.end(), event.control.button) != reservedButtons_.end()) {
            lastStatusMessage_ = targetDevice_.kind == ControllerKind::Keyboard && event.control.scancode() &&
                *event.control.scancode() != 41 && *event.control.scancode() != 58 && *event.control.scancode() != 59
                ? "Key is used by the other keyboard controller."
                : targetDevice_.kind == ControllerKind::Keyboard ? "Reserved for the menu or setup shortcuts."
                : "Reserved for the in-game menu shortcut.";
            return false;
        }

        const auto actionOpt = currentAction();
        if (!actionOpt.has_value()) {
            state_ = WizardState::Review;
            return true;
        }
        if (const auto modifier = modifierIndex(section_)) {
            if (event.control.kind != PhysicalControlKind::Button) {
                lastStatusMessage_ = "Choose one button for the modifier.";
                return false;
            }
            if (workingProfile_.modifierButtons[1 - *modifier] == event.control.button) {
                lastStatusMessage_ = "ALT1 and ALT2 must use different buttons.";
                return false;
            }
        }
        const auto modifiers = actionOpt->isAnalog || modifierIndex(section_) ? 0 : heldModifierMask();
        for (std::size_t i = 0; i < workingProfile_.modifierButtons.size(); ++i) {
            if ((modifiers & (1u << i)) &&
                std::find(reservedButtons_.begin(), reservedButtons_.end(), *workingProfile_.modifierButtons[i]) != reservedButtons_.end()) {
                lastStatusMessage_ = "Modifier is reserved for the in-game menu shortcut.";
                return false;
            }
        }

        // N64 C-buttons are digital actions commonly driven by a physical right stick.
        const bool cameraButton = actionOpt->id >= adapters::ActionId::CameraUp && actionOpt->id <= adapters::ActionId::CameraRight;
        if (section_ == MappingSection::Buttons && !cameraButton && event.control.kind != PhysicalControlKind::Button &&
            event.control.axis != PhysicalAxis::LeftTrigger && event.control.axis != PhysicalAxis::RightTrigger) {
            lastStatusMessage_ = "Configure stick movement in the analog section.";
            return false;
        }
        if (section_ != MappingSection::All && !modifierIndex(section_)) {
            const auto conflict = workingProfile_.findConflict(event.control, actionOpt->id, modifiers);
            if (conflict && analogComponent(*conflict) != analogComponent(actionOpt->id)) {
                // Ignore unused default bindings that are not actions on this console.
                const bool realAction = std::any_of(adapterActions_.begin(), adapterActions_.end(),
                    [&](const auto& action) { return action.id == *conflict; });
                if (realAction || (*conflict >= adapters::ActionId::AnalogUp && *conflict <= adapters::ActionId::AnalogRight)) {
                    lastStatusMessage_ = "Input used by the other section. Choose another input.";
                    return false;
                }
            }
        }

        // Select/Start are clicks: incidental stick motion must not steal an L3/R3 capture.
        if ((actionOpt->id == adapters::ActionId::Select || actionOpt->id == adapters::ActionId::Start ||
             actionOpt->id == adapters::ActionId::L3 || actionOpt->id == adapters::ActionId::R3) &&
            event.control.kind != PhysicalControlKind::Button) {
            lastStatusMessage_ = "Hold a button for 2 seconds (L3/R3 supported).";
            return false;
        }
        if (actionOpt->isAnalog && targetDevice_.kind != ControllerKind::Keyboard &&
            (event.control.kind == PhysicalControlKind::Button ||
             event.control.axis == PhysicalAxis::LeftTrigger || event.control.axis == PhysicalAxis::RightTrigger)) {
            lastStatusMessage_ = "Move an analog stick in the requested direction.";
            return false;
        }
        if (actionOpt->isAnalog && targetDevice_.kind != ControllerKind::Keyboard) {
            const bool vertical = actionOpt->id == adapters::ActionId::AnalogUp || actionOpt->id == adapters::ActionId::AnalogDown ||
                actionOpt->id == adapters::ActionId::RightAnalogUp || actionOpt->id == adapters::ActionId::RightAnalogDown;
            const bool verticalAxis = event.control.axis == PhysicalAxis::LeftY || event.control.axis == PhysicalAxis::RightY;
            if (vertical != verticalAxis) {
                lastStatusMessage_ = "Move the stick for " + actionOpt->displayName + ".";
                return false;
            }
        }
        if (section_ == MappingSection::Analog && actionOpt->isAnalog && targetDevice_.kind != ControllerKind::Keyboard) {
            using A = adapters::ActionId;
            const bool rightStick = actionOpt->id >= A::RightAnalogUp && actionOpt->id <= A::RightAnalogRight;
            const A first = rightStick ? A::RightAnalogUp : A::AnalogUp;
            const auto offset = static_cast<unsigned>(actionOpt->id) - static_cast<unsigned>(first);
            const auto up = workingProfile_.bindingFor(first);
            const auto left = workingProfile_.bindingFor(rightStick ? A::RightAnalogLeft : A::AnalogLeft);
            if ((offset == 1 && up && (event.control.axis != up->axis || event.control.kind == up->kind)) ||
                (offset == 3 && left && (event.control.axis != left->axis || event.control.kind == left->kind))) {
                lastStatusMessage_ = "Use the same stick in the opposite direction.";
                return false;
            }
            if (offset >= 2 && up) {
                const auto horizontal = up->axis == PhysicalAxis::LeftY ? PhysicalAxis::LeftX : PhysicalAxis::RightX;
                if (event.control.axis != horizontal) {
                    lastStatusMessage_ = "Use the same stick for all four directions.";
                    return false;
                }
            }
            const auto otherUp = workingProfile_.bindingFor(A::AnalogUp);
            if (rightStick && offset == 0 && otherUp && event.control.axis == otherUp->axis) {
                lastStatusMessage_ = "Use the other physical stick for the right stick.";
                return false;
            }
        }
        cancelHoldButton_.reset();
        cancelHoldStarted_.reset();
        pendingReleaseControl_ = event.control;
        pendingModifierMask_ = modifiers;
        pendingAxisReleased_ = false;
        holdStarted_ = now;
        state_ = WizardState::HoldingInput;
        lastClearedConflict_.reset();
        std::string label;
        for (std::size_t i = 0; i < workingProfile_.modifierButtons.size(); ++i)
            if (modifiers & (1u << i))
                label += PhysicalControl::fromButton(*workingProfile_.modifierButtons[i]).displayLabel(targetDevice_.controllerTypeKey) + " + ";
        lastStatusMessage_ = "Keep holding " + label + event.control.displayLabel(targetDevice_.controllerTypeKey) + " for 2 seconds";
        return true;
    }

    // Axis neutral belongs to the physical axis, regardless of its reported sign.
    // `pressed` uses the higher capture threshold, so it cannot identify neutral.
    if (!pendingReleaseControl_) return false;
    if (pendingReleaseControl_->kind == PhysicalControlKind::Button) {
        if (std::find(heldButtons_.begin(), heldButtons_.end(), pendingReleaseControl_->button) != heldButtons_.end())
            return completedHold;
    } else {
        if (event.control.kind != PhysicalControlKind::Button && event.control.axis == pendingReleaseControl_->axis)
            pendingAxisReleased_ = event.axisMagnitude <= kAxisReleaseThreshold;
        if (!pendingAxisReleased_) return completedHold;
    }
    if (heldModifierMask() & pendingModifierMask_) return completedHold;

    pendingReleaseControl_.reset();
    if (state_ != WizardState::Review) state_ = WizardState::WaitingForInput;
    lastStatusMessage_ = state_ == WizardState::Review ? "Review layout and confirm." : "Hold the next input for 2 seconds.";
    return true;
}

double MappingWizard::holdProgress(TimePoint now) const noexcept {
    if (cancelHoldStarted_) {
        return std::clamp(std::chrono::duration<double>(now - *cancelHoldStarted_).count() / kHoldSeconds, 0.0, 1.0);
    }
    if (awaitingRelease()) return 1.0;
    if (state_ != WizardState::HoldingInput) return 0.0;
    return std::clamp(std::chrono::duration<double>(now - holdStarted_).count() / kHoldSeconds, 0.0, 1.0);
}

bool MappingWizard::tick(TimePoint now) {
    if (cancelHoldStarted_) {
        if (std::chrono::duration<double>(now - *cancelHoldStarted_).count() < kHoldSeconds) return false;
        cancel();
        return true;
    }
    if (state_ != WizardState::HoldingInput || holdProgress(now) < 1.0) return false;
    const auto action = currentAction();
    if (!action || !pendingReleaseControl_) return false;
    const auto control = *pendingReleaseControl_;
    if (const auto modifier = modifierIndex(section_)) {
        workingProfile_.modifierButtons[*modifier] = control.button;
        advanceAfterStep();
        lastStatusMessage_ = "Modifier captured. Release the button to save.";
        return true;
    }
    lastClearedConflict_ = workingProfile_.findConflict(control, action->id, pendingModifierMask_);
    if (targetDevice_.kind == ControllerKind::Keyboard && lastClearedConflict_) {
        // A keyboard direction may drive both the D-pad and the left analog stick.
        using A = adapters::ActionId;
        constexpr A dpad[] {A::DPadUp, A::DPadDown, A::DPadLeft, A::DPadRight};
        constexpr A analog[] {A::AnalogUp, A::AnalogDown, A::AnalogLeft, A::AnalogRight};
        for (unsigned i = 0; i < 4; ++i)
            if ((action->id == dpad[i] && *lastClearedConflict_ == analog[i]) ||
                (action->id == analog[i] && *lastClearedConflict_ == dpad[i])) { lastClearedConflict_.reset(); break; }
    }
    if (lastClearedConflict_) workingProfile_.clearBinding(*lastClearedConflict_);
    workingProfile_.setBinding(action->id, control, pendingModifierMask_);
    advanceAfterStep();
    if (state_ != WizardState::Review) state_ = WizardState::WaitingForRelease;
    lastStatusMessage_ = "Mapped " + action->displayName + (control.kind == PhysicalControlKind::Button
        ? " - release before continuing" : " - return stick to center");
    return true;
}

void MappingWizard::resetCapture() {
    cancelHoldButton_.reset();
    cancelHoldStarted_.reset();
    if (state_ != WizardState::HoldingInput) return;
    pendingReleaseControl_.reset();
    state_ = WizardState::WaitingForInput;
    lastStatusMessage_ = "Hold an input for 2 seconds.";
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
        lastStatusMessage_ = "Hold an input for 2 seconds.";
        return true;
    }
    if (stepIndex_ == 0) {
        return false;
    }
    --stepIndex_;
    singleActionRetest_ = false;
    state_ = WizardState::WaitingForInput;
    lastStatusMessage_ = "Hold an input for 2 seconds.";
    return true;
}

bool MappingWizard::skipCurrent() {
    if (state_ != WizardState::WaitingForInput && state_ != WizardState::HoldingInput && state_ != WizardState::WaitingForRelease) {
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
    } else if (const auto modifier = modifierIndex(section_)) {
        workingProfile_.modifierButtons[*modifier].reset();
    } else {
        workingProfile_.clearBinding(actionOpt->id);
    }

    const bool releasePending = awaitingRelease();
    if (!releasePending) pendingReleaseControl_.reset();
    advanceAfterStep();
    if (releasePending && state_ != WizardState::Review) state_ = WizardState::WaitingForRelease;
    return true;
}

bool MappingWizard::clearCurrentOptional() {
    const auto actionOpt = currentAction();
    if (!actionOpt.has_value() || actionOpt->required) {
        return false;
    }
    if (const auto modifier = modifierIndex(section_)) workingProfile_.modifierButtons[*modifier].reset();
    else workingProfile_.clearBinding(actionOpt->id);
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

bool MappingWizard::readyToConfirm() {
    if (awaitingRelease()) { lastStatusMessage_ = "Release the last input before confirming."; return false; }
    if (state_ != WizardState::Review) {
        return false;
    }
    for (const auto& action : actions_) {
        if (action.required && !workingProfile_.bindingFor(action.id).has_value()) {
            lastStatusMessage_ = "Missing required mapping for " + action.displayName + ".";
            return false;
        }
    }
    if (section_ == MappingSection::Analog) {
        const bool rightIncluded = std::any_of(actions_.begin(), actions_.end(), [](const auto& action) {
            return action.id == adapters::ActionId::RightAnalogUp;
        });
        if (!workingProfile_.hasAnalogStickBindings(false) || (rightIncluded && !workingProfile_.hasAnalogStickBindings(true))) {
            const auto first = !workingProfile_.hasAnalogStickBindings(false) ? adapters::ActionId::AnalogUp : adapters::ActionId::RightAnalogUp;
            retestAction(first);
            singleActionRetest_ = false;
            lastStatusMessage_ = "Map all four directions on the same stick.";
            return false;
        }
    }
    return true;
}

bool MappingWizard::confirm() {
    if (!readyToConfirm()) return false;
    state_ = WizardState::Confirmed;
    lastStatusMessage_ = "Controller mapping saved.";
    return true;
}

void MappingWizard::cancel() {
    pendingReleaseControl_.reset();
    blockedChord_.clear();
    cancelHoldButton_.reset();
    cancelHoldStarted_.reset();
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
        lastStatusMessage_ = "Hold an input for 2 seconds.";
    } else {
        state_ = WizardState::Review;
        lastStatusMessage_ = "Review layout and confirm.";
    }
}

} // namespace retroblast::input
