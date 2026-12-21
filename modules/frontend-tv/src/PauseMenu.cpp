#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include <algorithm>

namespace retroblast::frontend {
namespace {
void drawPauseCard(kit2d::Graphics& g, const kit2d::Rect& rect, bool focused) {
    g.setColor(focused ? 22 : 27, focused ? 90 : 45, focused ? 96 : 66, 255);
    g.fillRect(rect);
    g.setColor(focused ? 45 : 49, focused ? 212 : 73, focused ? 191 : 98, 255);
    g.drawRect(rect);
    if (focused) g.drawRect({rect.x + 1, rect.y + 1, rect.width - 2, rect.height - 2});
}
}

std::vector<TvFrontendApp::PauseMenuEntry> TvFrontendApp::buildPauseMenuEntries() const {
    std::vector<PauseMenuEntry> entries {
        {PauseAction::Resume, "RESUME"}, {PauseAction::Save, "SAVE"},
        {PauseAction::Load, "LOAD"}, {PauseAction::Reset, "RESET"},
        {PauseAction::Cheats, "CHEATS"}
    };
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    using A = adapters::ActionId;
    constexpr A directions[] {A::DPadUp, A::DPadDown, A::DPadLeft, A::DPadRight};
    const bool supportsDpad = adapter && std::all_of(std::begin(directions), std::end(directions),
        [&](A direction) {
            const int id = adapter->retroPadIdForAction(direction);
            return id >= 0 && id < 16;
        });
    if (activeGame_ && supportsDpad) {
        for (const auto& port : portAssigner_.ports()) {
            if (!port.assignedDeviceId) continue;
            const auto device = deviceRegistry_.findIdentity(*port.assignedDeviceId);
            if (!device || !deviceRegistry_.isConnected(device->runtimeId) || device->kind != input::ControllerKind::Gamepad) continue;
            const auto* profile = profileMemory_.findConfigured(selectedConsole_, *device, activeGame_->identity.gameId);
            if (!profile || !profile->hasAnalogDpadBindings()) continue;
            entries.push_back({PauseAction::AnalogDpad,
                "P" + std::to_string(port.portIndex + 1) + " ANALOG FOR D-PAD: " + (profile->analogDpadEnabled ? "ON" : "OFF"),
                device->runtimeId});
        }
    }
    entries.push_back({PauseAction::Close, "CLOSE"});
    return entries;
}

void TvFrontendApp::setAnalogDpad(input::DeviceRuntimeId deviceId, std::optional<bool> enabled) {
    if (!activeGame_) return;
    const auto device = deviceRegistry_.findIdentity(deviceId);
    if (!device) return;
    const auto* configured = profileMemory_.findConfigured(selectedConsole_, *device, activeGame_->identity.gameId);
    if (!configured || !configured->hasAnalogDpadBindings()) return;
    auto profile = *configured;
    profile.analogDpadEnabled = enabled.value_or(!profile.analogDpadEnabled);
    // An individual preference must not switch another identical controller.
    profile.individualDeviceKey = device->individualDeviceKey;
    auto updated = profileMemory_;
    updated.upsert(std::move(profile));
    std::string error;
    if (!profileStore_->saveProfiles(updated.allProfiles(), &error)) {
        statusBanner_ = "CONTROLLER SAVE FAILED: " + error;
        return;
    }
    profileMemory_ = std::move(updated);
    statusBanner_ = "ANALOG D-PAD PREFERENCE SAVED";
}

void TvFrontendApp::handlePauseMenuInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    const auto entries = buildPauseMenuEntries();
    const int count = static_cast<int>(entries.size());
    pauseMenuIndex_ = std::clamp(pauseMenuIndex_, 0, count - 1);
    if (ev.command == UiCommand::Up) { pauseMenuIndex_ = (pauseMenuIndex_ + count - 1) % count; return; }
    if (ev.command == UiCommand::Down) { pauseMenuIndex_ = (pauseMenuIndex_ + 1) % count; return; }
    if (ev.command == UiCommand::Back) { resumeGameplay(); return; }
    const auto& entry = entries[static_cast<std::size_t>(pauseMenuIndex_)];
    if (entry.action == PauseAction::AnalogDpad) {
        if (ev.command == UiCommand::Select) setAnalogDpad(entry.deviceId, std::nullopt);
        else if (ev.command == UiCommand::Left) setAnalogDpad(entry.deviceId, false);
        else if (ev.command == UiCommand::Right) setAnalogDpad(entry.deviceId, true);
        return;
    }
    if (ev.command != UiCommand::Select) return;
    switch (entry.action) {
    case PauseAction::Resume: resumeGameplay(); break;
    case PauseAction::Save: saveHistoryEntry(); break;
    case PauseAction::Load: openLoadHistory(); break;
    case PauseAction::Reset:
        if (emulationHost_.reset()) { statusBanner_ = "GAME RESET"; resumeGameplay(); }
        else statusBanner_ = "GAME RESET FAILED";
        break;
    case PauseAction::Cheats: openCheatsFromCurrentContext(); break;
    case PauseAction::Close: exitGameToLibrary(); break;
    case PauseAction::AnalogDpad: break;
    }
}

void TvFrontendApp::renderPauseOverlay(kit2d::Graphics& g, int w, int h) {
    g.setColor(8, 15, 26, 200);
    g.fillRect({0, 0, w, h});
    const auto entries = buildPauseMenuEntries();
    const int visibleRows = std::min(static_cast<int>(entries.size()), std::max(1, (h - 160) / 52));
    const int panelW = std::min(entries.size() > 6 ? 660 : 460, w - 64);
    const int panelH = 104 + visibleRows * 52;
    const int panelX = (w - panelW) / 2, panelY = (h - panelH) / 2;
    drawPauseCard(g, {panelX, panelY, panelW, panelH}, false);
    BitmapFont::drawTextCentered(g, "PAUSED", w / 2, panelY + 24, 241, 245, 249);
    const int focusedIndex = std::clamp(pauseMenuIndex_, 0, static_cast<int>(entries.size()) - 1);
    const int first = (focusedIndex / visibleRows) * visibleRows;
    for (int i = first; i < std::min(static_cast<int>(entries.size()), first + visibleRows); ++i) {
        const int y = panelY + 76 + (i - first) * 52;
        drawPauseCard(g, {panelX + 28, y, panelW - 56, 44}, i == focusedIndex);
        BitmapFont::drawTextCentered(g, BitmapFont::fitText(entries[static_cast<std::size_t>(i)].label, panelW - 72),
            w / 2, y + 8, 241, 245, 249);
    }
}
} // namespace retroblast::frontend
