#include "retroblast/adapters/ConsoleGroups.hpp"
#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/platform/PlatformPaths.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include "retroblast/input/RemoteController.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace retroblast::frontend {
namespace {
constexpr const char* kConsoleMenu[] = { "ROMS", "CONFIGURE CONTROLLER", "VIDEO", "SETTINGS" };
void menuRow(kit2d::Graphics& g, int w, int y, const std::string& label,
    const std::string& value, bool selected, int rowHeight = 60) {
    g.setColor(selected ? 22 : 27, selected ? 90 : 45, selected ? 96 : 66, 255);
    g.fillRect({64, y, w - 128, rowHeight});
    g.setColor(selected ? 45 : 49, selected ? 212 : 73, selected ? 191 : 98, 255);
    g.drawRect({64, y, w - 128, rowHeight});
    const int valueWidth = value.empty() ? 0 : std::min((w - 172) / 3, BitmapFont::measureWidth(value) + 32);
    BitmapFont::drawText(g, BitmapFont::fitText(label, w - 172 - valueWidth), 86, y + (rowHeight - BitmapFont::kLineHeight) / 2, 241, 245, 249);
    BitmapFont::drawText(g, BitmapFont::fitText(value, valueWidth - 16), w - 86 - valueWidth + 16, y + (rowHeight - BitmapFont::kLineHeight) / 2, 45, 212, 191);
}
}

void TvFrontendApp::handleConsoleMenuInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    constexpr int count = static_cast<int>(std::size(kConsoleMenu));
    if (ev.command == UiCommand::Up) consoleMenuIndex_ = (consoleMenuIndex_ + count - 1) % count;
    if (ev.command == UiCommand::Down) consoleMenuIndex_ = (consoleMenuIndex_ + 1) % count;
    if (ev.command != UiCommand::Select) return;
    if (consoleMenuIndex_ == 3) {
        emulatorSettingsIndex_ = 0;
        pushScreen(TvScreen::EmulatorSettings);
        return;
    }
    if (!selectedCore()) {
        statusBanner_ = "CORE NOT INSTALLED FOR THIS CONSOLE"; return;
    }
    switch (consoleMenuIndex_) {
    case 0:
        gameListIndex_ = gameListScroll_ = 0;
        pushScreen(TvScreen::ConsoleGames);
        break;
    case 1: openControlsWizardFromCurrentContext(ev.fromRemoteOrKeyboard ? 0 : ev.sourceDeviceId); break;
    case 2: openVideoSettings(); break;
    }

}

void TvFrontendApp::renderConsoleMenu(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, adapters::consoleMenuName(selectedConsole_), 64, 42, 241, 245, 249);
    const auto* core = selectedCore();
    BitmapFont::drawText(g, core ? "CORE: " + core->displayName : "CORE NOT INSTALLED", 64, 90, 148, 163, 184);
    const auto layout = MenuListLayout::forHeight(h);
    for (int i = 0; i < static_cast<int>(std::size(kConsoleMenu)); ++i) {
        menuRow(g, w, layout.rowY(i), kConsoleMenu[i], "", consoleMenuIndex_ == i, layout.rowHeight);
    }
    BitmapFont::drawText(g, "UP/DOWN: SELECT   OK: OPEN   BACK: RETURN", 64, h - 86, 148, 163, 184);
}

