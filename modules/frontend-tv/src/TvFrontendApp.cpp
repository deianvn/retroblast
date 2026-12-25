#include <unordered_set>
#include "retroblast/adapters/ConsoleGroups.hpp"
#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/input/KeyboardController.hpp"
#include "retroblast/input/RemoteController.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/platform/PlatformPaths.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include "retroblast/storage/RomIdentity.hpp"
#include <kit2d/core/Log.hpp>


#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace retroblast::frontend {
namespace {

constexpr int kUiWidth = 1280;
constexpr int kUiHeight = 720;
constexpr const char* kLibraryActionLabels[][2] {{"SETTINGS", ""}, {"RECONFIGURE", "NAVIGATION"}};
constexpr int kLibraryActionCount = static_cast<int>(std::size(kLibraryActionLabels));

const std::vector<adapters::ConsoleId> kLibraryConsoleOrder {
    adapters::ConsoleId::Nes,
    adapters::ConsoleId::Snes,
    adapters::ConsoleId::Genesis,
    adapters::ConsoleId::N64,
    adapters::ConsoleId::PlayStation,
    adapters::ConsoleId::Gba, // One menu for GB, GBC and GBA; identities stay separate.
};


struct SourceProtocolOption {
    const char* scheme;
    const char* displayName;
    const char* placeholder;
    bool isRemote;
    bool isSmb;
};

constexpr std::array<SourceProtocolOption, 7> kSourceProtocols { {
    { "smb", "SMB", "192.168.1.50/Games OR 192.168.1.50", true, true },
    { "smbs", "SMBS", "192.168.1.50/Games OR 192.168.1.50", true, true },
    { "ftp", "FTP", "nas.local/roms", true, false },
    { "ftps", "FTPS", "nas.local/roms", true, false },
    { "webdav", "WEBDAV", "cloud.local/dav/roms", true, false },
    { "webdavs", "WEBDAVS", "cloud.local/dav/roms", true, false },
    { "file", "LOCAL", "/Volumes/ROMs", false, false },
} };

void drawCard(
    kit2d::Graphics& g,
    const kit2d::Rect& r,
    bool focused,
    bool accentFill = false
) {
    if (accentFill || focused) {
        g.setColor(focused ? 22 : 18, focused ? 90 : 138, focused ? 96 : 132, 255);
    } else {
        g.setColor(27, 45, 66, 255);
    }
    g.fillRect(r);

    if (focused) {
        g.setColor(45, 212, 191, 255);
        g.drawRect(r);
        g.drawRect({ r.x + 1, r.y + 1, r.width - 2, r.height - 2 });
    } else {
        g.setColor(49, 73, 98, 255);
        g.drawRect(r);
    }
}

std::int64_t nowUnixSeconds() {
    return static_cast<std::int64_t>(std::time(nullptr));
}

std::string saveSessionResume(host::LibretroHost& host, const storage::SaveManager& saves,
    const storage::LibraryGameEntry& game, const std::string& coreId) {
    std::string error;
    storage::SaveStateRecord record;
    record.coreState = host.serializeState(&error);
    record.metadata.coreId = coreId;
    record.metadata.coreVersion = host.coreVersion();
    record.metadata.gameId = game.identity.gameId;
    record.metadata.romSha256 = game.identity.contentSha256;
    record.metadata.timestampUnix = nowUnixSeconds();
    if (record.coreState.empty() || !saves.writeResumeState(game.identity.console, record, &error)) {
        error = "EXIT RESUME SAVE FAILED: " + error;
        kit2d::logWarning(error.c_str());
        return error;
    }
    return {};
}

std::string truncateText(std::string_view text, std::size_t maxChars) {
    return kit2d::truncateUtf8(text, maxChars);
}

std::string trimCopy(std::string_view text) {
    std::size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) {
        ++start;
    }
    std::size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(start, end - start));
}

bool pointInRect(float px, float py, const kit2d::Rect& r) noexcept {
    return px >= static_cast<float>(r.x) &&
        px < static_cast<float>(r.x + r.width) &&
        py >= static_cast<float>(r.y) &&
        py < static_cast<float>(r.y + r.height);
}

std::string sanitizeMountId(std::string_view label) {
    std::string out = "src_";
    for (unsigned char ch : label) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(std::tolower(ch)));
        } else if (ch == ' ' || ch == '-' || ch == '_') {
            out.push_back('_');
        }
    }
    if (out.size() <= 4) {
        out += std::to_string(nowUnixSeconds());
    }
    return out;
}

struct SourceFormLayout {
    int width, height, x, y, fieldTop, buttonsY;
    static constexpr int rowStride = 52;
    static constexpr int keyHeight = 40;
    static SourceFormLayout forScreen(int w, int h, int rows, bool keyboard) {
        const int width = std::min(1120, w - 64);
        const int baseHeight = 160 + (keyboard ? 1 : rows) * rowStride;
        const int height = baseHeight + (keyboard ? 240 : 0);
        const int y = std::max(16, (h - height) / 2);
        return {width, height, (w - width) / 2, y, y + 92, y + 102 + (keyboard ? 1 : rows) * rowStride};
    }
};

kitfs::ui::Theme makeRetroBlastBrowserTheme() {
    kitfs::ui::Theme theme;
    theme.background = { 13, 27, 42, 255 };
    theme.headerBg = { 17, 34, 54, 255 };
    theme.panelBg = { 20, 38, 58, 255 };
    theme.panelBorder = { 49, 73, 98, 255 };
    theme.panelBorderFocused = { 45, 212, 191, 255 };

    theme.rowIdle = { 24, 42, 62, 255 };
    theme.rowAlt = { 27, 45, 66, 255 };
    theme.rowFocused = { 22, 90, 96, 255 };
    theme.rowSelected = { 18, 108, 102, 255 };
    theme.rowSelectedFocused = { 22, 138, 132, 255 };

    theme.actionIdle = { 27, 45, 66, 255 };
    theme.actionFocused = { 22, 90, 96, 255 };
    theme.actionActive = { 18, 138, 132, 255 };
    theme.actionDisabled = { 18, 30, 44, 255 };

    theme.accent = { 45, 212, 191, 255 };
    theme.success = { 74, 222, 128, 255 };
    theme.textPrimary = { 241, 245, 249, 255 };
    theme.textSecondary = { 186, 204, 224, 255 };
    theme.textMuted = { 148, 163, 184, 255 };
    theme.modalBg = { 20, 38, 58, 255 };
    theme.inputBg = { 13, 27, 42, 255 };
    theme.textScale = 1.5f;
    theme.rowHeight = 60;
    theme.actionRailWidth = 400;
    theme.headerHeight = 100;
    theme.footerHeight = 64;
    return theme;
}

} // namespace

TvFrontendApp::TvFrontendApp() = default;

TvFrontendApp::~TvFrontendApp() {
    shutdown();
}

kitfs::ui::BrowserController* TvFrontendApp::browserController() noexcept {
    return browserView_ ? &browserView_->controller() : nullptr;
}

bool TvFrontendApp::initialize(const LaunchOptions& options, std::string* errorOut) {
    options_ = options;
    registry_ = adapters::CoreRegistry::createDefaultPhase0(RETROBLAST_ANDROID_GENESIS_PROTOTYPE);

    platform::TvPlatformConfig platCfg;
    platCfg.windowTitle = "RetroBlast TV";
    platCfg.initialWidth = kUiWidth;
    platCfg.initialHeight = kUiHeight;
    platCfg.fullscreen = options.fullscreen;
    platCfg.hidden = options.hidden;

    if (!platform_.initialize(platCfg, deviceRegistry_, errorOut)) {
        return false;
    }

    storageLayout_ = platform::resolvePlatformStorageLayout(options.dataDirOverride);
    if (!storageLayout_.ensureDirectories(errorOut)) {
        return false;
    }

    saveManager_ = std::make_unique<storage::SaveManager>(storageLayout_);
    emulatorSettings_ = std::make_unique<storage::EmulatorSettings>(storageLayout_);
    if (!emulatorSettings_->load(errorOut)) return false;
    platform_.setHideVirtualControllers(emulatorSettings_->hideVirtualControllers());
    cheatStore_ = std::make_unique<storage::CheatStore>(storageLayout_);
    profileStore_ = std::make_unique<storage::ProfileStore>(storageLayout_);
    coreStorageConfig_ = std::make_unique<storage::CoreStorageConfig>(storageLayout_);
    libraryIndex_ = std::make_unique<storage::LibraryIndex>(storageLayout_);

    profileMemory_.replaceAll(profileStore_->loadProfiles());
    navigationProfiles_ = profileStore_->loadNavigationProfiles();
    inputRouter_.setNavigationProfiles(navigationProfiles_);
    platform_.setNavigationControlResolver([this](input::DeviceRuntimeId id, const input::PhysicalControl& control) -> std::optional<platform::UiCommand> {
        const auto device = id == input::kTvRemoteController
            ? std::optional{input::tvRemoteController()} : deviceRegistry_.findIdentity(id);
        if (device && device->kind == input::ControllerKind::Keyboard) {
            if (currentScreen_ == TvScreen::AssignControllers) {
                const auto mapping = profileMemory_.resolve(selectedConsole_, *device, activeGame_ ? activeGame_->identity.gameId : "");
                constexpr adapters::ActionId actions[] {adapters::ActionId::DPadUp, adapters::ActionId::DPadDown,
                    adapters::ActionId::DPadLeft, adapters::ActionId::DPadRight};
                constexpr platform::UiCommand commands[] {platform::UiCommand::Up, platform::UiCommand::Down,
                    platform::UiCommand::Left, platform::UiCommand::Right};
                for (unsigned i = 0; i < 4; ++i) if (mapping.bindingFor(actions[i]) == control) return commands[i];
            }
            return platform::UiCommand::None;
        }
        const auto* profile = device ? navigationFor(*device) : nullptr;
        if (!profile) {
            if (currentScreen_ == TvScreen::LoadHistory && control.kind == input::PhysicalControlKind::Button &&
                (control.button == input::PhysicalButton::West || control.button == input::PhysicalButton::North)) return platform::UiCommand::Menu;
            return std::nullopt;
        }
        const bool buttonInput = control.kind == input::PhysicalControlKind::Button;
        const auto button = control.button;
        if (id == input::kTvRemoteController && currentScreen_ == TvScreen::Playing && buttonInput &&
            profile->menuShortcut.size() == 1 && button == profile->menuShortcut.front())
            return platform::UiCommand::Menu;
        if (buttonInput && button == profile->ok) return platform::UiCommand::Select;
        if (buttonInput && button == profile->back) return platform::UiCommand::Back;
        if (buttonInput && profile->menuShortcut.size() == 1 && button == profile->menuShortcut.front()) return platform::UiCommand::Menu;
        if (buttonInput && currentScreen_ == TvScreen::LoadHistory &&
            (button == input::PhysicalButton::West || button == input::PhysicalButton::North)) return platform::UiCommand::Menu;
        constexpr platform::UiCommand directions[] {platform::UiCommand::Up, platform::UiCommand::Down,
            platform::UiCommand::Left, platform::UiCommand::Right};
        for (std::size_t i=0;i<profile->dpad.size();++i)
            if (control == profile->dpad[i]) return directions[i];
        if (!buttonInput || button == input::PhysicalButton::Guide || button == input::PhysicalButton::Start) return std::nullopt;
        return platform::UiCommand::None;
    });
    coreStorageConfig_->load();
    libraryIndex_->loadIndex();
    selectedFsEncoding_ = kitfs::textEncodingFromKey(
        options.initialFilenameEncoding.empty()
            ? coreStorageConfig_->defaultFilenameEncoding()
            : options.initialFilenameEncoding
    );
    fileSystem_.setFallbackFilenameEncoding(selectedFsEncoding_);
    (void)fileSystem_.credentials().enablePersistence(storageLayout_.metadataDir() / "credentials.vault");
    (void)fileSystem_.favourites().enablePersistence(storageLayout_.metadataDir() / "favourites.cfg");

    configureFileSystemMounts();

    for (const auto& [coreId, folderUriOrPath] : options_.coreRomsFolderOverrides) {
        std::string cfgErr;
        if (coreStorageConfig_->setCoreRomsFolder(coreId, folderUriOrPath, &cfgErr)) {
            coreStorageConfig_->save();
        } else {
            statusBanner_ = "CORE FOLDER ERROR (" + coreId + "): " + cfgErr;
        }
    }

    kitfs::ui::BrowserConfig browser;
    browser.theme = makeRetroBlastBrowserTheme();
    browser.asyncOperations = !options.hidden;
    browser.content.actions = kitfs::ui::Actions::FAVOURITES;
    auto& callbacks = browser.callbacks;
    callbacks.onOpenFile = [this](kitfs::Resource resource) {
        handleBrowserFileOpened(std::move(resource));
    };
    callbacks.onSelectDirectory = [this](kitfs::Resource directory) {
        handleBrowserDirectorySelected(std::move(directory));
    };
    callbacks.onRequestAddSource = [this] { openAddSourceModal(true); };
    callbacks.onSettingsChanged = [this](bool, kitfs::TextEncoding encoding) {
        if (selectedFsEncoding_ == encoding) return;
        selectedFsEncoding_ = encoding;
        coreStorageConfig_->setDefaultFilenameEncoding(std::string(kitfs::textEncodingKey(encoding)));
        coreStorageConfig_->save();
    };
    callbacks.onDiscoveredServerOpened = [this](const kitfs::DiscoveredServer& srv) {
        statusBanner_ = "CONNECTED TO LAN SERVER: " + srv.name;
    };
    callbacks.onRequestClose = [this] {
        if (currentScreen_ == TvScreen::FileBrowser) popScreen();
    };
    callbacks.onCopyPathToClipboard = kit2d::setClipboardText;
    browserView_ = std::make_unique<kitfs::ui::BrowserView>(fileSystem_, std::move(browser));
    browserView_->prepare();

    scanAllConfiguredCoreFolders();
    libraryIndex_->verifyFilesAndFlagEvicted(&fileSystem_);
    libraryIndex_->saveIndex();

    emulationHost_.setInputCallbacks({
        [this]() {
            if (!loadingInProgress_.load()) inputRouter_.updateFrame(deviceRegistry_, portAssigner_, profileMemory_);
        },
        [this](unsigned port, unsigned device, unsigned index, unsigned id) {
            return inputRouter_.queryLibretroInput(port, device, index, id);
        }
    });

    setRootScreen(TvScreen::ConsoleLibrary);

    const std::string initialRomTarget = !options_.initialRomUri.empty()
        ? options_.initialRomUri
        : options_.initialRomPath.string();
    if (!initialRomTarget.empty()) {
        auto res = fileSystem_.resolve(initialRomTarget);
        if (!res) {
            statusBanner_ = "ROM URI ERROR: " + res.error().message;
        } else {
            const std::string ext = std::filesystem::path(res->name()).extension().string();
            const auto* adapter = registry_.findAdapterByExtension(ext);
            const adapters::ConsoleId console = adapter ? adapter->profile().id : adapters::ConsoleId::Nes;
            storage::LibraryGameEntry entry;
            entry.identity = storage::describeRomResource(*res, console);
            entry.coreId = adapter ? adapter->profile().defaultCoreId : "fceumm";
            const bool headless = options_.headlessFrames > 0;
            prepareGameLaunch(entry, !headless, storage::isZipRom(res->name()));
            // Batch/headless launches have no interactive loading UI to service.
            if (headless) while (isLoading()) { updateLoading(); std::this_thread::yield(); }
        }
    }

    running_ = true;
    for (const auto& device : deviceRegistry_.connectedGamepads()) dispatchDeviceConnected(device);
    return true;
}

