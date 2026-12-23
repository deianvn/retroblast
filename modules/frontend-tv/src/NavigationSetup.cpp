#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/input/RemoteController.hpp"
#include <algorithm>

namespace retroblast::frontend {
const input::NavigationProfile* TvFrontendApp::navigationFor(const input::DeviceIdentity& device) const {
    const auto found = std::find_if(navigationProfiles_.begin(), navigationProfiles_.end(),
        [&](const auto& profile) { return profile.matches(device); });
    return found == navigationProfiles_.end() ? nullptr : &*found;
}

void TvFrontendApp::dispatchDeviceConnected(const input::DeviceIdentity& device) {
    if (!deviceRegistry_.isConnected(device.runtimeId)) deviceRegistry_.registerDevice(device);
    portAssigner_.onDeviceConnected(device);
    if (currentScreen_ == TvScreen::DisconnectPrompt && !portAssigner_.hasAnyReconnectPending()) popScreen();
    if (device.kind == input::ControllerKind::Gamepad && navigationPrompted_.insert(device.runtimeId).second && !navigationFor(device)) {
        pendingNavigation_.push_back(device.runtimeId);
        if (activeGame_ && (emulationHost_.state() == host::HostState::Running ||
            emulationHost_.state() == host::HostState::GameLoadedPaused)) controllerJoinPending_ = true;
    }
    startNextNavigationSetup();
    if (currentScreen_ == TvScreen::Playing) resumeGameplay();
}

void TvFrontendApp::dispatchDeviceDisconnected(input::DeviceRuntimeId id) {
    deviceRegistry_.unregisterDevice(id);
    navigationPrompted_.erase(id);
    std::erase(pendingNavigation_, id);
    const bool playerDisconnected = portAssigner_.onDeviceDisconnected(id);
    if (currentScreen_ == TvScreen::ControlsWizard && mappingWizard_.targetDevice().runtimeId == id) {
        mappingWizard_.cancel();
        popScreen();
        statusBanner_ = "CONTROLLER DISCONNECTED - MAPPING WAS NOT SAVED";
    }
    if (currentScreen_ == TvScreen::NavigationSetup && navigationController_ && navigationController_->runtimeId == id) {
        statusBanner_ = "CONTROLLER DISCONNECTED - NAVIGATION WAS NOT CHANGED";
        leaveNavigationSetup();
    }
    if (playerDisconnected && currentScreen_ == TvScreen::Playing) {
        emulationHost_.pause();
        platform_.setAudioPaused(true);
        saveActiveBatteryRam();
        pushScreen(TvScreen::DisconnectPrompt);
    }
}

void TvFrontendApp::startNextNavigationSetup() {
    if (currentScreen_ == TvScreen::NavigationSetup || isLoading()) return;
    while (!pendingNavigation_.empty()) {
        const auto id = pendingNavigation_.front();
        pendingNavigation_.erase(pendingNavigation_.begin());
        const auto device = deviceRegistry_.findIdentity(id);
        if (device && !navigationFor(*device)) { openNavigationSetup(id); return; }
    }
}

void TvFrontendApp::openNavigationSetup(input::DeviceRuntimeId id) {
    if (currentScreen_ == TvScreen::Playing) {
        emulationHost_.pause();
        platform_.setAudioPaused(true);
        saveActiveBatteryRam();
    }
    navigationController_.reset();
    const auto device = id == input::kTvRemoteController
        ? std::optional{input::tvRemoteController()} : deviceRegistry_.findIdentity(id);
    if (device && (device->kind == input::ControllerKind::Gamepad || device->kind == input::ControllerKind::TvRemote)) {
        navigationController_ = *device;
        navigationWizard_.begin(*device, id == input::kTvRemoteController ? input::DeviceLiveState{} : deviceRegistry_.stateOf(id));
    }
    pushScreen(TvScreen::NavigationSetup);
}

void TvFrontendApp::leaveNavigationSetup() {
    navigationController_.reset();
    popScreen();
    startNextNavigationSetup();
    if (currentScreen_ == TvScreen::NavigationSetup || isLoading()) return;
    if (controllerJoinPending_ && activeGame_) {
        controllerJoinPending_ = false;
        assignmentReturnsToPause_ = true;
        pauseMenuIndex_ = 0;
        setRootScreen(TvScreen::PauseMenu);
        pushScreen(TvScreen::AssignControllers);
        return;
    }
    if (currentScreen_ == TvScreen::Playing) {
        if (portAssigner_.hasAnyReconnectPending()) pushScreen(TvScreen::DisconnectPrompt);
        else resumeGameplay();
    }
}

void TvFrontendApp::finishNavigationSetup() {
    if (!navigationController_ || !navigationWizard_.completed()) return;
    auto updated = navigationProfiles_;
    const auto found = std::find_if(updated.begin(), updated.end(), [&](const auto& profile) { return profile.matches(*navigationController_); });
    if (found == updated.end()) updated.push_back(navigationWizard_.result());
    else *found = navigationWizard_.result();
    std::string error;
    if (!profileStore_->saveNavigationProfiles(updated, &error)) {
        statusBanner_ = "NAVIGATION SAVE FAILED: " + error;
        return;
    }
    navigationProfiles_ = std::move(updated);
    inputRouter_.setNavigationProfiles(navigationProfiles_);
    statusBanner_ = "NAVIGATION SAVED: OK, BACK AND MENU HOTKEY";
    leaveNavigationSetup();
}

void TvFrontendApp::handleNavigationSetupInput(const platform::PlatformUiEvent& ev) {
    // Captured controls never double as navigation while recording OK/Back.
    if (!ev.fromRemoteOrKeyboard) return;
    if (ev.command == platform::UiCommand::Back) leaveNavigationSetup();
    else if (ev.command == platform::UiCommand::Select && navigationController_ && navigationWizard_.completed()) finishNavigationSetup();
}

void TvFrontendApp::renderNavigationSetup(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "CONTROLLER NAVIGATION", 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "OK / BACK / D-PAD / MENU - SAVED PER CONTROLLER", 64, 90, 148, 163, 184);
    if (!navigationController_) {
        BitmapFont::drawTextCentered(g, "PRESS A BUTTON ON THE CONTROLLER", w / 2, h / 2, 45, 212, 191);
    } else {
        BitmapFont::drawText(g, navigationController_->displayName, 64, 154, 45, 212, 191);
        const char* steps[] {"OK", "BACK", "UP", "DOWN", "LEFT", "RIGHT", "MENU HOTKEY"};
        BitmapFont::drawTextCentered(g, std::string("HOLD ") + steps[std::clamp(navigationWizard_.step(),0,6)] + " FOR 2 SECONDS", w / 2, 264, 241, 245, 249);
        BitmapFont::drawTextCentered(g, navigationWizard_.status(), w / 2, 338, 148, 163, 184);
        g.setColor(49, 65, 85, 255);
        g.fillRect({w / 2 - 180, 376, 360, 10});
        g.setColor(45, 212, 191, 255);
        g.fillRect({w / 2 - 180, 376, static_cast<int>(360 * navigationWizard_.holdProgress()), 10});
        const bool remote = navigationController_->runtimeId == input::kTvRemoteController;
        BitmapFont::drawTextCentered(g, remote ? "HOLD ONE REMOTE BUTTON, THEN RELEASE. BACK MAY BE REUSED FOR MENU." :
            "HOLD ONE BUTTON OR A COMBINATION, THEN RELEASE", w / 2, 400, 148, 163, 184);
    }
    const bool remote = navigationController_ && navigationController_->runtimeId == input::kTvRemoteController;
    BitmapFont::drawText(g, remote ? "SHORT REMOTE BACK / KEYBOARD ESC: CANCEL" :
        "KEYBOARD ESC / REMOTE BACK: CANCEL", 64, h - 82, 148, 163, 184);
}
} // namespace retroblast::frontend