void TvFrontendApp::handleEmulatorSettingsInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    const bool ps1 = selectedConsole_ == adapters::ConsoleId::PlayStation;
    const bool genesis = selectedConsole_ == adapters::ConsoleId::Genesis && registry_.findCore("clownmdemu");
    const int count = ps1 || genesis ? 2 : 1;
    if (ev.command == UiCommand::Up || ev.command == UiCommand::Down) {
        emulatorSettingsIndex_ = (emulatorSettingsIndex_ + (ev.command == UiCommand::Up ? count - 1 : 1)) % count;
        return;
    }
    if (ev.command != UiCommand::Left && ev.command != UiCommand::Right && ev.command != UiCommand::Menu && ev.command != UiCommand::Select) return;
    auto updated = *emulatorSettings_;
    if ((ps1 || genesis) && emulatorSettingsIndex_ == 1) {
        const std::vector<std::string> choices = ps1
            ? std::vector<std::string>{"auto", "mednafen_psx", "pcsx_rearmed"}
            : std::vector<std::string>{"auto", "clownmdemu", "ares_md"};
        int index = 0;
        const auto& preference = ps1 ? updated.ps1Core() : updated.genesisCore();
        for (int i = 0; i < 3; ++i) if (preference == choices[i]) index = i;
        index = ev.command == UiCommand::Menu ? 0 : (index + (ev.command == UiCommand::Left ? 2 : 1)) % 3;
        if (ps1) updated.setPs1Core(choices[index]);
        else updated.setGenesisCore(choices[index]);
        std::string error;
        if (!updated.save(&error)) { statusBanner_ = error; return; }
        *emulatorSettings_ = std::move(updated);
        gameListIndex_ = gameListScroll_ = 0;
        statusBanner_ = ps1 ? "PS1 CORE PREFERENCE SAVED" : "GENESIS CORE SAVED / CORE SAVES ARE SEPARATE";
        return;
    }
    if (ev.command == UiCommand::Select) return;
    const int value = ev.command == UiCommand::Menu ? storage::EmulatorSettings::kDefaultSaveLimit :
        updated.saveLimit(selectedConsole_) + (ev.command == UiCommand::Left ? -1 : 1);
    updated.setSaveLimit(selectedConsole_, value);
    if (adapters::isGameBoyFamily(selectedConsole_))
        for (const auto console : adapters::kGameBoyConsoles) updated.setSaveLimit(console, value);
    std::string error;
    if (!updated.save(&error)) { statusBanner_ = "SETTINGS SAVE FAILED: " + error; return; }
    *emulatorSettings_ = std::move(updated);
    const auto consoles = adapters::isGameBoyFamily(selectedConsole_)
        ? std::vector<adapters::ConsoleId>(adapters::kGameBoyConsoles.begin(), adapters::kGameBoyConsoles.end())
        : std::vector<adapters::ConsoleId>{selectedConsole_};
    for (const auto console : consoles) {
        const auto* core = selectedCore();
        if (!savesForCore(core ? core->coreId : std::string{}).pruneConsoleSaveStates(console, emulatorSettings_->saveLimit(console), &error)) {
            statusBanner_ = error; return;
        }
    }
    statusBanner_ = "SAVE HISTORY LIMIT SAVED FOR " + std::string(adapters::consoleMenuName(selectedConsole_));
}

void TvFrontendApp::setHideVirtualControllers(bool hide) {
    auto updated = *emulatorSettings_;
    updated.setHideVirtualControllers(hide);
    std::string error;
    if (!updated.save(&error)) { statusBanner_ = "SETTINGS SAVE FAILED: " + error; return; }
    *emulatorSettings_ = std::move(updated);
    platform_.setHideVirtualControllers(hide);
    statusBanner_ = hide ? "VIRTUAL CONTROLLERS HIDDEN" : "VIRTUAL CONTROLLERS SHOWN";
}

void TvFrontendApp::handleGlobalSettingsInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    const int count = platform::TvPlatform::supportsExclusiveUsbControllers() ? 2 : 1;
    if (ev.command == UiCommand::Up || ev.command == UiCommand::Down) {
        globalSettingsIndex_ = (globalSettingsIndex_ + 1) % count;
        return;
    }
    if (globalSettingsIndex_ == 1) {
        if (ev.command == UiCommand::Select) {
            usbControllerIndex_ = 0;
            pushScreen(TvScreen::UsbControllers);
        }
        return;
    }
    if (ev.command == UiCommand::Left || ev.command == UiCommand::Right ||
        ev.command == UiCommand::Select || ev.command == UiCommand::Menu) {
        setHideVirtualControllers(ev.command == UiCommand::Menu || !emulatorSettings_->hideVirtualControllers());
    }
}

void TvFrontendApp::renderGlobalSettings(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "SETTINGS", 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "GLOBAL SETTINGS FOR ALL CONSOLES", 64, 90, 148, 163, 184);
    const auto layout = MenuListLayout::forHeight(h);
    menuRow(g, w, layout.rowY(0), "HIDE VIRTUAL CONTROLLERS",
        emulatorSettings_->hideVirtualControllers() ? "ON" : "OFF", globalSettingsIndex_ == 0, layout.rowHeight);
    if (platform::TvPlatform::supportsExclusiveUsbControllers())
        menuRow(g, w, layout.rowY(1), "EXCLUSIVE USB CONTROLLERS", "", globalSettingsIndex_ == 1, layout.rowHeight);
    BitmapFont::drawText(g, "LEFT/RIGHT/OK: CHANGE  MENU: RESET  BACK: RETURN", 64, h - 82, 148, 163, 184);
}