void TvFrontendApp::configureFileSystemMounts() {
    std::error_code ec;
    const auto romsRoot = storageLayout_.cacheableRoot / "roms";
    std::filesystem::create_directories(romsRoot, ec);
    auto addLocalMount = [&](const char* id, const char* label, const std::filesystem::path& p) {
        kitfs::MountConfig m;
        m.id = id;
        m.label = label;
        m.rootUri = kitfs::Uri::fromLocalPath(p).toString(false);
        (void)fileSystem_.addMount(std::move(m));
    };
    addLocalMount("retroblast_roms", "RetroBlast ROMs", romsRoot);

#if defined(TARGET_OS_TV) && TARGET_OS_TV
    addLocalMount("tvos_storage", "Apple TV Storage", storageLayout_.cacheableRoot);
#elif defined(__ANDROID__)
    addLocalMount("device_storage", "Device Storage", storageLayout_.cacheableRoot);
    if (std::filesystem::exists("/storage/emulated/0", ec)) {
        addLocalMount("shared_storage", "Internal Shared Storage", "/storage/emulated/0");
    }
#else
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        if (std::filesystem::exists(home, ec)) {
            addLocalMount("home", "Home Folder", home);
        }
    }
    addLocalMount("local_root", "Local Disk (/)", "/");
#endif

    // Restore user-persisted mounts (WebDAV, FTP, SMB, Local)
    coreStorageConfig_->applyMountsTo(fileSystem_);

    // Optional environment mounts matching KitFS conventions
    auto addEnvMount = [&](const char* envVar, const char* id, const char* label) {
        if (const char* uri = std::getenv(envVar); uri && uri[0] != '\0') {
            if (!fileSystem_.findMount(id).has_value()) {
                kitfs::MountConfig m;
                m.id = id;
                m.label = label;
                m.rootUri = uri;
                m.requiresCredentials = true;
                (void)fileSystem_.addMount(std::move(m));
            }
        }
    };
    addEnvMount("KITFS_WEBDAV_URL", "env_webdav", "WebDAV Share");
    addEnvMount("KITFS_FTP_URL", "env_ftp", "FTP Server");
    addEnvMount("KITFS_SMB_URL", "env_smb", "SMB Share");

    // CLI --mount entries
    int cliMountIdx = 0;
    for (const auto& [label, uri] : options_.initialMounts) {
        kitfs::MountConfig m;
        m.id = "cli_mount_" + std::to_string(++cliMountIdx);
        m.label = label.empty() ? m.id : label;
        m.rootUri = uri;
        if (auto parsed = kitfs::Uri::parse(uri); parsed.ok()) {
            m.requiresCredentials = parsed->isRemote();
        }
        (void)fileSystem_.addMount(std::move(m));
    }
}

void TvFrontendApp::scanAllConfiguredCoreFolders() {
    for (const auto console : registry_.registeredConsoles()) {
        const auto* adapter = registry_.findAdapter(console);
        if (!adapter) {
            continue;
        }
        for (const auto& core : registry_.coresForConsole(console)) {
            const std::string folderUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
                core.coreId,
                console
            );
            auto parsed = kitfs::Uri::parse(folderUri);
            if (!parsed) {
                continue;
            }
            // Scan local folders automatically; for remote folders, only scan automatically if
            // already connected (avoid blocking boot on remote credentials/timeouts).
            if (parsed->isRemote() &&
                fileSystem_.connectionState(*parsed) != kitfs::ConnectionState::Connected) {
                continue;
            }
            (void)libraryIndex_->scanCoreFolder(
                fileSystem_,
                console,
                core.coreId,
                folderUri,
                *adapter,
                savesForCore(core.coreId),
                false
            );
        }
    }
}

bool TvFrontendApp::isTextEntryActive() const noexcept {
    if (saveDialog_.mode == SaveDialogState::Mode::Name) return true;
    if (currentScreen_ == TvScreen::Cheats && cheatsFocusOnKeyboard_) return true;
    if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open && !addSourceModal_.oskOpen) {
        return addSourceModal_.focusedField == AddSourceModalState::Field::Label ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Location ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Username ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Password ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Domain;
    }
    if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        return browserView_->controller().wantsTextInput();
    }
    return false;
}

int TvFrontendApp::run() {
    int framesExecuted = 0;
    auto lastTick = std::chrono::steady_clock::now();

    while (running_) {
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::clamp(
            std::chrono::duration<float>(now - lastTick).count(),
            0.0f,
            0.1f
        );
        lastTick = now;

        const auto keyboardMode = currentScreen_ == TvScreen::Playing ? platform::KeyboardInputMode::Gameplay :
            currentScreen_ == TvScreen::ControlsWizard && mappingWizard_.targetDevice().kind == input::ControllerKind::Keyboard &&
                (mappingWizard_.state() != input::WizardState::Review || mappingWizard_.awaitingRelease())
                ? platform::KeyboardInputMode::Capture : platform::KeyboardInputMode::Menus;
        platform_.setRemoteNavigationEnabled(currentScreen_ == TvScreen::NavigationSetup || !isTextEntryActive());
        const auto events = platform_.pollEvents(deviceRegistry_, isTextEntryActive(), keyboardMode);
        if (events.input.quitRequested || (!isLoading() && emulationHost_.isShutdownRequested())) {
            kit2d::logInfo(events.input.quitRequested ? "RetroBlast: frontend quit event received" :
                "RetroBlast: emulation host requested shutdown");
            if (isLoading()) {
                exitAfterLoading_ = true;
                if (loadingStage_.load() != LoadStage::Cancelling) cancelLoading_.store(true);
            } else { running_ = false; break; }
        }

        if (events.input.enteredForeground) loadingBackgrounded_ = false;
        if (events.input.enteredBackground) {
            menuNavigationRepeat_.reset();
            if (isLoading()) loadingBackgrounded_ = true;
            mappingWizard_.resetCapture();
            navigationWizard_.resetCapture();
            if (currentScreen_ == TvScreen::Playing) {
                emulationHost_.pause();
                platform_.setAudioPaused(true);
                saveActiveBatteryRam();
                pushScreen(TvScreen::PauseMenu);
            }
        }

        for (const auto id : events.disconnectedDevices) {
            const bool reconnected = std::any_of(events.connectedDevices.begin(), events.connectedDevices.end(),
                [&](const auto& device) { return device.runtimeId == id; });
            if (!reconnected) dispatchDeviceDisconnected(id);
        }
        for (const auto& device : events.connectedDevices) dispatchDeviceConnected(device);
        for (const auto& notice : events.inputNotices) statusBanner_ = notice;

        if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
            // Directional repeat is shared by every menu, including browser modals.
            browserView_->controller().setNavigationHeld(0);
            browserView_->tick(dt);
        }

        if (saveDialog_.mode == SaveDialogState::Mode::Name) {
            for (char ch : events.text.typedChars) typeSaveName(ch);
            if (events.text.backspacePressed) backspaceSaveName();
        }
        if (currentScreen_ == TvScreen::Cheats && cheatsFocusOnKeyboard_) {
            for (char ch : events.text.typedChars) gameGenieKeyboard_.typeCharacter(ch);
            if (events.text.backspacePressed) gameGenieKeyboard_.backspace();
        }
        if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
            addSourceModal_.open) {
            for (char ch : events.text.typedChars) {
                handleAddSourceTextChar(ch);
            }
            if (events.text.backspacePressed) {
                handleAddSourceBackspace();
            }
            for (const auto& ptr : events.input.pointerEvents) {
                if (const auto* click = std::get_if<kit2d::PointerEvent>(&ptr)) handleAddSourceModalPointer(*click);
            }
        } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
            for (char ch : events.text.typedChars) {
                browserView_->controller().handleTextInput(ch);
            }
            if (events.text.backspacePressed) {
                browserView_->controller().handleTextBackspace();
            }
            for (const auto& event : events.input.pointerEvents) browserView_->handleInput(event, &uiViewport_);
        }

        const auto inputScreen = currentScreen_;
        const auto inputDialog = saveDialog_.mode;
        const bool repeatEnabled = !events.input.enteredBackground &&
            currentScreen_ != TvScreen::Playing && currentScreen_ != TvScreen::Loading &&
            currentScreen_ != TvScreen::NavigationSetup && currentScreen_ != TvScreen::ControlsWizard;
        const auto repeats = menuNavigationRepeat_.update(events.heldDirections, events.uiEvents, now, repeatEnabled);
        dispatchControllerInputBatch(events.wizardEvents, events.uiEvents);
        if (currentScreen_ == inputScreen && saveDialog_.mode == inputDialog) {
            for (const auto& event : repeats) {
                handleUiEvent(event);
                if (currentScreen_ != inputScreen || saveDialog_.mode != inputDialog) break;
            }
        }
        updateControllerMapping(now, dt);
        updateLoading();
        if (exitAfterLoading_ && !isLoading()) { running_ = false; break; }

        if (currentScreen_ == TvScreen::Playing) {
            if (inputRouter_.consumePauseRequest()) {
                emulationHost_.pause();
                platform_.setAudioPaused(true);
                saveActiveBatteryRam();
                pauseMenuIndex_ = 0;
                pushScreen(TvScreen::PauseMenu);
            } else {
                platform_.pumpAudio(emulationHost_.audioBuffer());
            }
        }

        renderFrame();

        ++framesExecuted;
        if (options_.headlessFrames > 0 && framesExecuted >= options_.headlessFrames) {
            running_ = false;
        } else {
            kit2d::delay(16);
        }
    }

    shutdown();
    return 0;
}

void TvFrontendApp::shutdown() {
    const bool saveStartedSession = !isLoading() && activeGame_ &&
        (emulationHost_.state() == host::HostState::Running || emulationHost_.state() == host::HostState::GameLoadedPaused);
    cancelLoading_.store(true);
    if (loadingFuture_.valid()) {
        loadingFuture_.wait();
        auto result = loadingFuture_.get();
        if (result.prepared) preparedRom_ = std::move(result.prepared);
    }
    loadingInProgress_.store(false);
    if (emulationHost_.state() != host::HostState::Idle) {
        emulationHost_.pause();
        if (saveStartedSession) {
            saveActiveBatteryRam();
            const auto error = saveSessionResume(emulationHost_, savesForCore(activeCoreId_), *activeGame_, activeCoreId_);
            if (!error.empty()) statusBanner_ = error;
        }
        emulationHost_.unloadCore();
    }
    preparedRom_.reset();
    if (coreStorageConfig_) {
        coreStorageConfig_->save();
    }
    if (libraryIndex_) {
        libraryIndex_->saveIndex();
    }
    browserView_.reset();
    savePreview_ = {};
    savePreviewId_.clear();
    fileSystem_.disconnectAll();
    platform_.shutdown();
    running_ = false;
}

void TvFrontendApp::pushScreen(TvScreen screen) {
    if (screen == TvScreen::ConsoleGames || screen == TvScreen::ArchiveGames) {
        gameActionsFocused_ = false;
        if (screen == TvScreen::ConsoleGames) {
            bool hasSource = false;
            for (const auto console : registry_.registeredConsoles()) {
                if (console != selectedConsole_ &&
                    !(adapters::isGameBoyFamily(console) && adapters::isGameBoyFamily(selectedConsole_))) continue;
                for (const auto& core : registry_.coresForConsole(console))
                    hasSource = hasSource || coreStorageConfig_->hasCustomCoreRomsFolder(core.coreId);
            }
            gameActionsFocused_ = !hasSource;
        }
    }
    closeSaveDialog();
    menuNavigationRepeat_.reset();
    if (currentScreen_ == TvScreen::ControlsWizard) mappingWizard_.resetCapture();
    screenStack_.push_back(currentScreen_);
    currentScreen_ = screen;
}

void TvFrontendApp::popScreen() {
    closeSaveDialog();
    menuNavigationRepeat_.reset();
    if (screenStack_.empty()) {
        currentScreen_ = TvScreen::ConsoleLibrary;
        return;
    }
    currentScreen_ = screenStack_.back();
    screenStack_.pop_back();
}

void TvFrontendApp::setRootScreen(TvScreen screen) {
    closeSaveDialog();
    menuNavigationRepeat_.reset();
    screenStack_.clear();
    currentScreen_ = screen;
}

void TvFrontendApp::openFileBrowser(
    std::optional<adapters::ConsoleId> console,
    std::string coreId
) {
    if (!browserView_) {
        return;
    }
    browserContext_.purpose = BrowserPurpose::BrowseAndLaunchRom;
    browserContext_.targetConsole = console;
    browserContext_.targetCoreId = std::move(coreId);
    addSourceModal_.open = false;
    addSourceModal_.oskOpen = false;

    auto& ctrl = browserView_->controller();
    ctrl.setMode(kitfs::ui::BrowserMode::BrowseFiles);

    std::vector<std::string> extensions;
    for (const auto candidate : registry_.registeredConsoles())
        if (!console || *console == candidate || (adapters::isGameBoyFamily(*console) && adapters::isGameBoyFamily(candidate)))
            if (const auto* adapter = registry_.findAdapter(candidate))
                extensions.insert(extensions.end(), adapter->profile().supportedExtensions.begin(),
                                  adapter->profile().supportedExtensions.end());
    ctrl.setOptions({
        .actions = kitfs::ui::Actions::FAVOURITES,
        .filter = {kitfs::ui::Filter::NONE, std::move(extensions)},
        .customActions = {{"play", "Play", [this](kitfs::Resource file) { handleBrowserFileOpened(std::move(file)); }}}
    });

    if (console.has_value()) {
        std::string title = std::string(adapters::consoleDisplayName(*console)) + " / BROWSE FILES";
        std::string resolvedCoreId = browserContext_.targetCoreId;
        if (resolvedCoreId.empty()) {
            if (const auto* defCore = *console == selectedConsole_ ? selectedCore() : registry_.defaultCoreForConsole(*console)) {
                resolvedCoreId = defCore->coreId;
            }
        }
        if (!resolvedCoreId.empty()) {
            if (const auto* coreDesc = registry_.findCore(resolvedCoreId)) {
                title = coreDesc->displayName + " / BROWSE FILES";
            }
        }
        ctrl.setHeaderTitle(std::move(title));

        const bool hasCustom = !resolvedCoreId.empty() &&
            coreStorageConfig_->hasCustomCoreRomsFolder(resolvedCoreId);
        const bool hasIndexedGames = !libraryIndex_->gamesForConsole(*console).empty();
        if (hasCustom || hasIndexedGames) {
            const std::string startUri = !resolvedCoreId.empty()
                ? coreStorageConfig_->effectiveCoreRomsFolderUri(resolvedCoreId, *console)
                : std::string {};
            if (!startUri.empty() && ctrl.openPath(startUri)) {
                // Opened configured folder cleanly
            } else if (ctrl.focusPane() != kitfs::ui::FocusPane::CredentialsModal) {
                ctrl.openSourcesRoot();
            }
        } else {
            // No custom folder or games yet -> show Sources (including "+ Add Source" for SMB/FTP/WebDAV).
            ctrl.openSourcesRoot();
        }
    } else {
        ctrl.setHeaderTitle("RETROBLAST / BROWSE FILES");
        ctrl.openSourcesRoot();
    }

    statusBanner_.clear();
    if (currentScreen_ != TvScreen::FileBrowser) {
        pushScreen(TvScreen::FileBrowser);
    }
}

