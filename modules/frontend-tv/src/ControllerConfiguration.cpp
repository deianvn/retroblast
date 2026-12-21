#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/ControllerDiagram.hpp"
#include <algorithm>

namespace retroblast::frontend {
void TvFrontendApp::handleControllerSetupInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (setupController_ && !ev.fromRemoteOrKeyboard && ev.sourceDeviceId != setupController_->runtimeId) return;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    if (!setupController_) {
        if (ev.command == UiCommand::Select && !ev.fromRemoteOrKeyboard) {
            const auto device = deviceRegistry_.findIdentity(ev.sourceDeviceId);
            if (device && device->kind == input::ControllerKind::Gamepad) setupController_ = *device;
        }
        return;
    }
    if (ev.command == UiCommand::Up || ev.command == UiCommand::Down) controllerSetupSection_ = 1 - controllerSetupSection_;
    if (ev.command == UiCommand::Left) controllerSetupSection_ = 0;
    if (ev.command == UiCommand::Right) controllerSetupSection_ = 1;
    if (ev.command == UiCommand::Select)
        beginControllerSection(controllerSetupSection_ == 0 ? input::MappingSection::Buttons : input::MappingSection::Analog);
}

void TvFrontendApp::beginControllerSection(input::MappingSection section) {
    if (!setupController_) return;
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    const auto device = deviceRegistry_.findIdentity(setupController_->runtimeId);
    if (!adapter || !device) { setupController_.reset(); statusBanner_ = "CONTROLLER DISCONNECTED"; return; }
    const auto existing = profileMemory_.resolve(selectedConsole_, *device);
    const auto* navigation = navigationFor(*device);
    std::vector<input::PhysicalButton> reserved;
    auto shortcut = navigation && !navigation->menuShortcut.empty() ? navigation->menuShortcut : existing.menuShortcut;
    std::vector<std::vector<input::PhysicalButton>> chords;
    if (shortcut.size() == 1) reserved.push_back(shortcut.front());
    else if (!shortcut.empty()) chords.push_back(std::move(shortcut));
    else {
        reserved.push_back(existing.pauseButton);
        if (existing.allowStartSelectPauseChord) chords.push_back({input::PhysicalButton::Back, input::PhysicalButton::Start});
    }
    controllerSetupSection_ = section == input::MappingSection::Analog ? 1 : 0;
    mappingWizard_.begin(*adapter, *device, existing, true, false, std::move(reserved), std::move(chords), section);
    pushScreen(TvScreen::ControlsWizard);
    statusBanner_.clear();
}

void TvFrontendApp::renderControllerSetup(kit2d::Graphics& g, int w, int h) {
    renderControllerConfiguration(g, w, h, false);
}
void TvFrontendApp::renderControlsWizard(kit2d::Graphics& g, int w, int h) {
    renderControllerConfiguration(g, w, h, true);
}

void TvFrontendApp::renderControllerConfiguration(kit2d::Graphics& g, int w, int h, bool recording) {
    BitmapFont::drawText(g, std::string(adapters::consoleDisplayName(selectedConsole_)) + " / CONFIGURE CONTROLLER", 64, 32, 241, 245, 249);
    if (!setupController_) {
        BitmapFont::drawTextCentered(g, "PRESS OK ON THE CONTROLLER TO CONFIGURE", w / 2, h / 2, 45, 212, 191);
        return;
    }
    BitmapFont::drawText(g, setupController_->displayName, 64, 76, 148, 163, 184);
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    if (!adapter) return;
    const int gap = 16, top = 128;
    const int panelH = (h - top - 88 - gap) / 2;
    const int imageW = std::min(440, (w - 192) * 2 / 5);
    const int textX = 88 + imageW + 32, textW = w - textX - 88;
    const auto action = recording ? mappingWizard_.currentAction() : std::nullopt;
    const auto highlight = action ? std::optional<adapters::ActionId>(action->id) : std::nullopt;
    const bool review = recording && mappingWizard_.state() == input::WizardState::Review;
    for (int section = 0; section < 2; ++section) {
        const int y = top + section * (panelH + gap);
        const bool active = controllerSetupSection_ == section;
        const bool capturing = recording && active;
        g.setColor(active ? 22 : 27, active ? 90 : 45, active ? 96 : 66, 255);
        g.fillRect({64, y, w - 128, panelH});
        g.setColor(active ? 45 : 49, active ? 212 : 73, active ? 191 : 98, 255);
        g.drawRect({64, y, w - 128, panelH});
        BitmapFont::drawText(g, section == 0 ? "BUTTONS" : (adapter->profile().analogStickCount == 2 ? "ANALOG / TWO STICKS" : "ANALOG / ONE STICK"),
            88, y + 14, 241, 245, 249);
        const kit2d::Rect image {88, y + 56, imageW, panelH - 74};
        if (section == 0) ControllerDiagram::drawController(g, image, *adapter, capturing ? highlight : std::nullopt);
        else ControllerDiagram::drawAnalogSticks(g, image, adapter->profile().analogStickCount, capturing ? highlight : std::nullopt);
        if (!capturing) {
            BitmapFont::drawText(g, section == 0 ? "OK: CONFIGURE BUTTONS" : (adapter->profile().analogStickCount == 1 ? "OK: CONFIGURE STICK" : "OK: CONFIGURE STICKS"), textX, y + 66, 241, 245, 249);
            BitmapFont::drawParagraph(g, section == 0 ? "D-PAD, ACTIONS, SELECT AND START" : "MOVE EACH DIRECTION AND HOLD FOR 2 SECONDS",
                textX, y + 110, textW, 2, 148, 163, 184);
            continue;
        }
        if (review && !mappingWizard_.awaitingRelease()) {
            BitmapFont::drawParagraph(g, controlsConfirmationLabel(), textX, y + 62, textW, 2, 45, 212, 191);
            if (section == 0 && adapter->profile().id == adapters::ConsoleId::Nes)
                BitmapFont::drawText(g, std::string("TURBO: ") + input::turboSpeedLabel(mappingWizard_.workingProfile().turboSpeed),
                    textX, y + 138, 148, 163, 184);
        } else {
            BitmapFont::drawText(g, BitmapFont::fitText(action ? action->displayName : "RELEASE THE LAST INPUT", textW), textX, y + 62, 241, 245, 249);
            const auto step = std::min(mappingWizard_.currentStepIndex() + 1, mappingWizard_.totalSteps());
            BitmapFont::drawText(g, "STEP " + std::to_string(step) + "/" + std::to_string(mappingWizard_.totalSteps()) + "  HOLD 2S",
                textX, y + 102, 148, 163, 184);
            g.setColor(49, 73, 98, 255);
            g.fillRect({textX, y + 146, textW, 10});
            g.setColor(45, 212, 191, 255);
            g.fillRect({textX, y + 146, static_cast<int>(textW * mappingWizard_.holdProgress()), 10});
        }
        BitmapFont::drawParagraph(g, mappingWizard_.lastStatusMessage(), textX, y + 170, textW, 2, 148, 163, 184);
    }
    const auto footer = recording ? "ESC: CANCEL  KEYBOARD LEFT/RIGHT: BACK/SKIP" : "UP/DOWN: SECTION  OK: CONFIGURE  BACK: RETURN";
    BitmapFont::drawText(g, BitmapFont::fitText(footer, w - 128), 64, h - 82, 148, 163, 184);
}
}