void TvFrontendApp::handleUsbControllersInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    const auto devices = platform_.usbControllerDevices();
    if (devices.empty()) return;
    const auto count = static_cast<int>(devices.size());
    usbControllerIndex_ = std::clamp(usbControllerIndex_, 0, count - 1);
    if (ev.command == UiCommand::Up) usbControllerIndex_ = (usbControllerIndex_ + count - 1) % count;
    if (ev.command == UiCommand::Down) usbControllerIndex_ = (usbControllerIndex_ + 1) % count;
    if (ev.command == UiCommand::Select) {
        const auto& device = devices[static_cast<std::size_t>(usbControllerIndex_)];
        if (!device.supported) { statusBanner_ = device.status; return; }
        platform_.toggleUsbController(device.path);
    }
}

void TvFrontendApp::renderUsbControllers(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "EXCLUSIVE USB CONTROLLERS", 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "DIRECT INPUT WHILE RETROBLAST IS ACTIVE", 64, 88, 148, 163, 184);
    const auto devices = platform_.usbControllerDevices();
    if (devices.empty()) {
        BitmapFont::drawParagraph(g, "CONNECT A USB HID CONTROLLER. ANDROID USB PERMISSION IS REQUESTED AUTOMATICALLY.",
            64, 156, w - 128, 3, 148, 163, 184);
    } else {
        usbControllerIndex_ = std::clamp(usbControllerIndex_, 0, static_cast<int>(devices.size()) - 1);
        const auto layout = MenuListLayout::forHeight(h, 132, 170, 88, 12);
        const int first = layout.pageStart(usbControllerIndex_);
        for (int i = first; i < std::min(static_cast<int>(devices.size()), first + layout.visibleRows); ++i) {
            const auto& device = devices[static_cast<std::size_t>(i)];
            const int y = layout.rowY(i - first);
            menuRow(g, w, y, "", "", usbControllerIndex_ == i, layout.rowHeight);
            BitmapFont::drawText(g, BitmapFont::fitText(device.name, w - 172), 86, y + 12, 241, 245, 249);
            BitmapFont::drawText(g, BitmapFont::fitText(device.status, w - 172), 86, y + 52, 148, 163, 184);
        }
    }
    BitmapFont::drawParagraph(g, "OK: SWITCH MODE / RETRY PERMISSION. NORMAL MODE RESTORES ANDROID SHORTCUTS. BACK: RETURN.",
        64, h - 150, w - 128, 2, 148, 163, 184);
}

void TvFrontendApp::renderEmulatorSettings(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, std::string(adapters::consoleMenuName(selectedConsole_)) + " / SETTINGS", 64, 42, 241, 245, 249);
    const auto layout = MenuListLayout::forHeight(h);
    menuRow(g, w, layout.rowY(0), "SAVE HISTORY LIMIT (PER GAME)",
        std::to_string(emulatorSettings_->saveLimit(selectedConsole_)), emulatorSettingsIndex_ == 0, layout.rowHeight);
    if (selectedConsole_ == adapters::ConsoleId::PlayStation) {
        const auto& preference = emulatorSettings_->ps1Core();
        const std::string name = preference == "auto" ? "AUTO" : preference == "mednafen_psx" ? "BEETLE PSX" : "PCSX-REARMED";
        menuRow(g, w, layout.rowY(1), "PS1 CORE", name, emulatorSettingsIndex_ == 1, layout.rowHeight);
        BitmapFont::drawParagraph(g, "AUTO: BEETLE WITH LOCAL BIOS; PCSX FOR HLE OR LOWER-END ANDROID. SAVE STATES REQUIRE THEIR ORIGINAL CORE.", 64, 374, w - 128, 3, 148, 163, 184);
    } else if (selectedConsole_ == adapters::ConsoleId::Genesis && registry_.findCore("clownmdemu")) {
        const auto& preference = emulatorSettings_->genesisCore();
        const std::string name = preference == "auto" ? "AUTO (CLOWNMDEMU)" :
            preference == "clownmdemu" ? "CLOWNMDEMU" : "ARES MEGA DRIVE";
        menuRow(g, w, layout.rowY(1), "GENESIS CORE", name, emulatorSettingsIndex_ == 1, layout.rowHeight);
        BitmapFont::drawParagraph(g, "PRIVATE PROTOTYPE. EACH CORE HAS SEPARATE SAVES. EXISTING ARES PROGRESS IS NOT CONVERTED OR OVERWRITTEN.", 64, 374, w - 128, 3, 148, 163, 184);
    }
    BitmapFont::drawText(g, "LEFT/RIGHT: LIMIT  MENU: RESET  BACK: RETURN", 64, h - 82, 148, 163, 184);
}