void TvFrontendApp::openCoreRomsFolderPicker(const std::string& coreId) {
    if (!browserView_) {
        return;
    }
    const auto* coreDesc = registry_.findCore(coreId);
    if (!coreDesc) {
        statusBanner_ = "UNKNOWN CORE: " + coreId;
        return;
    }

    browserContext_.purpose = BrowserPurpose::SelectCoreRomsFolder;
    browserContext_.targetConsole = coreDesc->console;
    browserContext_.targetCoreId = coreDesc->coreId;
    addSourceModal_.open = false;
    addSourceModal_.oskOpen = false;

    auto& ctrl = browserView_->controller();
    ctrl.setMode(kitfs::ui::BrowserMode::SelectDirectory);
    ctrl.setOptions({
        .actions = kitfs::ui::Actions::FAVOURITES,
        .filter = kitfs::ui::Filter::NONE,
        .customActions = {}
    });
    ctrl.setHeaderTitle(
        "SET ROMS FOLDER: " + coreDesc->displayName + " (" +
        adapters::consoleMenuName(coreDesc->console) + ")"
    );
    ctrl.setSelectDirectoryLabel("Set as " + coreDesc->displayName + " ROMs Folder");

    if (coreStorageConfig_->hasCustomCoreRomsFolder(coreDesc->coreId)) {
        const std::string currentFolderUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
            coreDesc->coreId,
            coreDesc->console
        );
        if (!ctrl.openPath(currentFolderUri) &&
            ctrl.focusPane() != kitfs::ui::FocusPane::CredentialsModal) {
            ctrl.openSourcesRoot();
        }
    } else {
        // Start at Sources so Local drives, existing shares, and "+ Add Source" (SMB/FTP/WebDAV)
        // are immediately visible.
        ctrl.openSourcesRoot();
    }

    statusBanner_.clear();
    if (currentScreen_ != TvScreen::FileBrowser) {
        pushScreen(TvScreen::FileBrowser);
    }
}

void TvFrontendApp::openAddSourceModal(bool openAfterAdd) {
    addSourceModal_ = {};
    addSourceModal_.open = true;
    addSourceModal_.openAfterAdd = openAfterAdd;
    addSourceModal_.protocolIndex = 0; // Default to SMB
    addSourceModal_.focusedField = AddSourceModalState::Field::Location;
    statusBanner_.clear();
}

void TvFrontendApp::openFileBrowserForLaunchAuth(const kitfs::Uri& fileUri) {
    if (!browserView_) {
        return;
    }
    browserContext_.purpose = BrowserPurpose::PendingLaunchAuth;
    browserContext_.targetConsole = selectedConsole_;
    browserContext_.targetCoreId = activeGame_.has_value() ? activeGame_->coreId : "";

    auto& ctrl = browserView_->controller();
    ctrl.setMode(kitfs::ui::BrowserMode::BrowseFiles);
    ctrl.setHeaderTitle("SIGN IN TO LAUNCH ROM");
    ctrl.openSourcesRoot();
    if (currentScreen_ != TvScreen::FileBrowser) {
        pushScreen(TvScreen::FileBrowser);
    }
    (void)ctrl.requestOpenFile(fileUri);
}

void TvFrontendApp::openCoreSettings(std::optional<adapters::ConsoleId> filterConsole) {
    coreSettingsFilterConsole_ = filterConsole;
    coreSettingsIndex_ = 0;
    coreSettingsScroll_ = 0;
    addSourceModal_ = {};
    statusBanner_.clear();
    if (currentScreen_ != TvScreen::CoreSettings) {
        pushScreen(TvScreen::CoreSettings);
    }
}

bool TvFrontendApp::setCoreRomsFolderAndScan(
    const std::string& coreId,
    std::string_view folderUriOrPath,
    std::string* errorOut
) {
    const auto* coreDesc = registry_.findCore(coreId);
    if (!coreDesc) {
        if (errorOut) {
            *errorOut = "Unknown core: " + coreId;
        }
        statusBanner_ = "UNKNOWN CORE: " + coreId;
        return false;
    }
    const auto* adapter = registry_.findAdapter(coreDesc->console);
    if (!adapter) {
        if (errorOut) {
            *errorOut = "No console adapter registered for core: " + coreId;
        }
        statusBanner_ = "NO ADAPTER FOR CORE: " + coreId;
        return false;
    }

    const std::vector<adapters::ConsoleId> consoles = adapters::isGameBoyFamily(coreDesc->console)
        ? std::vector<adapters::ConsoleId>(adapters::kGameBoyConsoles.begin(), adapters::kGameBoyConsoles.end())
        : std::vector<adapters::ConsoleId>{coreDesc->console};
    std::string cfgErr;
    for (const auto console : consoles) {
        const auto* targetCore = adapters::isGameBoyFamily(console) ? registry_.defaultCoreForConsole(console) : coreDesc;
        if (!targetCore || !coreStorageConfig_->setCoreRomsFolder(targetCore->coreId, folderUriOrPath, &cfgErr)) {
            if (errorOut) *errorOut = cfgErr;
            statusBanner_ = "INVALID FOLDER URI: " + cfgErr;
            return false;
        }
    }
    if (!coreStorageConfig_->save(&cfgErr)) {
        if (errorOut) *errorOut = cfgErr;
        statusBanner_ = "SOURCE SAVE FAILED: " + cfgErr;
        return false;
    }
    const auto normalizedUri = coreStorageConfig_->effectiveCoreRomsFolderUri(coreDesc->coreId, coreDesc->console);
    std::size_t scannedCount = 0;
    for (const auto console : consoles) {
        const auto* targetCore = adapters::isGameBoyFamily(console) ? registry_.defaultCoreForConsole(console) : coreDesc;
        const auto scan = libraryIndex_->scanCoreFolder(fileSystem_, console, targetCore->coreId,
            normalizedUri, *registry_.findAdapter(console), savesForCore(targetCore->coreId), true);
        if (!scan.succeeded) {
            libraryIndex_->saveIndex();
            if (errorOut) *errorOut = scan.errorMessage;
            statusBanner_ = coreDesc->displayName + " FOLDER SAVED (SCAN ERROR: " + scan.errorMessage + ")";
            return false;
        }
        scannedCount += scan.scannedCount;
    }
    libraryIndex_->saveIndex();

    gameListIndex_ = 0;
    gameListScroll_ = 0;
    statusBanner_ = coreDesc->displayName + " ROMS FOLDER SET: " +
        formatDisplayUri(normalizedUri) + " (" + std::to_string(scannedCount) +
        (scannedCount == 1 ? " GAME)" : " GAMES)");
    return true;
}

std::string TvFrontendApp::formatDisplayUri(std::string_view uriStr) const {
    if (auto parsed = kitfs::Uri::parse(uriStr); parsed.ok()) {
        return fileSystem_.displayPathForUri(*parsed);
    }
    return std::string(uriStr);
}

void TvFrontendApp::setFilenameEncoding(kitfs::TextEncoding encoding) {
    selectedFsEncoding_ = encoding;
    fileSystem_.setFallbackFilenameEncoding(encoding);
    if (coreStorageConfig_) {
        coreStorageConfig_->setDefaultFilenameEncoding(std::string(kitfs::textEncodingKey(encoding)));
        coreStorageConfig_->save();
    }
    if (browserView_) {
        auto& ctrl = browserView_->controller();
        if (!ctrl.isAtSourcesRoot() && ctrl.currentDirectory().isValid() && !ctrl.isBusy()) {
            ctrl.refresh();
        }
    }
    statusBanner_ = "DEFAULT FILENAME ENCODING: " + std::string(kitfs::textEncodingDisplayName(encoding));
}

void TvFrontendApp::cycleFilenameEncoding(int delta) {
    const auto& encs = kitfs::supportedTextEncodings();
    int idx = 0;
    for (int i = 0; i < static_cast<int>(encs.size()); ++i) {
        if (encs[static_cast<std::size_t>(i)].encoding == selectedFsEncoding_) {
            idx = i;
            break;
        }
    }
    const int next = (idx + delta + static_cast<int>(encs.size())) % static_cast<int>(encs.size());
    setFilenameEncoding(encs[static_cast<std::size_t>(next)].encoding);
}

void TvFrontendApp::rescanCoreFolder(const std::string& coreId) {
    const auto* coreDesc = registry_.findCore(coreId);
    if (!coreDesc) {
        return;
    }
    const auto* adapter = registry_.findAdapter(coreDesc->console);
    if (!adapter) {
        return;
    }

    const std::string folderUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
        coreDesc->coreId,
        coreDesc->console
    );
    const auto scan = libraryIndex_->scanCoreFolder(
        fileSystem_,
        coreDesc->console,
        coreDesc->coreId,
        folderUri,
        *adapter,
        savesForCore(coreId),
        /*replaceExistingForCore=*/true
    );
    if (!scan.succeeded && scan.authRequired) {
        // Open KitFS folder picker on the folder so the built-in Credentials Modal signs in cleanly.
        openCoreRomsFolderPicker(coreDesc->coreId);
        return;
    }
    libraryIndex_->saveIndex();
    if (!scan.succeeded) {
        statusBanner_ = "RESCAN FAILED: " + scan.errorMessage;
        return;
    }
    statusBanner_ = "SCANNED " + coreDesc->displayName + ": " +
        std::to_string(scan.scannedCount) + (scan.scannedCount == 1 ? " GAME" : " GAMES");
}

void TvFrontendApp::handleBrowserFileOpened(kitfs::Resource resource) {
    if (browserContext_.purpose == BrowserPurpose::PendingLaunchAuth && activeGame_.has_value()) {
        if (currentScreen_ == TvScreen::FileBrowser) {
            popScreen();
        }
        startLoadedGameSession();
        return;
    }

    const std::string ext = std::filesystem::path(resource.name()).extension().string();
    const adapters::ConsoleAdapter* adapter = nullptr;
    if (browserContext_.targetConsole.has_value()) {
        const auto* preferred = registry_.findAdapter(*browserContext_.targetConsole);
        if (preferred && preferred->supportsExtension(ext)) {
            adapter = preferred;
        }
    }
    if (!adapter) {
        adapter = registry_.findAdapterByExtension(ext);
    }

    if (!adapter) {
        statusBanner_ = "UNSUPPORTED ROM FILE: " + resource.displayName();
        return;
    }

    const adapters::ConsoleId console = adapter->profile().id;
    std::string chosenCoreId = adapter->profile().defaultCoreId;
    if (!browserContext_.targetCoreId.empty()) {
        if (const auto* coreDesc = registry_.findCore(browserContext_.targetCoreId);
            coreDesc && coreDesc->console == console) {
            chosenCoreId = coreDesc->coreId;
        }
    }

    storage::LibraryGameEntry entry;
    entry.identity = storage::describeRomResource(resource, console);
    entry.coreId = chosenCoreId;
    selectedConsole_ = console;
    statusBanner_.clear();
    if (currentScreen_ == TvScreen::FileBrowser) popScreen();
    prepareGameLaunch(entry, true);
}

void TvFrontendApp::handleBrowserDirectorySelected(kitfs::Resource directory) {
    std::string err;
    const std::string coreId = !browserContext_.targetCoreId.empty()
        ? browserContext_.targetCoreId
        : (selectedCore()
               ? selectedCore()->coreId
               : std::string {});
    if (coreId.empty()) {
        statusBanner_ = "NO TARGET CORE SELECTED";
        return;
    }

    if (!setCoreRomsFolderAndScan(coreId, directory.uriString(), &err)) return;
    if (currentScreen_ == TvScreen::FileBrowser) {
        popScreen();
    }
    if (currentScreen_ == TvScreen::ConsoleGames) gameActionsFocused_ = false;
}

std::vector<TvFrontendApp::CoreSettingsRow> TvFrontendApp::buildCoreSettingsRows() const {
    std::vector<CoreSettingsRow> rows;

    const auto consoles = registry_.registeredConsoles();
    for (const auto console : consoles) {
        if (coreSettingsFilterConsole_.has_value() && *coreSettingsFilterConsole_ != console) {
            continue;
        }
        const auto* adapter = registry_.findAdapter(console);
        for (const auto& core : registry_.coresForConsole(console)) {
            const bool isCustom = coreStorageConfig_->hasCustomCoreRomsFolder(core.coreId);
            const std::string effectiveUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
                core.coreId,
                console
            );
            const bool isDefaultCore = adapter && core.coreId == adapter->profile().defaultCoreId;
            const auto gameCount = libraryIndex_->gamesForCore(
                console,
                core.coreId,
                isDefaultCore
            ).size();

            CoreSettingsRow coreRow;
            coreRow.kind = CoreSettingsRow::Kind::CoreSetFolder;
            coreRow.console = console;
            coreRow.coreId = core.coreId;
            coreRow.primaryLabel = core.displayName + " (" + adapters::consoleDisplayName(console) +
                ") - SET ROMS FOLDER";
            coreRow.secondaryLabel = (isCustom ? "CUSTOM: " : "DEFAULT: ") +
                formatDisplayUri(effectiveUri);
            coreRow.rightMeta = std::to_string(gameCount) + (gameCount == 1 ? " GAME" : " GAMES");
            rows.push_back(std::move(coreRow));

            if (isCustom) {
                CoreSettingsRow resetRow;
                resetRow.kind = CoreSettingsRow::Kind::CoreResetDefault;
                resetRow.console = console;
                resetRow.coreId = core.coreId;
                resetRow.primaryLabel = "RESET " + core.displayName + " TO DEFAULT ROMS FOLDER";
                resetRow.secondaryLabel = storageLayout_.romsDir(console).string();
                resetRow.rightMeta = "RESET";
                rows.push_back(std::move(resetRow));
            }
        }
    }

    CoreSettingsRow encRow;
    encRow.kind = CoreSettingsRow::Kind::FilenameEncoding;
    encRow.primaryLabel = "DEFAULT FILENAME ENCODING (KITFS)";
    encRow.secondaryLabel = "FALLBACK FOR NON-UTF8 REMOTE SHARES (UTF-8 ALWAYS PRESERVED)";
    encRow.rightMeta = "< " + std::string(kitfs::textEncodingDisplayName(selectedFsEncoding_)) + " >";
    rows.push_back(std::move(encRow));

    CoreSettingsRow addSrcRow;
    addSrcRow.kind = CoreSettingsRow::Kind::AddSource;
    addSrcRow.primaryLabel = "+ ADD NETWORK / LOCAL SOURCE (WEBDAV / FTP / SMB)";
    addSrcRow.secondaryLabel = "MOUNT A REMOTE NAS OR LOCAL FOLDER FOR KITFS BROWSING";
    addSrcRow.rightMeta = "ADD";
    rows.push_back(std::move(addSrcRow));

    for (const auto& m : coreStorageConfig_->customMounts()) {
        CoreSettingsRow mRow;
        mRow.kind = CoreSettingsRow::Kind::CustomMount;
        mRow.mountId = m.id;
        mRow.primaryLabel = "SOURCE: " + m.label;
        mRow.secondaryLabel = formatDisplayUri(m.rootUri);
        if (m.filenameEncoding.has_value()) {
            mRow.secondaryLabel += "  [ENC: " +
                std::string(kitfs::textEncodingKey(*m.filenameEncoding)) + "]";
        }
        if (auto parsed = kitfs::Uri::parse(m.rootUri); parsed.ok()) {
            mRow.rightMeta = std::string(kitfs::protocolBadge(parsed->protocol()));
            if (parsed->isRemote() && fileSystem_.credentials().hasSavedCredentialsForUri(*parsed)) {
                mRow.secondaryLabel += "  [SAVED LOGIN]";
            }
        } else {
            mRow.rightMeta = "MOUNT";
        }
        rows.push_back(std::move(mRow));
    }

    return rows;
}

void TvFrontendApp::updateControllerMapping(input::MappingWizard::TimePoint now, float elapsedSeconds) {
    if (currentScreen_ == TvScreen::ControlsWizard) {
        mappingWizard_.tick(now);
        finishControlsMappingIfReady();
    }
    if (currentScreen_ == TvScreen::NavigationSetup && navigationController_) navigationWizard_.tick(now);
    if (currentScreen_ == TvScreen::ControlsWizard || controllerTilt_ > 0) {
        const auto prompt = currentScreen_ == TvScreen::ControlsWizard && !keyboardSetup_
            ? mappingWizard_.currentAction() : std::nullopt;
        controllerTilt_ = ControllerDiagram::advanceTilt(controllerTilt_, elapsedSeconds, selectedConsole_,
            prompt ? std::optional{prompt->id} : std::nullopt);
    }
}

