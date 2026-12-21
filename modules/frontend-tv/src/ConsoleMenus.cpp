#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/platform/PlatformPaths.hpp"
#include "retroblast/storage/AtomicFile.hpp"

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
        pushScreen(TvScreen::EmulatorSettings);
        return;
    }
    if (!registry_.defaultCoreForConsole(selectedConsole_)) {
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
    BitmapFont::drawText(g, adapters::consoleDisplayName(selectedConsole_), 64, 42, 241, 245, 249);
    const auto* core = registry_.defaultCoreForConsole(selectedConsole_);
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
    if (ev.command != UiCommand::Left && ev.command != UiCommand::Right && ev.command != UiCommand::Menu) return;
    auto updated = *emulatorSettings_;
    const int value = ev.command == UiCommand::Menu ? storage::EmulatorSettings::kDefaultSaveLimit :
        updated.saveLimit(selectedConsole_) + (ev.command == UiCommand::Left ? -1 : 1);
    updated.setSaveLimit(selectedConsole_, value);
    std::string error;
    if (!updated.save(&error)) { statusBanner_ = "SETTINGS SAVE FAILED: " + error; return; }
    *emulatorSettings_ = std::move(updated);
    if (!saveManager_->pruneConsoleSaveStates(selectedConsole_, emulatorSettings_->saveLimit(selectedConsole_), &error)) {
        statusBanner_ = error;
    } else statusBanner_ = "SAVE HISTORY LIMIT SAVED FOR " + std::string(adapters::consoleDisplayName(selectedConsole_));
}

void TvFrontendApp::renderEmulatorSettings(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, std::string(adapters::consoleDisplayName(selectedConsole_)) + " / SETTINGS", 64, 42, 241, 245, 249);
    menuRow(g, w, 144, "SAVE HISTORY LIMIT (PER GAME)", std::to_string(emulatorSettings_->saveLimit(selectedConsole_)), true);
    BitmapFont::drawText(g, "DEFAULT: 20. OLDEST SAVES ROTATE OUT.", 64, 218, 148, 163, 184);
    BitmapFont::drawText(g, "SAVE AND LOAD CREATE NEW HISTORY ENTRIES.", 64, 252, 148, 163, 184);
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
            const auto device = deviceRegistry_.findIdentity(event.sourceDeviceId);
            if (device && device->kind == input::ControllerKind::Gamepad) {
                navigationController_ = *device;
                navigationWizard_.begin(*device, deviceRegistry_.stateOf(device->runtimeId));
            }
            return;
        }
        if (navigationController_) {
            navigationWizard_.handleEvent(event, deviceRegistry_.stateOf(navigationController_->runtimeId));
            if (navigationWizard_.completed()) finishNavigationSetup();
        }
    } else if (currentScreen_ == TvScreen::ControlsWizard) {
        if (event.sourceDeviceId != mappingWizard_.targetDevice().runtimeId) return;
        if (mappingWizard_.state() == input::WizardState::Review && event.pressed &&
            event.control.kind == input::PhysicalControlKind::Button) {
            const auto select = mappingWizard_.workingProfile().bindingFor(adapters::ActionId::Select);
            const auto* navigation = navigationFor(mappingWizard_.targetDevice());
            const auto ok = navigation ? navigation->ok : input::PhysicalButton::South;
            if (event.control.button == ok || (select && event.control == *select)) {
                mappingReviewHandled_ = true;
                confirmControlsMapping();
                return;
            }
        }
        mappingWizard_.handleEvent(event);
    }
}

bool TvFrontendApp::loadSelectedCore(const adapters::CoreDescriptor& core) {
    if (activeCoreId_ == core.coreId && emulationHost_.state() != host::HostState::Idle) return true;
    const auto* adapter = registry_.findAdapter(core.console);
    if (!adapter) return false;
    std::string err;
    std::unique_ptr<host::CoreBackend> backend;
#if defined(RETROBLAST_HAS_STATIC_FCEUMM)
    if (core.coreId == "fceumm") backend = host::StaticCoreBackend::createStaticFceumm(&err);
#endif
    if (!backend) backend = host::DynamicLibraryCoreBackend::load(
        platform::resolveBundledCorePath(core, core.console == adapters::ConsoleId::Nes ? options_.corePathOverride : std::filesystem::path{}).string(), &err);
    if (!backend && options_.headlessFrames > 0 && core.console == adapters::ConsoleId::Nes) backend = host::MockNesCore::create();
    if (!backend) { statusBanner_ = "CORE LOAD FAILED: " + err; return false; }
    savedCoreOptions_.clear();
    aspectMode_ = 0;
    integerScaling_ = linearFiltering_ = false;
    std::string text;
    if (storage::readFileText(storageLayout_.profilesDir() / ("video_" + core.coreId + ".rbcfg"), text)) {
        std::istringstream in(text);
        std::string key, value;
        while (in >> std::quoted(key) >> std::quoted(value)) {
            if (key == "_frontend.aspect") aspectMode_ = value == "1" ? 1 : (value == "2" ? 2 : 0);
            else if (key == "_frontend.integer") integerScaling_ = value == "1";
            else if (key == "_frontend.linear") linearFiltering_ = value == "1";
            else savedCoreOptions_.push_back({ key, value });
        }
    }
    host::HostConfig config;
    config.fileSystem = &fileSystem_;
    config.systemDirectory = storageLayout_.biosDir().string();
    config.saveDirectory = storageLayout_.batterySavesDir(core.console).string();
    config.optionOverrides = savedCoreOptions_;
    if (!emulationHost_.loadCore(std::move(backend), *adapter, core, config, &err)) {
        statusBanner_ = "CORE INIT FAILED: " + err; return false;
    }
    activeCoreId_ = core.coreId;
    platform_.setVideoFiltering(linearFiltering_);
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
    const auto* core = registry_.defaultCoreForConsole(selectedConsole_);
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
    if (!storage::writeTextAtomic(storageLayout_.profilesDir() / ("video_" + activeCoreId_ + ".rbcfg"), out.str(), &err)) {
        statusBanner_ = "VIDEO SETTINGS SAVE FAILED: " + err;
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