void TvFrontendApp::dispatchControllerEvent(const input::WizardCaptureEvent& event) {
    if (currentScreen_ == TvScreen::NavigationSetup) {
        // A newly connected pad can interrupt mapping; keep observing the old pad's release.
        if (mappingWizard_.awaitingRelease() && event.sourceDeviceId == mappingWizard_.targetDevice().runtimeId &&
            std::find(screenStack_.begin(), screenStack_.end(), TvScreen::ControlsWizard) != screenStack_.end()) {
            mappingWizard_.handleEvent(event);
        }
        if (!navigationController_ && event.pressed && event.control.kind == input::PhysicalControlKind::Button) {
            const auto device = event.sourceDeviceId == input::kTvRemoteController
                ? std::optional{input::tvRemoteController()} : deviceRegistry_.findIdentity(event.sourceDeviceId);
            if (device && (device->kind == input::ControllerKind::Gamepad || device->kind == input::ControllerKind::TvRemote)) {
                navigationController_ = *device;
                navigationWizard_.begin(*device, device->runtimeId == input::kTvRemoteController ?
                    input::DeviceLiveState{} : deviceRegistry_.stateOf(device->runtimeId));
            }
            if (event.sourceDeviceId != input::kTvRemoteController) return;
        }
        if (navigationController_) {
            const bool remote = navigationController_->runtimeId == input::kTvRemoteController;
            const bool back = event.control == input::remoteKeyControl(input::RemoteKey::Back) ||
                event.control == input::remoteKeyControl(input::RemoteKey::Escape);
            if (remote && event.sourceDeviceId == input::kTvRemoteController && back &&
                !event.pressed && navigationWizard_.holdProgress() < 1.0) {
                leaveNavigationSetup();
                return;
            }
            navigationWizard_.handleEvent(event, remote ? platform_.remoteNavigationState() :
                deviceRegistry_.stateOf(navigationController_->runtimeId));
            if (navigationWizard_.completed()) finishNavigationSetup();
        }
    } else if (currentScreen_ == TvScreen::ControlsWizard) {
        if (event.sourceDeviceId != mappingWizard_.targetDevice().runtimeId) return;
        mappingWizard_.handleEvent(event);
        finishControlsMappingIfReady();
    }
}

const adapters::CoreDescriptor* TvFrontendApp::selectedCore() const {
    if (selectedConsole_ == adapters::ConsoleId::Genesis && registry_.findCore("clownmdemu")) {
        const auto& preference = emulatorSettings_->genesisCore();
        if (preference != "auto") return registry_.findCore(preference);
    }
    if (selectedConsole_ != adapters::ConsoleId::PlayStation) return registry_.defaultCoreForConsole(selectedConsole_);
    const auto& preference = emulatorSettings_->ps1Core();
    if (preference != "auto") return registry_.findCore(preference);
    bool bios = false;
    std::error_code ec;
    for (const auto* name : {"scph5500.bin", "scph5501.bin", "scph5502.bin"})
        if (std::filesystem::file_size(storageLayout_.biosDir() / name, ec) == 512 * 1024 && !ec) bios = true;
    bool fastDevice = true;
#ifdef __ANDROID__
    fastDevice = kit2d::systemMemoryMB() >= 4096 && kit2d::logicalCpuCount() >= 6;
#endif
    return registry_.findCore(bios && fastDevice ? "mednafen_psx" : "pcsx_rearmed");
}

bool TvFrontendApp::loadSelectedCore(const adapters::CoreDescriptor& core) {
    if (isLoading()) return false;
    if (activeCoreId_ == core.coreId && emulationHost_.state() != host::HostState::Idle) return true;
    const auto result = openCoreForLaunch(core, false);
    if (!result.error.empty()) { statusBanner_ = result.error; return false; }
    applyCoreLoad(result);
    return true;
}

std::vector<host::CoreOptionInfo> TvFrontendApp::videoOptions() const {
    auto options = emulationHost_.coreOptionDefinitions();
    // Category-less legacy cores expose all options. Categorized cores retain video,
    // graphics, system and accuracy options; audio/input/DIP switches have no video role.
    std::erase_if(options, [](const auto& option) {
        return option.category == "audio" || option.category == "input" || option.category == "dip_switch";
    });
    std::stable_partition(options.begin(), options.end(), [](const auto& option) {
        return option.category == "video" || option.category == "graphics";
    });
    return options;
}

void TvFrontendApp::openVideoSettings() {
    const auto* core = selectedCore();
    if (!core || !loadSelectedCore(*core)) return;
    videoSettingsIndex_ = 0;
    pushScreen(TvScreen::VideoSettings);
}