void TvFrontendApp::dispatchControllerInputBatch(const std::vector<input::WizardCaptureEvent>& captures,
    const std::vector<platform::PlatformUiEvent>& commands) {
    const bool wizard = currentScreen_ == TvScreen::ControlsWizard;
    const bool capturingController = wizard && mappingWizard_.state() != input::WizardState::Review;
    const bool capturingNavigation = currentScreen_ == TvScreen::NavigationSetup;
    if (wizard || capturingNavigation) {
        for (const auto& event : captures) dispatchControllerEvent(event);
    }
    for (const auto& command : commands) {
        if (wizard && currentScreen_ != TvScreen::ControlsWizard) continue;
        if (capturingNavigation && (currentScreen_ != TvScreen::NavigationSetup || !command.fromRemoteOrKeyboard)) continue;
        if (capturingNavigation && navigationController_ &&
            command.sourceDeviceId == navigationController_->runtimeId) continue;
        if (wizard && !command.fromRemoteOrKeyboard) {
            if (currentScreen_ != TvScreen::ControlsWizard) continue;
            if (capturingController) continue;
        }
        handleUiEvent(command);
    }
}

void TvFrontendApp::dispatchUiEvent(const platform::PlatformUiEvent& ev) {
    handleUiEvent(ev);
}

void TvFrontendApp::dispatchTextChar(char ch) {
    if (saveDialog_.mode == SaveDialogState::Mode::Name) typeSaveName(ch);
    else if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open) {
        handleAddSourceTextChar(ch);
    } else if (currentScreen_ == TvScreen::Cheats && cheatsFocusOnKeyboard_) {
        gameGenieKeyboard_.typeCharacter(ch);
    } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        browserView_->controller().handleTextInput(ch);
    }
}

void TvFrontendApp::dispatchBackspace() {
    if (saveDialog_.mode == SaveDialogState::Mode::Name) backspaceSaveName();
    else if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open) {
        handleAddSourceBackspace();
    } else if (currentScreen_ == TvScreen::Cheats && cheatsFocusOnKeyboard_) {
        gameGenieKeyboard_.backspace();
    } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        browserView_->controller().handleTextBackspace();
    }
}

void TvFrontendApp::renderSingleFrame() {
    renderFrame();
}

void TvFrontendApp::handleUiEvent(const platform::PlatformUiEvent& ev) {
    if (saveDialog_.mode != SaveDialogState::Mode::None) { handleSaveDialogInput(ev); return; }
    switch (currentScreen_) {
    case TvScreen::Loading:
        if (ev.command == platform::UiCommand::Back && loadingStage_.load() != LoadStage::Cancelling) cancelLoading_.store(true);
        break;
    case TvScreen::ConsoleLibrary: handleConsoleLibraryInput(ev); break;
    case TvScreen::ConsoleMenu: handleConsoleMenuInput(ev); break;
    case TvScreen::ConsoleGames:
    case TvScreen::ArchiveGames: handleConsoleGamesInput(ev); break;
    case TvScreen::LoadHistory: handleLoadHistoryInput(ev); break;
    case TvScreen::EmulatorSettings: handleEmulatorSettingsInput(ev); break;
    case TvScreen::GlobalSettings: handleGlobalSettingsInput(ev); break;
    case TvScreen::UsbControllers: handleUsbControllersInput(ev); break;
    case TvScreen::NavigationSetup: handleNavigationSetupInput(ev); break;
    case TvScreen::ControllerSetup: handleControllerSetupInput(ev); break;
    case TvScreen::ModifierButtons: handleModifierButtonsInput(ev); break;
    case TvScreen::VideoSettings: handleVideoSettingsInput(ev); break;
    case TvScreen::CoreSettings: handleCoreSettingsInput(ev); break;
    case TvScreen::FileBrowser: handleFileBrowserInput(ev); break;
    case TvScreen::AssignControllers: handleAssignControllersInput(ev); break;
    case TvScreen::ControlsWizard: handleControlsWizardInput(ev); break;
    case TvScreen::Cheats: handleCheatsInput(ev); break;
    case TvScreen::Playing: {
        const auto source = deviceRegistry_.findIdentity(ev.sourceDeviceId);
        const bool remote = ev.fromRemoteOrKeyboard || (source && source->kind == input::ControllerKind::TvRemote);
        if (remote && (ev.command == platform::UiCommand::Menu || ev.command == platform::UiCommand::Back)) {
            emulationHost_.pause();
            platform_.setAudioPaused(true);
            saveActiveBatteryRam();
            pauseMenuIndex_ = 0;
            pushScreen(TvScreen::PauseMenu);
        }
        break;
    }
    case TvScreen::PauseMenu: handlePauseMenuInput(ev); break;
    case TvScreen::DisconnectPrompt: handleDisconnectPromptInput(ev); break;
    }
}

void TvFrontendApp::handleConsoleLibraryInput(const platform::PlatformUiEvent& ev) {
    if (libraryActionsFocused_) {
        switch (ev.command) {
        case platform::UiCommand::Left:
        case platform::UiCommand::Back: libraryActionsFocused_ = false; return;
        case platform::UiCommand::Up:
            libraryActionIndex_ = (libraryActionIndex_ + kLibraryActionCount - 1) % kLibraryActionCount;
            return;
        case platform::UiCommand::Down:
        case platform::UiCommand::Right:
            libraryActionIndex_ = (libraryActionIndex_ + 1) % kLibraryActionCount;
            return;
        case platform::UiCommand::Select:
            if (libraryActionIndex_ == 0) {
                globalSettingsIndex_ = 0;
                pushScreen(TvScreen::GlobalSettings);
            }
            else openNavigationSetup(ev.sourceDeviceId);
            return;
        default: return;
        }
    }
    const int itemCount = static_cast<int>(kLibraryConsoleOrder.size());
    switch (ev.command) {
    case platform::UiCommand::Right:
    case platform::UiCommand::Menu:
        libraryActionsFocused_ = true;
        libraryActionIndex_ = 0;
        break;
    case platform::UiCommand::Up:
        consoleListIndex_ = (consoleListIndex_ + itemCount - 1) % itemCount;
        break;
    case platform::UiCommand::Down:
        consoleListIndex_ = (consoleListIndex_ + 1) % itemCount;
        break;
    case platform::UiCommand::Select: {
        const auto console = kLibraryConsoleOrder[static_cast<std::size_t>(consoleListIndex_)];
        selectedConsole_ = console;
        consoleMenuIndex_ = 0;
        gameListIndex_ = 0;
        gameListScroll_ = 0;
        statusBanner_.clear();
        if (const auto* core = registry_.defaultCoreForConsole(console)) {
            loadSelectedCore(*core);
        } else {
            statusBanner_ = "CORE NOT INSTALLED FOR " + std::string(adapters::consoleDisplayName(console));
        }
        pushScreen(TvScreen::ConsoleMenu);
        break;
    }
    case platform::UiCommand::Back:
        running_ = false;
        break;
    default:
        break;
    }
}

std::vector<storage::LibraryGameEntry> TvFrontendApp::currentGameList() const {
    if (currentScreen_ == TvScreen::ArchiveGames) return archiveGames_;
    const bool genesis = selectedConsole_ == adapters::ConsoleId::Genesis;
    if (!adapters::isGameBoyFamily(selectedConsole_) && !genesis) return libraryIndex_->gamesForConsole(selectedConsole_);
    std::vector<storage::LibraryGameEntry> games;
    if (genesis) {
        games = libraryIndex_->gamesForConsole(selectedConsole_);
        if (const auto* core = selectedCore()) {
            std::stable_partition(games.begin(), games.end(), [&](const auto& game) { return game.coreId == core->coreId; });
            for (auto& game : games)
                if (game.coreId != core->coreId && !(game.coreId.empty() && core->coreId == "ares_md"))
                    game.resumeAvailable = false;
        }
    } else {
        for (const auto console : adapters::kGameBoyConsoles) {
            auto entries = libraryIndex_->gamesForConsole(console);
            games.insert(games.end(), entries.begin(), entries.end());
        }
    }
    std::unordered_set<std::string> expandedArchives, seen;
    for (const auto& game : games)
        if (!game.identity.archiveMember.empty()) expandedArchives.insert(game.identity.effectiveUri());
    std::vector<storage::LibraryGameEntry> combined;
    for (const auto& game : games) {
        const auto uri = game.identity.effectiveUri();
        if (game.identity.archiveMember.empty() && expandedArchives.contains(uri)) continue;
        if (seen.insert(uri + "\n" + game.identity.archiveMember).second) combined.push_back(game);
    }
    std::sort(combined.begin(), combined.end(), [](const auto& a, const auto& b) { return a.title() < b.title(); });
    return combined;
}

void TvFrontendApp::handleConsoleGamesInput(const platform::PlatformUiEvent& ev) {
    const bool hasActions = currentScreen_ != TvScreen::ArchiveGames;
    if (hasActions && gameActionsFocused_) {
        switch (ev.command) {
        case platform::UiCommand::Left:
        case platform::UiCommand::Back: gameActionsFocused_ = false; return;
        case platform::UiCommand::Select: {
            const auto cores = registry_.coresForConsole(selectedConsole_);
            if (cores.size() == 1) openCoreRomsFolderPicker(cores.front().coreId);
            else openCoreSettings(selectedConsole_);
            return;
        }
        default: return;
        }
    }
    if (ev.command == platform::UiCommand::Back) { popScreen(); return; }
    if (hasActions && (ev.command == platform::UiCommand::Right || ev.command == platform::UiCommand::Menu)) {
        gameActionsFocused_ = true;
        return;
    }
    const auto games = currentGameList();
    const int count = static_cast<int>(games.size());
    if (!count) return;
    gameListIndex_ = std::clamp(gameListIndex_, 0, count - 1);
    if (ev.command == platform::UiCommand::Up) gameListIndex_ = (gameListIndex_ + count - 1) % count;
    else if (ev.command == platform::UiCommand::Down) gameListIndex_ = (gameListIndex_ + 1) % count;
    else if (ev.command == platform::UiCommand::Select) {
        const auto& game = games[static_cast<std::size_t>(gameListIndex_)];
        if (!game.fileAvailable) { statusBanner_ = "ROM FILE MISSING - CHECK OR CHANGE SOURCE DIRECTORY"; return; }
        prepareGameLaunch(game, true);
    }
    const auto size = platform_.outputSize();
    gameListScroll_ = MenuListLayout::forHeight(size.y > 0 ? size.y : kUiHeight).pageStart(gameListIndex_);
}

void TvFrontendApp::handleCoreSettingsInput(const platform::PlatformUiEvent& ev) {
    if (addSourceModal_.open) {
        handleAddSourceModalInput(ev);
        return;
    }

    const auto rows = buildCoreSettingsRows();
    const int count = static_cast<int>(rows.size());
    if (count == 0) {
        if (ev.command == platform::UiCommand::Back) {
            popScreen();
        }
        return;
    }
    coreSettingsIndex_ = std::clamp(coreSettingsIndex_, 0, count - 1);

    auto clampScroll = [&]() {
        const auto size = platform_.outputSize();
        const int kVisible = MenuListLayout::forHeight(size.y > 0 ? size.y : kUiHeight, 136, 88, 88, 12).visibleRows;
        if (coreSettingsIndex_ < coreSettingsScroll_) {
            coreSettingsScroll_ = coreSettingsIndex_;
        }
        if (coreSettingsIndex_ >= coreSettingsScroll_ + kVisible) {
            coreSettingsScroll_ = coreSettingsIndex_ - kVisible + 1;
        }
        const int maxScroll = std::max(0, count - kVisible);
        coreSettingsScroll_ = std::clamp(coreSettingsScroll_, 0, maxScroll);
    };

    switch (ev.command) {
    case platform::UiCommand::Up:
        coreSettingsIndex_ = (coreSettingsIndex_ + count - 1) % count;
        clampScroll();
        break;
    case platform::UiCommand::Down:
        coreSettingsIndex_ = (coreSettingsIndex_ + 1) % count;
        clampScroll();
        break;
    case platform::UiCommand::Left:
        if (rows[static_cast<std::size_t>(coreSettingsIndex_)].kind ==
            CoreSettingsRow::Kind::FilenameEncoding) {
            cycleFilenameEncoding(-1);
        }
        break;
    case platform::UiCommand::Right:
        if (rows[static_cast<std::size_t>(coreSettingsIndex_)].kind ==
            CoreSettingsRow::Kind::FilenameEncoding) {
            cycleFilenameEncoding(+1);
        }
        break;
    case platform::UiCommand::Select: {
        const auto& row = rows[static_cast<std::size_t>(coreSettingsIndex_)];
        switch (row.kind) {
        case CoreSettingsRow::Kind::CoreSetFolder:
            openCoreRomsFolderPicker(row.coreId);
            break;
        case CoreSettingsRow::Kind::CoreResetDefault: {
            coreStorageConfig_->clearCoreRomsFolder(row.coreId);
            coreStorageConfig_->save();
            rescanCoreFolder(row.coreId);
            const auto updatedRows = buildCoreSettingsRows();
            if (!updatedRows.empty()) {
                coreSettingsIndex_ = std::clamp(coreSettingsIndex_, 0, static_cast<int>(updatedRows.size()) - 1);
            }
            break;
        }
        case CoreSettingsRow::Kind::FilenameEncoding:
            cycleFilenameEncoding(+1);
            break;
        case CoreSettingsRow::Kind::AddSource:
            openAddSourceModal(false);
            break;
        case CoreSettingsRow::Kind::CustomMount:
            if (auto m = fileSystem_.findMount(row.mountId); m.has_value()) {
                const auto* core = selectedCore();
                if (!core) { statusBanner_ = "CORE NOT INSTALLED FOR THIS CONSOLE"; break; }
                openCoreRomsFolderPicker(core->coreId);
                if (browserView_) {
                    (void)browserView_->controller().openPath(m->rootUri);
                }
            }
            break;
        }
        break;
    }
    case platform::UiCommand::Menu:
    case platform::UiCommand::Start: {
        const auto& row = rows[static_cast<std::size_t>(coreSettingsIndex_)];
        if (row.kind == CoreSettingsRow::Kind::CoreSetFolder) {
            rescanCoreFolder(row.coreId);
        } else if (row.kind == CoreSettingsRow::Kind::CustomMount) {
            coreStorageConfig_->removeMount(row.mountId);
            coreStorageConfig_->save();
            fileSystem_.removeMount(row.mountId);
            statusBanner_ = "REMOVED SOURCE: " + row.primaryLabel;
            const auto updatedRows = buildCoreSettingsRows();
            if (!updatedRows.empty()) {
                coreSettingsIndex_ = std::clamp(coreSettingsIndex_, 0, static_cast<int>(updatedRows.size()) - 1);
            }
        }
        break;
    }
    case platform::UiCommand::Back:
        popScreen();
        break;
    default:
        break;
    }
}

std::vector<TvFrontendApp::AddSourceModalState::Field> TvFrontendApp::visibleAddSourceFields() const {
    const auto& proto = kSourceProtocols[static_cast<std::size_t>(addSourceModal_.protocolIndex)];
    std::vector<AddSourceModalState::Field> fields;
    fields.push_back(AddSourceModalState::Field::Protocol);
    fields.push_back(AddSourceModalState::Field::Label);
    fields.push_back(AddSourceModalState::Field::Location);
    if (proto.isRemote) {
        fields.push_back(AddSourceModalState::Field::Username);
        fields.push_back(AddSourceModalState::Field::Password);
        if (proto.isSmb) {
            fields.push_back(AddSourceModalState::Field::Domain);
        }
        fields.push_back(AddSourceModalState::Field::SaveCredentials);
        fields.push_back(AddSourceModalState::Field::FilenameEncoding);
    }
    fields.push_back(AddSourceModalState::Field::Submit);
    fields.push_back(AddSourceModalState::Field::Cancel);
    return fields;
}

std::string* TvFrontendApp::activeAddSourceTextBuffer() {
    if (!addSourceModal_.open) {
        return nullptr;
    }
    switch (addSourceModal_.focusedField) {
    case AddSourceModalState::Field::Label: return &addSourceModal_.label;
    case AddSourceModalState::Field::Location: return &addSourceModal_.location;
    case AddSourceModalState::Field::Username: return &addSourceModal_.username;
    case AddSourceModalState::Field::Password: return &addSourceModal_.password;
    case AddSourceModalState::Field::Domain: return &addSourceModal_.domain;
    default: return nullptr;
    }
}

void TvFrontendApp::handleAddSourceTextChar(char ch) {
    if (!addSourceModal_.open || ch < 32 || ch > 126) {
        return;
    }
    if (auto* buf = activeAddSourceTextBuffer()) {
        buf->push_back(ch);
    }
}

void TvFrontendApp::handleAddSourceBackspace() {
    if (!addSourceModal_.open) {
        return;
    }
    if (auto* buf = activeAddSourceTextBuffer(); buf && !buf->empty()) {
        buf->pop_back();
    }
}

void TvFrontendApp::handleAddSourceOskInput(const platform::PlatformUiEvent& ev) {
    const auto& rows = kitfs::ui::BrowserController::oskRows(addSourceModal_.oskUpper);
    const int totalRows = static_cast<int>(rows.size()) + 1;
    auto rowLen = [&](int r) -> int {
        if (r < static_cast<int>(rows.size())) {
            return static_cast<int>(rows[static_cast<std::size_t>(r)].size());
        }
        return 4;
    };

    switch (ev.command) {
    case platform::UiCommand::Up:
        addSourceModal_.oskRow = (addSourceModal_.oskRow + totalRows - 1) % totalRows;
        addSourceModal_.oskCol = std::min(addSourceModal_.oskCol, rowLen(addSourceModal_.oskRow) - 1);
        break;
    case platform::UiCommand::Down:
        addSourceModal_.oskRow = (addSourceModal_.oskRow + 1) % totalRows;
        addSourceModal_.oskCol = std::min(addSourceModal_.oskCol, rowLen(addSourceModal_.oskRow) - 1);
        break;
    case platform::UiCommand::Left: {
        const int len = rowLen(addSourceModal_.oskRow);
        addSourceModal_.oskCol = (addSourceModal_.oskCol + len - 1) % len;
        break;
    }
    case platform::UiCommand::Right: {
        const int len = rowLen(addSourceModal_.oskRow);
        addSourceModal_.oskCol = (addSourceModal_.oskCol + 1) % len;
        break;
    }
    case platform::UiCommand::Back:
        addSourceModal_.oskOpen = false;
        break;
    case platform::UiCommand::Select:
        if (addSourceModal_.oskRow < static_cast<int>(rows.size())) {
            const char ch = rows[static_cast<std::size_t>(addSourceModal_.oskRow)]
                                [static_cast<std::size_t>(addSourceModal_.oskCol)];
            handleAddSourceTextChar(ch);
        } else {
            switch (addSourceModal_.oskCol) {
            case 0: addSourceModal_.oskUpper = !addSourceModal_.oskUpper; break;
            case 1: handleAddSourceTextChar(' '); break;
            case 2: handleAddSourceBackspace(); break;
            case 3: addSourceModal_.oskOpen = false; break;
            default: break;
            }
        }
        break;
    default:
        break;
    }
}

void TvFrontendApp::submitAddSourceModal() {
    const auto& proto = kSourceProtocols[static_cast<std::size_t>(addSourceModal_.protocolIndex)];
    std::string rawLocation = trimCopy(addSourceModal_.location);
    if (rawLocation.empty()) {
        statusBanner_ = "ENTER A SERVER HOST/SHARE OR LOCAL PATH";
        return;
    }

    // Normalize Windows/SMB backslashes (e.g. \\192.168.1.50\Games -> 192.168.1.50/Games).
    if (proto.isRemote) {
        std::replace(rawLocation.begin(), rawLocation.end(), '\\', '/');
    }

    std::string fullUri = rawLocation;
    if (fullUri.find("://") == std::string::npos) {
        if (std::string_view(proto.scheme) == "file") {
            fullUri = kitfs::Uri::fromLocalPath(rawLocation).toString(false);
        } else {
            while (!rawLocation.empty() && rawLocation.front() == '/') {
                rawLocation.erase(rawLocation.begin());
            }
            fullUri = std::string(proto.scheme) + "://" + rawLocation;
        }
    }

    auto parsed = kitfs::Uri::parse(fullUri);
    if (!parsed) {
        statusBanner_ = "INVALID SOURCE URI: " + parsed.error().message;
        return;
    }

    if (parsed->isRemote() && parsed->host().empty()) {
        statusBanner_ = "INVALID SERVER HOST (EXAMPLE: 192.168.1.50/Games)";
        return;
    }

    kitfs::MountConfig mount;
    const std::string cleanLabel = trimCopy(addSourceModal_.label);
    if (!cleanLabel.empty()) {
        mount.label = cleanLabel;
    } else if (!parsed->host().empty()) {
        const std::string share = parsed->smbShare();
        mount.label = std::string(proto.displayName) + " " + parsed->host() +
            (share.empty() ? "" : ("/" + share));
    } else {
        mount.label = std::string(proto.displayName) + " " +
            (parsed->filename().empty() ? "Storage" : parsed->filename());
    }
    mount.id = sanitizeMountId(mount.label);
    mount.rootUri = parsed->withoutCredentials().toString(false);
    // Allow guest/anonymous SMB/FTP/WebDAV directly; KitFS automatically opens the TV Credentials
    // Modal whenever a server returns AuthRequired (or use entered session credentials below).
    mount.requiresCredentials = false;
    mount.readOnly = false;
    if (proto.isRemote && addSourceModal_.filenameEncodingIndex > 0) {
        const auto& encs = kitfs::supportedTextEncodings();
        const std::size_t idx = static_cast<std::size_t>(addSourceModal_.filenameEncodingIndex - 1);
        if (idx < encs.size()) {
            mount.filenameEncoding = encs[idx].encoding;
        }
    }

    const std::string cleanUser = trimCopy(addSourceModal_.username);
    const std::string cleanDomain = trimCopy(addSourceModal_.domain);
    if (!cleanUser.empty() || !addSourceModal_.password.empty() || !cleanDomain.empty()) {
        kitfs::Credentials creds;
        creds.username = cleanUser;
        creds.password = addSourceModal_.password;
        creds.domain = cleanDomain;
        creds.anonymous = false;
        fileSystem_.credentials().setForUri(*parsed, std::move(creds), addSourceModal_.saveCredentials);
    }

    std::string cfgErr;
    if (!coreStorageConfig_->upsertMount(mount, &cfgErr)) {
        statusBanner_ = "SOURCE ERROR: " + cfgErr;
        return;
    }
    coreStorageConfig_->save();
    (void)fileSystem_.addMount(mount);

    const bool openNow = addSourceModal_.openAfterAdd;
    addSourceModal_.open = false;
    addSourceModal_.oskOpen = false;
    statusBanner_ = "ADDED SOURCE: " + mount.label + " (" + parsed->displayString() + ")";

    if (openNow && currentScreen_ == TvScreen::FileBrowser && browserView_) {
        auto& ctrl = browserView_->controller();
        ctrl.openSourcesRoot();
        (void)ctrl.openPath(mount.rootUri);
    }
}

void TvFrontendApp::handleAddSourceModalInput(const platform::PlatformUiEvent& ev) {
    if (addSourceModal_.oskOpen) {
        handleAddSourceOskInput(ev);
        return;
    }

    const auto order = visibleAddSourceFields();
    int curIdx = 0;
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
        if (order[static_cast<std::size_t>(i)] == addSourceModal_.focusedField) {
            curIdx = i;
            break;
        }
    }
    const int fieldCount = static_cast<int>(order.size());

    auto ensureValidFocus = [&]() {
        const auto updated = visibleAddSourceFields();
        for (const auto f : updated) {
            if (f == addSourceModal_.focusedField) {
                return;
            }
        }
        addSourceModal_.focusedField = AddSourceModalState::Field::Protocol;
    };

    switch (ev.command) {
    case platform::UiCommand::Up:
        addSourceModal_.focusedField = order[static_cast<std::size_t>((curIdx + fieldCount - 1) % fieldCount)];
        break;
    case platform::UiCommand::Down:
        addSourceModal_.focusedField = order[static_cast<std::size_t>((curIdx + 1) % fieldCount)];
        break;
    case platform::UiCommand::Left:
        if (addSourceModal_.focusedField == AddSourceModalState::Field::Protocol) {
            const int n = static_cast<int>(kSourceProtocols.size());
            addSourceModal_.protocolIndex = (addSourceModal_.protocolIndex + n - 1) % n;
            ensureValidFocus();
        } else if (addSourceModal_.focusedField == AddSourceModalState::Field::SaveCredentials) {
            addSourceModal_.saveCredentials = !addSourceModal_.saveCredentials;
        } else if (addSourceModal_.focusedField == AddSourceModalState::Field::FilenameEncoding) {
            const int eCount = static_cast<int>(kitfs::supportedTextEncodings().size()) + 1;
            addSourceModal_.filenameEncodingIndex =
                (addSourceModal_.filenameEncodingIndex + eCount - 1) % eCount;
        }
        break;
    case platform::UiCommand::Right:
        if (addSourceModal_.focusedField == AddSourceModalState::Field::Protocol) {
            const int n = static_cast<int>(kSourceProtocols.size());
            addSourceModal_.protocolIndex = (addSourceModal_.protocolIndex + 1) % n;
            ensureValidFocus();
        } else if (addSourceModal_.focusedField == AddSourceModalState::Field::SaveCredentials) {
            addSourceModal_.saveCredentials = !addSourceModal_.saveCredentials;
        } else if (addSourceModal_.focusedField == AddSourceModalState::Field::FilenameEncoding) {
            const int eCount = static_cast<int>(kitfs::supportedTextEncodings().size()) + 1;
            addSourceModal_.filenameEncodingIndex =
                (addSourceModal_.filenameEncodingIndex + 1) % eCount;
        }
        break;
    case platform::UiCommand::Select:
        switch (addSourceModal_.focusedField) {
        case AddSourceModalState::Field::Protocol: {
            const int n = static_cast<int>(kSourceProtocols.size());
            addSourceModal_.protocolIndex = (addSourceModal_.protocolIndex + 1) % n;
            ensureValidFocus();
            break;
        }
        case AddSourceModalState::Field::SaveCredentials:
            addSourceModal_.saveCredentials = !addSourceModal_.saveCredentials;
            break;
        case AddSourceModalState::Field::FilenameEncoding: {
            const int eCount = static_cast<int>(kitfs::supportedTextEncodings().size()) + 1;
            addSourceModal_.filenameEncodingIndex =
                (addSourceModal_.filenameEncodingIndex + 1) % eCount;
            break;
        }
        case AddSourceModalState::Field::Label:
        case AddSourceModalState::Field::Location:
        case AddSourceModalState::Field::Username:
        case AddSourceModalState::Field::Password:
        case AddSourceModalState::Field::Domain:
            addSourceModal_.oskOpen = true;
            addSourceModal_.oskRow = 1;
            addSourceModal_.oskCol = 0;
            break;
        case AddSourceModalState::Field::Submit:
            submitAddSourceModal();
            break;
        case AddSourceModalState::Field::Cancel:
            addSourceModal_.open = false;
            break;
        }
        break;
    case platform::UiCommand::Back:
        addSourceModal_.open = false;
        break;
    default:
        break;
    }
}

void TvFrontendApp::handleAddSourceModalPointer(const kit2d::PointerEvent& ptr) {
    if (!addSourceModal_.open || !ptr.leftClick) {
        return;
    }
    const auto outSize = platform_.outputSize();
    const int w = outSize.x > 0 ? outSize.x : kUiWidth;
    const int h = outSize.y > 0 ? outSize.y : kUiHeight;
    const auto& proto = kSourceProtocols[static_cast<std::size_t>(addSourceModal_.protocolIndex)];
    const int fieldRows = proto.isRemote ? (proto.isSmb ? 8 : 7) : 3;
    const auto form = SourceFormLayout::forScreen(w, h, fieldRows, addSourceModal_.oskOpen);
    const int mw = form.width, mx = form.x;

    const auto fields = visibleAddSourceFields();
    int fy = form.fieldTop;
    for (const auto f : fields) {
        if (f == AddSourceModalState::Field::Submit || f == AddSourceModalState::Field::Cancel) {
            continue;
        }
        if (addSourceModal_.oskOpen && f != addSourceModal_.focusedField) continue;
        const kit2d::Rect box { mx + 340, fy, mw - 368, 44 };
        if (pointInRect(ptr.x, ptr.y, box)) {
            addSourceModal_.focusedField = f;
            addSourceModal_.oskOpen = false;
            if (f == AddSourceModalState::Field::Protocol) {
                const int n = static_cast<int>(kSourceProtocols.size());
                addSourceModal_.protocolIndex = (addSourceModal_.protocolIndex + 1) % n;
            } else if (f == AddSourceModalState::Field::SaveCredentials) {
                addSourceModal_.saveCredentials = !addSourceModal_.saveCredentials;
            } else if (f == AddSourceModalState::Field::FilenameEncoding) {
                const int eCount = static_cast<int>(kitfs::supportedTextEncodings().size()) + 1;
                addSourceModal_.filenameEncodingIndex =
                    (addSourceModal_.filenameEncodingIndex + 1) % eCount;
            }
            return;
        }
        fy += SourceFormLayout::rowStride;
    }

    const int btnY = form.buttonsY;
    const int btnW = (mw - 76) / 2;
    if (pointInRect(ptr.x, ptr.y, { mx + 28, btnY, btnW, 44 })) {
        submitAddSourceModal();
        return;
    }
    if (pointInRect(ptr.x, ptr.y, { mx + 48 + btnW, btnY, btnW, 44 })) {
        addSourceModal_.open = false;
        addSourceModal_.oskOpen = false;
        return;
    }

    if (addSourceModal_.oskOpen) {
        const auto& rows = kitfs::ui::BrowserController::oskRows(addSourceModal_.oskUpper);
        const int oskY = btnY + 56;
        const int keyH = SourceFormLayout::keyHeight;
        const int keyGap = 4;
        for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
            const auto& rowStr = rows[static_cast<std::size_t>(r)];
            const int cols = static_cast<int>(rowStr.size());
            const int keyW = (mw - 56 - keyGap * (cols - 1)) / cols;
            for (int c = 0; c < cols; ++c) {
                const kit2d::Rect kr { mx + 28 + c * (keyW + keyGap), oskY + r * (keyH + keyGap), keyW, keyH };
                if (pointInRect(ptr.x, ptr.y, kr)) {
                    handleAddSourceTextChar(rowStr[static_cast<std::size_t>(c)]);
                    return;
                }
            }
        }
        const int utilRow = static_cast<int>(rows.size());
        const int utilW = (mw - 56 - keyGap * 3) / 4;
        const int utilY = oskY + utilRow * (keyH + keyGap);
        for (int c = 0; c < 4; ++c) {
            const kit2d::Rect kr { mx + 28 + c * (utilW + keyGap), utilY, utilW, keyH };
            if (pointInRect(ptr.x, ptr.y, kr)) {
                switch (c) {
                case 0: addSourceModal_.oskUpper = !addSourceModal_.oskUpper; break;
                case 1: handleAddSourceTextChar(' '); break;
                case 2: handleAddSourceBackspace(); break;
                case 3: addSourceModal_.oskOpen = false; break;
                default: break;
                }
                return;
            }
        }
    }
}