void TvFrontendApp::saveVideoSettings() {
    std::ostringstream out;
    out << std::quoted("_frontend.aspect") << ' ' << std::quoted(std::to_string(aspectMode_)) << '\n'
        << std::quoted("_frontend.integer") << ' ' << std::quoted(integerScaling_ ? "1" : "0") << '\n'
        << std::quoted("_frontend.linear") << ' ' << std::quoted(linearFiltering_ ? "1" : "0") << '\n';
    for (const auto& option : emulationHost_.coreOptionDefinitions()) {
        out << std::quoted(option.key) << ' ' << std::quoted(option.currentValue) << '\n';
    }
    std::string err;
    const std::vector<std::string> cores = adapters::isGameBoyFamily(selectedConsole_)
        ? std::vector<std::string>{"mgba", "mgba-gb", "mgba-gbc"} : std::vector<std::string>{activeCoreId_};
    for (const auto& core : cores)
        if (!storage::writeTextAtomic(storageLayout_.profilesDir() / ("video_" + core + ".rbcfg"), out.str(), &err)) {
            statusBanner_ = "VIDEO SETTINGS SAVE FAILED: " + err; return;
        }
}

void TvFrontendApp::handleVideoSettingsInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    auto options = videoOptions();
    const int count = 3 + static_cast<int>(options.size());
    videoSettingsIndex_ = std::clamp(videoSettingsIndex_, 0, count - 1);
    if (ev.command == UiCommand::Up) videoSettingsIndex_ = (videoSettingsIndex_ + count - 1) % count;
    if (ev.command == UiCommand::Down) videoSettingsIndex_ = (videoSettingsIndex_ + 1) % count;
    if (ev.command != UiCommand::Select && ev.command != UiCommand::Left && ev.command != UiCommand::Right) return;
    const int delta = ev.command == UiCommand::Left ? -1 : 1;
    if (videoSettingsIndex_ == 0) aspectMode_ = (aspectMode_ + delta + 3) % 3;
    else if (videoSettingsIndex_ == 1) integerScaling_ = !integerScaling_;
    else if (videoSettingsIndex_ == 2) {
        linearFiltering_ = !linearFiltering_;
        platform_.setVideoFiltering(linearFiltering_);
    } else {
        const auto& option = options[static_cast<std::size_t>(videoSettingsIndex_ - 3)];
        if (option.values.empty()) return;
        auto it = std::find_if(option.values.begin(), option.values.end(), [&](const auto& value) {
            return value.first == option.currentValue;
        });
        const int cur = it == option.values.end() ? 0 : static_cast<int>(it - option.values.begin());
        const int size = static_cast<int>(option.values.size());
        emulationHost_.setCoreOption(option.key, option.values[static_cast<std::size_t>((cur + delta + size) % size)].first);
        statusBanner_ = "SETTING SAVED - SOME OPTIONS APPLY WHEN THE GAME IS NEXT LOADED";
    }
    saveVideoSettings();
}

void TvFrontendApp::renderVideoSettings(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "VIDEO / " + activeCoreId_, 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "DISPLAY AND GRAPHICS OPTIONS FOR THIS CORE", 64, 88, 148, 163, 184);
    const auto options = videoOptions();
    const int count = 3 + static_cast<int>(options.size());
    const auto layout = MenuListLayout::forHeight(h, 132, 180);
    const int first = layout.pageStart(videoSettingsIndex_);
    for (int i = first; i < std::min(count, first + layout.visibleRows); ++i) {
        std::string label, value;
        if (i == 0) { label = "ASPECT RATIO"; value = aspectMode_ == 0 ? "CORE" : (aspectMode_ == 1 ? "4:3" : "FILL SCREEN"); }
        else if (i == 1) { label = "INTEGER SCALING"; value = integerScaling_ ? "ON" : "OFF"; }
        else if (i == 2) { label = "TEXTURE FILTER"; value = linearFiltering_ ? "LINEAR" : "NEAREST"; }
        else {
            const auto& option = options[static_cast<std::size_t>(i - 3)];
            label = (option.category.empty() ? "" : option.category + ": ") + option.label;
            value = option.currentValue;
            for (const auto& choice : option.values) if (choice.first == value) { value = choice.second; break; }
        }
        menuRow(g, w, layout.rowY(i - first), label, value, videoSettingsIndex_ == i, layout.rowHeight);
    }
    if (videoSettingsIndex_ >= 3 && videoSettingsIndex_ - 3 < static_cast<int>(options.size())) {
        BitmapFont::drawParagraph(g, options[static_cast<std::size_t>(videoSettingsIndex_ - 3)].description, 64, h - 166, w - 128, 2, 148, 163, 184);
    }
    BitmapFont::drawText(g, "UP/DOWN: SELECT  LEFT/RIGHT: EDIT  BACK: RETURN", 64, h - 82, 148, 163, 184);
}
} // namespace retroblast::frontend