void TvFrontendApp::handleFileBrowserInput(const platform::PlatformUiEvent& ev) {
    if (addSourceModal_.open) {
        handleAddSourceModalInput(ev);
        return;
    }
    if (!browserView_) {
        popScreen();
        return;
    }

    auto& ctrl = browserView_->controller();
    const bool inModal = ctrl.hasOverlay();

    if (!statusBanner_.empty() && ev.command != platform::UiCommand::None) {
        statusBanner_.clear();
    }

    switch (ev.command) {
    case platform::UiCommand::Up:
        ctrl.handleCommand(kitfs::ui::NavCommand::Up);
        break;
    case platform::UiCommand::Down:
        ctrl.handleCommand(kitfs::ui::NavCommand::Down);
        break;
    case platform::UiCommand::Left:
        ctrl.handleCommand(kitfs::ui::NavCommand::Left);
        break;
    case platform::UiCommand::Right:
        ctrl.handleCommand(kitfs::ui::NavCommand::Right);
        break;
    case platform::UiCommand::Select:
        ctrl.handleCommand(kitfs::ui::NavCommand::Confirm);
        break;
    case platform::UiCommand::Back:
        ctrl.handleCommand(kitfs::ui::NavCommand::Back);
        break;
    case platform::UiCommand::Start:
        if (!inModal && browserContext_.purpose == BrowserPurpose::SelectCoreRomsFolder) {
            ctrl.selectTargetDirectory();
        }
        break;
    case platform::UiCommand::Menu:
        if (ctrl.focusPane() == kitfs::ui::FocusPane::SettingsRail) { ctrl.closeSettings(); break; }
        if (!inModal) {
            popScreen();
        }
        break;
    default:
        break;
    }
}

void TvFrontendApp::handleAssignControllersInput(const platform::PlatformUiEvent& ev) {
    if (!ev.fromRemoteOrKeyboard && ev.sourceDeviceId != 0) {
        std::optional<input::AssignmentResult> result;
        switch (ev.command) {
        case platform::UiCommand::Left: result = portAssigner_.moveLeft(ev.sourceDeviceId); break;
        case platform::UiCommand::Right: result = portAssigner_.moveRight(ev.sourceDeviceId); break;
        case platform::UiCommand::Up: result = portAssigner_.moveUp(ev.sourceDeviceId); break;
        case platform::UiCommand::Down: result = portAssigner_.moveDown(ev.sourceDeviceId); break;
        default: break;
        }
        if (result) {
            statusBanner_ = *result == input::AssignmentResult::SlotOccupied
                ? "SLOT OCCUPIED - MOVE EXISTING PLAYER FIRST" : "";
            return;
        }
    }

    if (ev.command == platform::UiCommand::Start || ev.command == platform::UiCommand::Select) {
        if (!portAssigner_.canStartGame()) {
            statusBanner_ = "ASSIGN A CONTROLLER OR KEYBOARD TO PLAYER 1";
            return;
        }
        if (activeGame_.has_value()) {
            profileStore_->savePortPreferences(
                selectedConsole_,
                activeGame_->identity.gameId,
                portAssigner_.exportPreferences()
            );
        }
        if (assignmentReturnsToPause_) {
            assignmentReturnsToPause_ = false;
            pauseMenuIndex_ = 0;
            setRootScreen(TvScreen::PauseMenu);
            statusBanner_ = "CONTROLLERS READY - CHOOSE RESUME TO PLAY";
        } else if (emulationHost_.state() == host::HostState::GameLoadedPaused) {
            resumeGameplay();
        } else {
            startLoadedGameSession();
        }
        return;
    }

    if (ev.command == platform::UiCommand::Back) {
        if (assignmentReturnsToPause_) {
            assignmentReturnsToPause_ = false;
            pauseMenuIndex_ = 0;
            setRootScreen(TvScreen::PauseMenu);
        } else popScreen();
    }
}

bool TvFrontendApp::confirmControlsMapping() {
    if (!mappingWizard_.readyToConfirm()) {
        statusBanner_ = mappingWizard_.lastStatusMessage();
        for (const auto& action : mappingWizard_.actions()) {
            if (action.required && !mappingWizard_.workingProfile().bindingFor(action.id)) {
                mappingWizard_.retestAction(action.id);
                break;
            }
        }
        return false;
    }
    auto updated = profileMemory_;
    updated.upsert(mappingWizard_.workingProfile());
    const auto& source = mappingWizard_.workingProfile();
    if (adapters::isGameBoyFamily(source.console)) {
        for (const auto console : adapters::kGameBoyConsoles) {
            if (console == source.console) continue;
            auto target = profileMemory_.resolve(console, mappingWizard_.targetDevice(), source.gameId);
            target.controllerTypeKey = source.controllerTypeKey;
            target.individualDeviceKey = source.individualDeviceKey;
            target.gameId = source.gameId;
            if (const auto modifier = input::modifierIndex(mappingWizard_.section())) {
                target.modifierButtons[*modifier] = source.modifierButtons[*modifier];
            } else for (const auto& action : mappingWizard_.actions()) {
                if (const auto binding = source.bindingFor(action.id))
                    target.setBinding(action.id, *binding, source.modifiersFor(action.id));
                else target.clearBinding(action.id);
            }
            if (mappingWizard_.section() == input::MappingSection::Analog || mappingWizard_.section() == input::MappingSection::All) {
                target.calibration = source.calibration;
                target.analogEnabled = source.analogEnabled;
                target.analogDpadEnabled = source.analogDpadEnabled;
            }
            if (mappingWizard_.section() == input::MappingSection::Buttons || mappingWizard_.section() == input::MappingSection::All)
                target.turboSpeed = source.turboSpeed;
            updated.upsert(std::move(target));
        }
    }
    std::string error;
    if (!profileStore_->saveProfiles(updated.allProfiles(), &error)) {
        statusBanner_ = "CONTROLLER SAVE FAILED: " + error;
        return false;
    }
    profileMemory_ = std::move(updated);
    mappingWizard_.confirm();
    statusBanner_ = "CONTROLLER MAPPING SAVED";
    popScreen();
    return true;
}

void TvFrontendApp::finishControlsMappingIfReady() {
    if (currentScreen_ != TvScreen::ControlsWizard) return;
    if (mappingWizard_.state() == input::WizardState::Canceled) {
        statusBanner_ = "CONTROLLER MAPPING CANCELED";
        popScreen();
        return;
    }
    if (mappingWizard_.state() != input::WizardState::Review) {
        mappingAutoSaveAttempted_ = false;
        return;
    }
    if (mappingWizard_.awaitingRelease() || mappingAutoSaveAttempted_) return;
    // Save once after release. A failed disk write can be retried explicitly
    // without hammering storage on every UI frame.
    mappingAutoSaveAttempted_ = true;
    confirmControlsMapping();
}

void TvFrontendApp::handleControlsWizardInput(const platform::PlatformUiEvent& ev) {
    if (!ev.fromRemoteOrKeyboard && ev.sourceDeviceId != mappingWizard_.targetDevice().runtimeId) return;
    if (!ev.fromRemoteOrKeyboard && mappingWizard_.state() != input::WizardState::Review) return;
    if (ev.command == platform::UiCommand::Back) {
        mappingWizard_.cancel();
        popScreen();
        return;
    }

    if (ev.command == platform::UiCommand::Select &&
        mappingWizard_.state() == input::WizardState::Review) {
        confirmControlsMapping();
        return;
    }

    if (mappingWizard_.state() == input::WizardState::Review &&
        (ev.command == platform::UiCommand::Up || ev.command == platform::UiCommand::Down)) {
        if (mappingWizard_.section() != input::MappingSection::Analog && !input::modifierIndex(mappingWizard_.section()))
            mappingWizard_.cycleTurboSpeed(ev.command == platform::UiCommand::Up ? 1 : -1);
        return;
    }

    if (ev.command == platform::UiCommand::Menu && ev.fromRemoteOrKeyboard) {
        if (mappingWizard_.section() != input::MappingSection::Analog && !input::modifierIndex(mappingWizard_.section()))
            mappingWizard_.cycleTurboSpeed(1);
        return;
    }

    if (ev.command == platform::UiCommand::Right && ev.fromRemoteOrKeyboard) {
        mappingWizard_.skipCurrent();
    } else if (ev.command == platform::UiCommand::Left && ev.fromRemoteOrKeyboard) {
        mappingWizard_.goBack();
    }
    finishControlsMappingIfReady();
}

void TvFrontendApp::handleCheatsInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    if (!adapter || !cheatGame_) return;
    auto persist = [&]() {
        std::string error;
        if (!cheatStore_->saveGameCheats(selectedConsole_, cheatGame_->identity.gameId, activeGameCheats_, &error)) {
            statusBanner_ = "CHEATS SAVE FAILED: " + error;
            return;
        }
        if (activeGame_ && activeGame_->identity.gameId == cheatGame_->identity.gameId &&
            (emulationHost_.state() == host::HostState::GameLoadedPaused || emulationHost_.state() == host::HostState::Running)) {
            std::vector<std::string> errors;
            emulationHost_.applyCheatGroups(activeGameCheats_, &errors);
            if (!errors.empty()) statusBanner_ = errors.front();
        }
    };
    if (ev.command == UiCommand::Back || (ev.command == UiCommand::Start && cheatsFocusOnKeyboard_)) {
        if (cheatsFocusOnKeyboard_) {
            cheatsFocusOnKeyboard_ = false;
            composingCheat_.reset();
            gameGenieKeyboard_.clearInput();
        } else {
            persist();
            popScreen();
        }
        return;
    }
    if (ev.command == UiCommand::Menu) {
        composingCheat_.reset();
        gameGenieKeyboard_.clearInput();
        cheatsFocusOnKeyboard_ = true;
        return;
    }
    if (!cheatsFocusOnKeyboard_) {
        const int count = static_cast<int>(activeGameCheats_.size()) + 1;
        cheatSelectionIndex_ = std::clamp(cheatSelectionIndex_, 0, count - 1);
        switch (ev.command) {
        case UiCommand::Up: cheatSelectionIndex_ = (cheatSelectionIndex_ + count - 1) % count; break;
        case UiCommand::Down: cheatSelectionIndex_ = (cheatSelectionIndex_ + 1) % count; break;
        case UiCommand::Select:
            if (cheatSelectionIndex_ == count - 1) {
                composingCheat_.reset();
                cheatsFocusOnKeyboard_ = true;
            } else {
                auto& group = activeGameCheats_[static_cast<std::size_t>(cheatSelectionIndex_)];
                group.enabled = !group.enabled;
                persist();
            }
            break;
        case UiCommand::Right:
            if (cheatSelectionIndex_ < count - 1) {
                composingCheat_ = static_cast<std::size_t>(cheatSelectionIndex_);
                gameGenieKeyboard_.clearInput();
                cheatsFocusOnKeyboard_ = true;
            }
            break;
        case UiCommand::Left:
            if (cheatSelectionIndex_ < count - 1) {
                activeGameCheats_.erase(activeGameCheats_.begin() + cheatSelectionIndex_);
                persist();
            }
            break;
        default: break;
        }
        return;
    }
    switch (ev.command) {
    case UiCommand::Up: gameGenieKeyboard_.moveUp(); break;
    case UiCommand::Down: gameGenieKeyboard_.moveDown(); break;
    case UiCommand::Left: gameGenieKeyboard_.moveLeft(); break;
    case UiCommand::Right: gameGenieKeyboard_.moveRight(); break;
    case UiCommand::Select: {
        std::string code;
        if (!gameGenieKeyboard_.activate(*adapter, code)) break;
        if (!composingCheat_) {
            adapters::CheatGroup group;
            unsigned nextId = 1;
            do { group.id = "custom_" + std::to_string(nextId++); }
            while (std::any_of(activeGameCheats_.begin(), activeGameCheats_.end(),
                [&](const auto& existing) { return existing.id == group.id; }));
            group.name = "Custom Cheat " + std::to_string(nextId - 1);
            group.enabled = true;
            group.format = adapter->profile().supportedCheatFormats.front();
            activeGameCheats_.push_back(std::move(group));
            composingCheat_ = activeGameCheats_.size() - 1;
            cheatSelectionIndex_ = static_cast<int>(*composingCheat_);
        }
        auto& codes = activeGameCheats_[*composingCheat_].codes;
        if (std::find(codes.begin(), codes.end(), code) == codes.end()) codes.push_back(code);
        persist();
        break;
    }
    default: break;
    }
}

void TvFrontendApp::handleDisconnectPromptInput(const platform::PlatformUiEvent& ev) {
    if (ev.command == platform::UiCommand::Select) {
        // Assign Controllers allows choosing a replacement pad without re-pairing order.
        pushScreen(TvScreen::AssignControllers);
    } else if (ev.command == platform::UiCommand::Back) {
        exitGameToLibrary();
    }
}

void TvFrontendApp::openControlsWizardFromCurrentContext(input::DeviceRuntimeId sourceDeviceId) {
    if (!registry_.findAdapter(selectedConsole_)) return;
    setupController_.reset();
    if (sourceDeviceId != 0) {
        const auto device = deviceRegistry_.findIdentity(sourceDeviceId);
        if (device && device->kind == input::ControllerKind::Gamepad) setupController_ = *device;
    }
    controllerSetupSection_ = 0;
    controllerTilt_ = 0;
    keyboardSetup_ = !setupController_ && deviceRegistry_.isConnected(input::kKeyboardControllers[0]);
    if (keyboardSetup_) setupController_ = deviceRegistry_.findIdentity(input::kKeyboardControllers[0]);
    pushScreen(TvScreen::ControllerSetup);
}

void TvFrontendApp::openCheatsFromCurrentContext() {
    if (activeGame_ && (currentScreen_ == TvScreen::PauseMenu)) {
        cheatGame_ = activeGame_;
        activeGameCheats_ = cheatStore_->loadGameCheats(selectedConsole_, cheatGame_->identity.gameId);
    }
    if (!cheatGame_) { statusBanner_ = "CHOOSE A GAME FIRST"; return; }
    composingCheat_.reset();
    cheatsFocusOnKeyboard_ = false;
    cheatSelectionIndex_ = 0;
    if (const auto* adapter = registry_.findAdapter(selectedConsole_)) {
        if (adapter->profile().supportedCheatFormats.empty()) { statusBanner_ = "THIS CORE HAS NO SUPPORTED CHEAT FORMAT"; return; }
        gameGenieKeyboard_.configure(adapter->cheatKeyboardSpec());
    }
    pushScreen(TvScreen::Cheats);
}

storage::StorageLayout TvFrontendApp::storageForCore(const std::string& coreId) const {
    if (coreId == "clownmdemu")
        return storage::StorageLayout::fromSplitRoots(
            storageLayout_.persistentRoot / "core-data" / coreId, storageLayout_.cacheableRoot);
    return storageLayout_;
}

storage::SaveManager TvFrontendApp::savesForCore(const std::string& coreId) const {
    return storage::SaveManager(storageForCore(coreId));
}

void TvFrontendApp::saveActiveBatteryRam() {
    if (!activeGame_.has_value()) {
        return;
    }
    const auto ram = emulationHost_.readSaveRam();
    if (!ram.empty()) {
        std::string error;
        if (!savesForCore(activeCoreId_).writeBatterySave(selectedConsole_, activeGame_->identity.gameId, ram, &error))
            statusBanner_ = "BATTERY SAVE FAILED: " + error;
    }
}

bool TvFrontendApp::saveHistoryEntry() {
    if (!activeGame_.has_value()) {
        return false;
    }
    std::string err;
    auto coreState = emulationHost_.serializeState(&err);
    if (coreState.empty()) {
        statusBanner_ = "SAVE STATE FAILED: " + err;
        return false;
    }

    storage::SaveStateRecord record;
    record.metadata.coreId = activeCoreId_;
    record.metadata.coreVersion = emulationHost_.coreVersion();
    record.metadata.gameId = activeGame_->identity.gameId;
    record.metadata.romSha256 = activeGame_->identity.contentSha256;
    record.metadata.timestampUnix = nowUnixSeconds();

    const auto shot = emulationHost_.videoBuffer().snapshot();
    record.metadata.screenshotWidth = shot.width;
    record.metadata.screenshotHeight = shot.height;
    record.metadata.screenshotRgba = shot.rgbaPixels;
    record.coreState = std::move(coreState);

    const auto entry = savesForCore(activeCoreId_).appendSaveState(selectedConsole_, std::move(record), emulatorSettings_->saveLimit(selectedConsole_), &err);
    if (!entry) {
        statusBanner_ = "SAVE STATE WRITE FAILED: " + err;
        return false;
    }
    libraryIndex_->recordPlayed(activeGame_->identity.gameId, nowUnixSeconds(), true);
    libraryIndex_->saveIndex();
    statusBanner_ = "SAVED NEW ENTRY " + std::to_string(*entry + 1);
    const auto history = savesForCore(activeCoreId_).listSaveStateSlots(selectedConsole_, activeGame_->identity.gameId);
    const auto saved = std::find_if(history.begin(), history.end(), [&](const auto& item) { return item.slotIndex == *entry; });
    if (saved != history.end()) lastSavedEntry_ = *saved;
    return true;
}

bool TvFrontendApp::loadQuickStateSlot(int slotIndex) {
    if (!activeGame_.has_value()) {
        return false;
    }
    std::string err;
    const auto record = savesForCore(activeCoreId_).readSaveState(
        selectedConsole_,
        activeGame_->identity.gameId,
        slotIndex,
        activeCoreId_,
        activeGame_->identity.contentSha256,
        &err
    );
    if (!record.has_value()) {
        statusBanner_ = err;
        return false;
    }
    // Keep the selected payload in memory before rotating: a limit of one may remove its file.
    if (!saveHistoryEntry()) return false;
    if (!emulationHost_.unserializeState(record->coreState, &err)) {
        statusBanner_ = err;
        return false;
    }
    return true;
}

void TvFrontendApp::exitGameToLibrary() {
    emulationHost_.pause();
    platform_.setAudioPaused(true);
    saveActiveBatteryRam();
    if (activeGame_ && emulationHost_.state() == host::HostState::GameLoadedPaused) {
        const auto error = saveSessionResume(emulationHost_, savesForCore(activeCoreId_), *activeGame_, activeCoreId_);
        if (!error.empty()) statusBanner_ = error;
    }
    emulationHost_.unloadRom();
    emulationHost_.unloadCore();
    preparedRom_.reset();
    controllerJoinPending_ = assignmentReturnsToPause_ = false;
    activeGame_.reset();
    romArchive_.reset();
    romArchiveUri_.clear();
    archiveGames_.clear();
    setRootScreen(TvScreen::ConsoleLibrary);
}

void TvFrontendApp::renderFrame() {
    if (currentScreen_ == TvScreen::Playing &&
        emulationHost_.videoBuffer().copyLatest(scratchVideoFrame_, lastPresentedFrame_))
        platform_.uploadEmulatorFrame(scratchVideoFrame_);
    auto& g = platform_.graphics();
    const auto outSize = platform_.outputSize();
    const int w = outSize.x > 0 ? outSize.x : kUiWidth;
    const int h = outSize.y > 0 ? outSize.y : kUiHeight;
    uiViewport_.update(w, h);

    g.setColor(13, 27, 42, 255);
    g.clear();

    switch (currentScreen_) {
    case TvScreen::Loading: renderLoading(g, w, h); break;
    case TvScreen::ConsoleLibrary: renderConsoleLibrary(g, w, h); break;
    case TvScreen::ConsoleMenu: renderConsoleMenu(g, w, h); break;
    case TvScreen::ConsoleGames:
    case TvScreen::ArchiveGames: renderConsoleGames(g, w, h); break;
    case TvScreen::LoadHistory: renderLoadHistory(g, w, h); break;
    case TvScreen::EmulatorSettings: renderEmulatorSettings(g, w, h); break;
    case TvScreen::GlobalSettings: renderGlobalSettings(g, w, h); break;
    case TvScreen::UsbControllers: renderUsbControllers(g, w, h); break;
    case TvScreen::NavigationSetup: renderNavigationSetup(g, w, h); break;
    case TvScreen::ControllerSetup: renderControllerSetup(g, w, h); break;
    case TvScreen::ModifierButtons: renderModifierButtons(g, w, h); break;
    case TvScreen::VideoSettings: renderVideoSettings(g, w, h); break;
    case TvScreen::CoreSettings:
        renderCoreSettings(g, w, h);
        if (addSourceModal_.open) {
            renderAddSourceModal(g, w, h);
        }
        break;
    case TvScreen::FileBrowser:
        renderFileBrowser(g, w, h);
        if (addSourceModal_.open) {
            renderAddSourceModal(g, w, h);
        }
        break;
    case TvScreen::AssignControllers: renderAssignControllers(g, w, h); break;
    case TvScreen::ControlsWizard: renderControlsWizard(g, w, h); break;
    case TvScreen::Cheats: renderCheats(g, w, h); break;
    case TvScreen::Playing: renderPlaying(g, w, h); break;
    case TvScreen::PauseMenu:
        renderPlaying(g, w, h);
        renderPauseOverlay(g, w, h);
        break;
    case TvScreen::DisconnectPrompt:
        renderPlaying(g, w, h);
        renderDisconnectOverlay(g, w, h);
        break;
    }

    if (saveDialog_.mode != SaveDialogState::Mode::None) renderSaveDialog(g, w, h);
    if (!statusBanner_.empty()) {
        g.setColor(18, 36, 56, 235);
        g.fillRect({ 40, h - 48, w - 80, 40 });
        BitmapFont::drawText(g, truncateText(statusBanner_.value(), 92), 56, h - 42, 45, 212, 191);
    }

    g.present();
}

void TvFrontendApp::renderConsoleLibrary(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "SELECT CONSOLE", 64, 42, 241, 245, 249);
    const int actionWidth = std::max(360, w / 3);
    const int rowW = w - 128 - actionWidth - 24;
    const auto layout = MenuListLayout::forHeight(h);
    const int first = layout.pageStart(consoleListIndex_);
    const int end = std::min(static_cast<int>(kLibraryConsoleOrder.size()), first + layout.visibleRows);
    for (int i = first; i < end; ++i) {
        const int y = layout.rowY(i - first);
        drawCard(g, {64, y, rowW, layout.rowHeight}, i == consoleListIndex_ && !libraryActionsFocused_);
        BitmapFont::drawText(g, adapters::consoleMenuName(kLibraryConsoleOrder[static_cast<std::size_t>(i)]),
            86, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 241, 245, 249);
    }
    const int ax = w - 64 - actionWidth;
    BitmapFont::drawText(g, "ACTIONS", ax, 42, 241, 245, 249);
    for (int i = 0; i < kLibraryActionCount; ++i) {
        const int y = layout.top + i * 120;
        const bool focused = libraryActionsFocused_ && libraryActionIndex_ == i;
        drawCard(g, {ax, y, actionWidth, 104}, focused, focused);
        const bool singleLine = kLibraryActionLabels[i][1][0] == '\0';
        BitmapFont::drawText(g, kLibraryActionLabels[i][0], ax + 16, y + (singleLine ? 36 : 18), 241, 245, 249);
        if (!singleLine)
            BitmapFont::drawText(g, kLibraryActionLabels[i][1], ax + 16, y + 54, 241, 245, 249);
    }
    BitmapFont::drawText(g, libraryActionsFocused_ ? "UP/DOWN: ACTION  OK: OPEN  LEFT: CONSOLES" :
        "UP/DOWN: SELECT  OK: OPEN  RIGHT: ACTIONS  BACK: EXIT", 64, h - 74, 148, 163, 184);
}

void TvFrontendApp::renderConsoleGames(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, std::string(adapters::consoleMenuName(selectedConsole_)) + " / ROMS", 64, 42, 241, 245, 249);
    const bool hasActions = currentScreen_ != TvScreen::ArchiveGames;
    const int actionWidth = hasActions ? std::max(360, w / 3) : 0;
    const int rowW = w - 128 - (hasActions ? actionWidth + 24 : 0);

    const auto* defCore = selectedCore();
    std::string headerSub = "ROMS";
    if (defCore) {
        const std::string folderUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
            defCore->coreId,
            selectedConsole_
        );
        const std::string prefix = "CORE: " + defCore->displayName + "  |  ROMS: ";
        headerSub = prefix + BitmapFont::fitTextSuffix(formatDisplayUri(folderUri),
            rowW - BitmapFont::measureWidth(prefix));
    }
    if (adapters::isGameBoyFamily(selectedConsole_)) headerSub = "CORE: mGBA  |  GAME BOY / COLOR / ADVANCE";
    if (currentScreen_ == TvScreen::ArchiveGames) headerSub = "CHOOSE A GAME FROM THIS ZIP ARCHIVE";
    BitmapFont::drawText(g, BitmapFont::fitText(headerSub, rowW), 64, 88, 148, 163, 184);

    const auto games = currentGameList();
    const int gameCount = static_cast<int>(games.size());
    const int totalItems = gameCount;
    const auto layout = MenuListLayout::forHeight(h);
    gameListIndex_ = std::clamp(gameListIndex_, 0, std::max(0, totalItems - 1));
    gameListScroll_ = layout.pageStart(gameListIndex_);
    const int statusX = 64 + rowW - 200;
    int y = layout.top;
    const int startIdx = gameListScroll_;
    const int endIdx = std::min(totalItems, startIdx + layout.visibleRows);

    for (int i = startIdx; i < endIdx; ++i) {
        const bool focused = (i == gameListIndex_) && !gameActionsFocused_;
        drawCard(g, { 64, y, rowW, layout.rowHeight }, focused, focused);

        if (i < gameCount) {
            const auto& game = games[static_cast<std::size_t>(i)];
            std::string label = game.title();
            if (auto parsed = kitfs::Uri::parse(game.identity.effectiveUri());
                parsed.ok() && parsed->isRemote()) {
                label = "[" + std::string(kitfs::protocolBadge(parsed->protocol())) + "] " + label;
            }
            BitmapFont::drawText(g, BitmapFont::fitText(label, rowW - 248), 86, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 241, 245, 249);

            const char* status = !game.fileAvailable
                ? "MISSING"
                : (game.resumeAvailable ? "RESUME" : "READY");
            const std::string type = adapters::isGameBoyFamily(game.identity.console)
                ? (game.identity.console == adapters::ConsoleId::Gba ? "GBA / " : game.identity.console == adapters::ConsoleId::GameBoyColor ? "GBC / " : "GB / ") : "";
            BitmapFont::drawText(g, type + status, statusX, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 203, 213, 225);
        }

        y += layout.rowHeight + layout.rowGap;
    }

    if (hasActions) {
        const int ax = w - 64 - actionWidth;
        BitmapFont::drawText(g, "ACTIONS", ax, 42, 241, 245, 249);
        drawCard(g, {ax, layout.top, actionWidth, 104}, gameActionsFocused_, gameActionsFocused_);
        BitmapFont::drawText(g, "CHANGE SOURCE", ax + 16, layout.top + 18, 241, 245, 249);
        BitmapFont::drawText(g, "DIRECTORY", ax + 16, layout.top + 54, 241, 245, 249);
    }
    BitmapFont::drawText(g, gameActionsFocused_ ? "OK: CHANGE SOURCE DIRECTORY  LEFT: GAMES  BACK: RETURN" :
        (hasActions ? "UP/DOWN: GAME  OK: PLAY  RIGHT: ACTIONS" : "UP/DOWN: GAME  OK: PLAY  BACK: RETURN"),
        64, h - 82, 148, 163, 184);
    if (games.empty()) {
        BitmapFont::drawText(
            g,
            "NO GAMES - RIGHT FOR SOURCES",
            64,
            h - 114,
            148,
            163,
            184
        );
    }
}

void TvFrontendApp::renderCoreSettings(kit2d::Graphics& g, int w, int h) {
    const std::string heading = coreSettingsFilterConsole_.has_value()
        ? (std::string(adapters::consoleDisplayName(*coreSettingsFilterConsole_)) + " CORE FOLDERS")
        : "CORE ROM FOLDERS & KITFS SOURCES";
    BitmapFont::drawText(g, heading, 64, 42, 241, 245, 249);
    BitmapFont::drawText(
        g,
        "ROM FOLDERS AND NETWORK SOURCES",
        64,
        88,
        148,
        163,
        184
    );

    const auto rows = buildCoreSettingsRows();
    const int count = static_cast<int>(rows.size());
    const int kVisible = MenuListLayout::forHeight(h, 136, 88, 88, 12).visibleRows;
    const int startIdx = std::clamp(coreSettingsScroll_, 0, std::max(0, count - 1));
    const int endIdx = std::min(count, startIdx + kVisible);

    const int rowH = 88;
    const int rowGap = 12;
    const int rowW = w - 128;
    int y = 136;

    for (int i = startIdx; i < endIdx; ++i) {
        const auto& row = rows[static_cast<std::size_t>(i)];
        const bool focused = (i == coreSettingsIndex_ && !addSourceModal_.open);
        drawCard(g, { 64, y, rowW, rowH }, focused, focused);

        const bool isAccentRow = row.kind == CoreSettingsRow::Kind::CoreSetFolder ||
            row.kind == CoreSettingsRow::Kind::FilenameEncoding ||
            row.kind == CoreSettingsRow::Kind::AddSource;
        BitmapFont::drawText(
            g,
            BitmapFont::fitText(row.primaryLabel, w - 220 - BitmapFont::measureWidth(row.rightMeta)),
            86,
            y + 14,
            isAccentRow ? 45 : 241,
            isAccentRow ? 212 : 245,
            isAccentRow ? 191 : 249
        );
        BitmapFont::drawText(
            g,
            BitmapFont::fitText(row.secondaryLabel, w - 220 - BitmapFont::measureWidth(row.rightMeta)),
            86,
            y + 46,
            186,
            204,
            224
        );

        const int metaW = BitmapFont::measureWidth(row.rightMeta);
        BitmapFont::drawText(
            g,
            row.rightMeta,
            w - 86 - metaW,
            y + 30,
            241,
            245,
            249
        );
        y += rowH + rowGap;
    }

    BitmapFont::drawText(
        g,
        "OK: EDIT  MENU: RESCAN/REMOVE  BACK: RETURN",
        64,
        h - 86,
        148,
        163,
        184
    );
}

void TvFrontendApp::renderAddSourceModal(kit2d::Graphics& g, int w, int h) {
    g.setColor(8, 15, 26, 215);
    g.fillRect({ 0, 0, w, h });

    const auto& proto = kSourceProtocols[static_cast<std::size_t>(addSourceModal_.protocolIndex)];
    const int fieldRows = proto.isRemote ? (proto.isSmb ? 8 : 7) : 3;
    const auto form = SourceFormLayout::forScreen(w, h, fieldRows, addSourceModal_.oskOpen);
    const int mw = form.width, mh = form.height, mx = form.x, my = form.y;
    drawCard(g, { mx, my, mw, mh }, true);

    BitmapFont::drawText(g, "ADD KITFS STORAGE SOURCE", mx + 28, my + 18, 45, 212, 191);
    BitmapFont::drawText(
        g,
        "TYPE OR SELECT TO OPEN KEYBOARD",
        mx + 28,
        my + 52,
        148,
        163,
        184
    );

    auto drawField = [&](int fy, const char* name, const std::string& val, bool isPlaceholder,
                         AddSourceModalState::Field field) {
        if (addSourceModal_.oskOpen) {
            if (addSourceModal_.focusedField != field) return;
            fy = form.fieldTop;
        }
        const bool focused = !addSourceModal_.oskOpen && addSourceModal_.focusedField == field;
        BitmapFont::drawText(g, name, mx + 28, fy + 10, 186, 204, 224);
        const kit2d::Rect box { mx + 340, fy, mw - 368, 44 };
        drawCard(g, box, focused);
        std::string display = val;
        if (focused && field != AddSourceModalState::Field::Protocol &&
            field != AddSourceModalState::Field::SaveCredentials &&
            field != AddSourceModalState::Field::FilenameEncoding) {
            if (isPlaceholder) {
                display = "_";
            } else {
                display.push_back('_');
            }
        }
        const std::uint8_t cr = (isPlaceholder && !focused) ? 148 : 241;
        const std::uint8_t cg = (isPlaceholder && !focused) ? 163 : 245;
        const std::uint8_t cb = (isPlaceholder && !focused) ? 184 : 249;
        BitmapFont::drawText(g, BitmapFont::fitText(display, box.width - 24), box.x + 12, box.y + 8, cr, cg, cb);
    };

    int fy = form.fieldTop;
    drawField(
        fy,
        "PROTOCOL",
        std::string("< ") + proto.displayName + " >",
        false,
        AddSourceModalState::Field::Protocol
    );
    fy += SourceFormLayout::rowStride;

    drawField(
        fy,
        "LABEL (OPT)",
        addSourceModal_.label.empty() ? "LIVING ROOM NAS" : addSourceModal_.label,
        addSourceModal_.label.empty(),
        AddSourceModalState::Field::Label
    );
    fy += SourceFormLayout::rowStride;

    drawField(
        fy,
        proto.isSmb ? "SERVER/SHARE" : (proto.isRemote ? "HOST / PATH" : "LOCAL PATH"),
        addSourceModal_.location.empty() ? proto.placeholder : addSourceModal_.location,
        addSourceModal_.location.empty(),
        AddSourceModalState::Field::Location
    );
    fy += SourceFormLayout::rowStride;

    if (proto.isRemote) {
        drawField(
            fy,
            "USER (OPT)",
            addSourceModal_.username.empty() ? "(GUEST OR PROMPT ON CONNECT)" : addSourceModal_.username,
            addSourceModal_.username.empty(),
            AddSourceModalState::Field::Username
        );
        fy += SourceFormLayout::rowStride;

        const std::string maskedPass(addSourceModal_.password.size(), '*');
        drawField(
            fy,
            "PASS (OPT)",
            maskedPass.empty() ? "(OPTIONAL)" : maskedPass,
            maskedPass.empty(),
            AddSourceModalState::Field::Password
        );
        fy += SourceFormLayout::rowStride;

        if (proto.isSmb) {
            drawField(
                fy,
                "DOMAIN (OPT)",
                addSourceModal_.domain.empty() ? "(OPTIONAL WORKGROUP)" : addSourceModal_.domain,
                addSourceModal_.domain.empty(),
                AddSourceModalState::Field::Domain
            );
            fy += SourceFormLayout::rowStride;
        }
        drawField(
            fy,
            "SAVE LOGIN",
            addSourceModal_.saveCredentials ? "[ON]  AUTO-RECONNECT NEXT LAUNCH" : "[OFF] SESSION ONLY",
            false,
            AddSourceModalState::Field::SaveCredentials
        );
        fy += SourceFormLayout::rowStride;
        std::string encVal;
        if (addSourceModal_.filenameEncodingIndex == 0) {
            encVal = "< APP DEFAULT (" + std::string(kitfs::textEncodingDisplayName(selectedFsEncoding_)) + ") >";
        } else {
            const auto& encs = kitfs::supportedTextEncodings();
            const std::size_t idx = static_cast<std::size_t>(addSourceModal_.filenameEncodingIndex - 1);
            encVal = "< " + std::string(kitfs::textEncodingDisplayName(
                idx < encs.size() ? encs[idx].encoding : kitfs::TextEncoding::Auto
            )) + " >";
        }
        drawField(fy, "FILENAME ENC", encVal, false, AddSourceModalState::Field::FilenameEncoding);
        fy += SourceFormLayout::rowStride;
    }

    const int btnY = form.buttonsY;
    const int btnW = (mw - 76) / 2;
    const bool submitFocus = !addSourceModal_.oskOpen &&
        addSourceModal_.focusedField == AddSourceModalState::Field::Submit;
    const bool cancelFocus = !addSourceModal_.oskOpen &&
        addSourceModal_.focusedField == AddSourceModalState::Field::Cancel;

    drawCard(g, { mx + 28, btnY, btnW, 44 }, submitFocus, submitFocus);
    BitmapFont::drawTextCentered(
        g,
        addSourceModal_.openAfterAdd ? "ADD & BROWSE" : "ADD SOURCE",
        mx + 28 + btnW / 2,
        btnY + 8,
        241,
        245,
        249
    );

    drawCard(g, { mx + 48 + btnW, btnY, btnW, 44 }, cancelFocus, cancelFocus);
    BitmapFont::drawTextCentered(g, "CANCEL", mx + 48 + btnW + btnW / 2, btnY + 8, 241, 245, 249);

    if (addSourceModal_.oskOpen) {
        const auto& rows = kitfs::ui::BrowserController::oskRows(addSourceModal_.oskUpper);
        const int oskY = btnY + 56;
        const int keyH = SourceFormLayout::keyHeight;
        const int keyGap = 4;
        for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
            const auto& rowStr = rows[static_cast<std::size_t>(r)];
            const int cols = static_cast<int>(rowStr.size());
            const int keyW = (mw - 56 - keyGap * (cols - 1)) / cols;
            for (int c = 0; c < cols; ++c) {
                const bool kf = (addSourceModal_.oskRow == r && addSourceModal_.oskCol == c);
                const kit2d::Rect kr { mx + 28 + c * (keyW + keyGap), oskY + r * (keyH + keyGap), keyW, keyH };
                drawCard(g, kr, kf, kf);
                std::string ch(1, rowStr[static_cast<std::size_t>(c)]);
                BitmapFont::drawTextCentered(g, ch, kr.x + kr.width / 2, kr.y + 6, 241, 245, 249);
            }
        }
        constexpr std::array<const char*, 4> utilLabels { "SHIFT", "SPACE", "BKSP", "DONE" };
        const int utilRow = static_cast<int>(rows.size());
        const int utilW = (mw - 56 - keyGap * 3) / 4;
        const int utilY = oskY + utilRow * (keyH + keyGap);
        for (int c = 0; c < 4; ++c) {
            const bool kf = (addSourceModal_.oskRow == utilRow && addSourceModal_.oskCol == c);
            const kit2d::Rect kr { mx + 28 + c * (utilW + keyGap), utilY, utilW, keyH };
            drawCard(g, kr, kf, kf);
            BitmapFont::drawTextCentered(g, utilLabels[static_cast<std::size_t>(c)], kr.x + kr.width / 2, kr.y + 6, 241, 245, 249);
        }
    }
}

void TvFrontendApp::renderFileBrowser(kit2d::Graphics& g, int, int) {
    if (!browserView_) {
        return;
    }
    spriteBatch_.setProjection(uiViewport_.getProjection());
    spriteBatch_.begin(g);
    browserView_->render(spriteBatch_, kit2d::Rect { 0, 0, kUiWidth, kUiHeight });
    spriteBatch_.end();
}

void TvFrontendApp::renderAssignControllers(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "SELECT CONTROLLERS", 64, 48, 241, 245, 249);
    const std::string sub = (activeGame_.has_value() ? activeGame_->title() : "CONTROLLERS") + " / " +
        adapters::consoleDisplayName(selectedConsole_);
    BitmapFont::drawText(g, sub, 64, 92, 148, 163, 184);

    const int count = portAssigner_.maxPorts();
    const bool fourPlayers = count > 2;
    const int cardWidth = (w - 168) / 3;
    const int cardHeight = fourPlayers ? (h - 324) / 3 : std::clamp(h - 340, 280, 480);
    const int centreX = (w - cardWidth) / 2;
    const int centreY = fourPlayers ? 144 + cardHeight + 16 : (h - 180 - cardHeight) / 2;
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    auto drawDevice = [&](const input::DeviceIdentity& device, const kit2d::Rect& bounds) {
        if (device.kind == input::ControllerKind::Keyboard) ControllerDiagram::drawKeyboard(g, bounds);
        else if (adapter) ControllerDiagram::drawController(g, bounds, *adapter, std::nullopt);
    };
    constexpr const char* directions[] {"LEFT", "RIGHT", "UP", "DOWN"};
    for (int port = -1; port < count; ++port) {
        int x = centreX, y = centreY;
        if (port == 0) x = 64;
        if (port == 1) x = w - 64 - cardWidth;
        if (port == 2) y = 144;
        if (port == 3) y = 144 + 2 * (cardHeight + 16);
        const auto assigned = port >= 0 ? portAssigner_.deviceForPort(port) : std::nullopt;
        drawCard(g, {x, y, cardWidth, cardHeight}, assigned.has_value());
        BitmapFont::drawTextCentered(g, port < 0 ? "UNASSIGNED" : "PLAYER " + std::to_string(port + 1),
            x + cardWidth / 2, y + 14, 241, 245, 249);
        if (assigned) {
            const auto device = deviceRegistry_.findIdentity(*assigned);
            if (device) {
                const int iconHeight = std::max(28, cardHeight - 104);
                drawDevice(*device, {x + 24, y + 50, cardWidth - 48, iconHeight});
                BitmapFont::drawTextCentered(g, BitmapFont::fitText(device->displayName, cardWidth - 24),
                    x + cardWidth / 2, y + cardHeight - 40, 45, 212, 191);
            }
        } else if (port < 0) {
            const auto devices = portAssigner_.unassignedDevices();
            const int columns = devices.size() > 3 ? 2 : 1;
            const int rows = std::max(1, (static_cast<int>(devices.size()) + columns - 1) / columns);
            const int cellHeight = (cardHeight - 54) / rows;
            const int cellWidth = (cardWidth - 24) / columns;
            for (std::size_t i = 0; i < devices.size(); ++i) {
                const int dx = x + 12 + (static_cast<int>(i) % columns) * cellWidth;
                const int dy = y + 48 + (static_cast<int>(i) / columns) * cellHeight;
                const int iconWidth = std::min(70, cellWidth / 3);
                drawDevice(devices[i], {dx, dy, iconWidth, std::max(12, cellHeight - 4)});
                BitmapFont::drawText(g, BitmapFont::fitText(devices[i].displayName, cellWidth - iconWidth - 6),
                    dx + iconWidth + 6, dy + std::max(0, (cellHeight - 18) / 2), 226, 232, 240);
            }
        } else {
            BitmapFont::drawTextCentered(g, std::string(directions[port]) + " TO JOIN",
                x + cardWidth / 2, y + cardHeight / 2, 148, 163, 184);
        }
    }

    BitmapFont::drawTextCentered(g, fourPlayers ? "LEFT: P1   RIGHT: P2   UP: P3   DOWN: P4" :
        (count == 1 ? "LEFT: PLAYER 1" : "LEFT: PLAYER 1   RIGHT: PLAYER 2"), w / 2, h - 144, 148, 163, 184);
    BitmapFont::drawTextCentered(g, "USE YOUR DEVICE DIRECTIONS - MOVE INWARD TO UNASSIGN", w / 2, h - 117, 148, 163, 184);
    const kit2d::Rect startBtn { w / 2 - 190, h - 80, 380, 52 };
    drawCard(g, startBtn, portAssigner_.canStartGame(), portAssigner_.canStartGame());
    BitmapFont::drawTextCentered(g, assignmentReturnsToPause_ ? "OK: CONTINUE" : "START: PLAY", w / 2, startBtn.y + 17, 241, 245, 249);

}

void TvFrontendApp::renderCheats(kit2d::Graphics& g, int w, int h) {
    const std::string title = (cheatGame_ ? cheatGame_->title() : std::string(adapters::consoleDisplayName(selectedConsole_))) + " / CHEATS";
    BitmapFont::drawText(g, truncateText(title, 44), 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "OK: TOGGLE  RIGHT: ADD CODE  LEFT: DELETE", 64, 86, 148, 163, 184);
    const int count = static_cast<int>(activeGameCheats_.size());
    cheatSelectionIndex_ = std::clamp(cheatSelectionIndex_, 0, count);
    const auto layout = MenuListLayout::forHeight(h, 132, cheatsFocusOnKeyboard_ ? 210 + gameGenieKeyboard_.rowCount() * 58 : 112);
    const int first = layout.pageStart(cheatSelectionIndex_);
    int y = layout.top;
    for (int i = first; i <= count && i < first + layout.visibleRows; ++i) {
        drawCard(g, {64, y, w - 128, layout.rowHeight}, !cheatsFocusOnKeyboard_ && i == cheatSelectionIndex_);
        if (i == count) {
            BitmapFont::drawText(g, "ADD NEW CHEAT / COMPOSITE CHEAT", 86, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 45, 212, 191);
        } else {
            const auto& group = activeGameCheats_[static_cast<std::size_t>(i)];
            BitmapFont::drawText(g, BitmapFont::fitText(group.name, w - 172 - 340), 86, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 241, 245, 249);
            BitmapFont::drawText(g, std::to_string(group.codes.size()) + " CODES / " + (group.enabled ? "ON" : "OFF"), w - 380, y + (layout.rowHeight - BitmapFont::kLineHeight) / 2, 45, 212, 191);
        }
        y += layout.rowHeight + layout.rowGap;
    }
    if (cheatsFocusOnKeyboard_) {
        const std::string editing = composingCheat_ ? "ADDING TO " + activeGameCheats_[*composingCheat_].name : "NEW CHEAT GROUP";
        BitmapFont::drawText(g, editing + " - ADD EACH CODE, THEN START/BACK TO FINISH", 64, h - 340, 45, 212, 191);
        gameGenieKeyboard_.render(g, 64, h - 126 - gameGenieKeyboard_.rowCount() * 58, w - 128);
    } else {
        BitmapFont::drawText(g, "ALL CODES IN A GROUP SWITCH ON/OFF TOGETHER", 64, h - 102, 148, 163, 184);
    }
}

void TvFrontendApp::renderPlaying(kit2d::Graphics& g, int w, int h) {
    g.setColor(0, 0, 0, 255);
    g.clear();

    if (platform_.hasEmulatorTexture()) {
        const auto timing = emulationHost_.timingInfo();
        const float targetAspect = aspectMode_ == 2 ? static_cast<float>(w) / h :
            (aspectMode_ == 1 ? 4.0f / 3.0f :
                (timing.aspectRatio > 0.1f ? timing.aspectRatio : 4.0f / 3.0f));
        int dstW = w;
        int dstH = static_cast<int>(static_cast<float>(w) / targetAspect);
        if (dstH > h) {
            dstH = h;
            dstW = static_cast<int>(static_cast<float>(h) * targetAspect);
        }
        if (integerScaling_ && aspectMode_ != 2) {
            const int baseH = scratchVideoFrame_.height > 0 ? static_cast<int>(scratchVideoFrame_.height) : static_cast<int>(timing.baseHeight);
            const int baseW = std::max(1, static_cast<int>(baseH * targetAspect));
            const int scale = std::min(w / baseW, h / std::max(1, baseH));
            if (scale >= 1) { dstW = baseW * scale; dstH = baseH * scale; }
        }
        const int dstX = (w - dstW) / 2;
        const int dstY = (h - dstH) / 2;
        platform_.renderEmulatorFrame(dstX, dstY, dstW, dstH);
    } else {
        BitmapFont::drawTextCentered(g, "LOADING EMULATOR FRAME...", w / 2, h / 2 - 12, 148, 163, 184);
    }
}

void TvFrontendApp::renderDisconnectOverlay(kit2d::Graphics& g, int w, int h) {
    g.setColor(8, 15, 26, 215);
    g.fillRect({ 0, 0, w, h });

    const kit2d::Rect box { w / 2 - 340, h / 2 - 130, 680, 260 };
    drawCard(g, box, true);
    BitmapFont::drawTextCentered(g, "CONTROLLER DISCONNECTED", w / 2, box.y + 36, 245, 196, 81);
    BitmapFont::drawTextCentered(g, "RECONNECT YOUR CONTROLLER TO RESUME", w / 2, box.y + 105, 241, 245, 249);
    BitmapFont::drawTextCentered(g, "SELECT: ASSIGN REPLACEMENT    BACK: EXIT TO LIBRARY", w / 2, box.y + 172, 148, 163, 184);
}

} // namespace retroblast::frontend
