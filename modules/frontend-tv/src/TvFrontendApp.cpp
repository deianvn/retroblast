#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/platform/PlatformPaths.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include "retroblast/storage/RomIdentity.hpp"

#include <SDL3/SDL.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>

namespace retroblast::frontend {
namespace {

constexpr int kUiWidth = 1280;
constexpr int kUiHeight = 720;

const std::vector<adapters::ConsoleId> kLibraryConsoleOrder {
    adapters::ConsoleId::Nes,
    adapters::ConsoleId::Snes,
    adapters::ConsoleId::N64,
    adapters::ConsoleId::Genesis,
    adapters::ConsoleId::PlayStation,
    adapters::ConsoleId::Gba,
};

const std::vector<const char*> kPauseMenuItems {
    "RESUME",
    "SAVE STATE",
    "LOAD STATE",
    "CONTROLS",
    "ASSIGN CONTROLLERS",
    "CHEATS",
    "RESTART",
    "EXIT TO LIBRARY",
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

std::string truncateText(std::string_view text, std::size_t maxChars) {
    return kitfs::ui::truncateUtf8(text, maxChars);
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
    registry_ = adapters::CoreRegistry::createDefaultPhase0();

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
    cheatStore_ = std::make_unique<storage::CheatStore>(storageLayout_);
    profileStore_ = std::make_unique<storage::ProfileStore>(storageLayout_);
    coreStorageConfig_ = std::make_unique<storage::CoreStorageConfig>(storageLayout_);
    libraryIndex_ = std::make_unique<storage::LibraryIndex>(storageLayout_);

    profileMemory_.replaceAll(profileStore_->loadProfiles());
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

    browserView_ = std::make_unique<kitfs::ui::BrowserView>(fileSystem_, makeRetroBlastBrowserTheme());
    browserView_->prepare();
    browserView_->controller().setAutoDiscoveryEnabled(true);
    browserView_->controller().setAsyncOperationsEnabled(!options.hidden);
    browserView_->controller().setCallbacks({
        .onOpenFile = [this](kitfs::Resource resource) {
            handleBrowserFileOpened(std::move(resource));
        },
        .onSelectDirectory = [this](kitfs::Resource directory) {
            handleBrowserDirectorySelected(std::move(directory));
        },
        .onRequestAddSource = [this]() {
            openAddSourceModal(true);
        },
        .onDiscoveredServerOpened = [this](const kitfs::DiscoveredServer& srv) {
            statusBanner_ = "CONNECTED TO LAN SERVER: " + srv.name;
        },
        .onRequestClose = [this]() {
            if (currentScreen_ == TvScreen::FileBrowser) {
                popScreen();
            }
        },
        .onCopyPathToClipboard = [](const std::string& path) -> bool {
            return SDL_SetClipboardText(path.c_str());
        }
    });

    scanAllConfiguredCoreFolders();
    libraryIndex_->verifyFilesAndFlagEvicted(&fileSystem_);
    libraryIndex_->saveIndex();

    emulationHost_.setInputCallbacks({
        [this]() {
            inputRouter_.updateFrame(deviceRegistry_, portAssigner_, profileMemory_);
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
            storage::RomIdentity romId;
            std::string idErr;
            if (storage::identifyRomResource(*res, console, romId, &idErr)) {
                storage::LibraryGameEntry entry;
                entry.identity = romId;
                entry.coreId = adapter ? adapter->profile().defaultCoreId : "fceumm";
                entry.resumeAvailable = saveManager_->hasAnySaveState(console, romId.gameId);
                entry.fileAvailable = true;
                libraryIndex_->upsertGame(entry);

                const bool skipAssignmentForHeadless = (options_.headlessFrames > 0);
                prepareGameLaunch(entry, !skipAssignmentForHeadless);
                if (skipAssignmentForHeadless) {
                    startLoadedGameSession();
                }
            } else {
                statusBanner_ = "ROM LOAD ERROR: " + idErr;
            }
        }
    }

    running_ = true;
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
                *saveManager_,
                false
            );
        }
    }
}

bool TvFrontendApp::isTextEntryActive() const noexcept {
    if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open && !addSourceModal_.oskOpen) {
        return addSourceModal_.focusedField == AddSourceModalState::Field::Label ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Location ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Username ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Password ||
            addSourceModal_.focusedField == AddSourceModalState::Field::Domain;
    }
    if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        const auto& ctrl = browserView_->controller();
        if (ctrl.focusPane() == kitfs::ui::FocusPane::CredentialsModal &&
            ctrl.credentialsDialog().has_value() &&
            !ctrl.credentialsDialog()->oskOpen) {
            const auto f = ctrl.credentialsDialog()->focusedField;
            return f == kitfs::ui::CredentialsDialogState::Field::Username ||
                f == kitfs::ui::CredentialsDialogState::Field::Password ||
                f == kitfs::ui::CredentialsDialogState::Field::Domain;
        }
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

        const auto events = platform_.pollEvents(deviceRegistry_, isTextEntryActive());
        if (events.quitRequested || emulationHost_.isShutdownRequested()) {
            running_ = false;
            break;
        }

        if (events.enteredBackground) {
            if (currentScreen_ == TvScreen::Playing) {
                emulationHost_.pause();
                platform_.setAudioPaused(true);
                saveActiveBatteryRam();
                pushScreen(TvScreen::PauseMenu);
            }
        }

        for (const auto& connected : events.connectedDevices) {
            portAssigner_.onDeviceConnected(connected);
            if (currentScreen_ == TvScreen::DisconnectPrompt && !portAssigner_.hasAnyReconnectPending()) {
                popScreen();
                if (currentScreen_ == TvScreen::Playing) {
                    emulationHost_.resume();
                    platform_.setAudioPaused(false);
                }
            }
        }

        for (const auto disconnectedId : events.disconnectedDevices) {
            const bool playerDisconnected = portAssigner_.onDeviceDisconnected(disconnectedId);
            if (playerDisconnected && currentScreen_ == TvScreen::Playing) {
                emulationHost_.pause();
                platform_.setAudioPaused(true);
                saveActiveBatteryRam();
                pushScreen(TvScreen::DisconnectPrompt);
            }
        }

        if (currentScreen_ == TvScreen::ControlsWizard) {
            for (const auto& wizEv : events.wizardEvents) {
                mappingWizard_.handleEvent(wizEv);
            }
        }

        if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
            browserView_->tick(dt);
        }

        if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
            addSourceModal_.open) {
            for (char ch : events.typedChars) {
                handleAddSourceTextChar(ch);
            }
            if (events.backspacePressed) {
                handleAddSourceBackspace();
            }
            for (const auto& ptr : events.pointerEvents) {
                handleAddSourceModalPointer(ptr);
            }
        } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
            for (char ch : events.typedChars) {
                browserView_->controller().handleTextInput(ch);
            }
            if (events.backspacePressed) {
                browserView_->controller().handleTextBackspace();
            }
            for (const auto& t : events.touchEvents) {
                kitfs::ui::TouchPhase phase = kitfs::ui::TouchPhase::Down;
                switch (t.phase) {
                case platform::PlatformTouchPhase::Down: phase = kitfs::ui::TouchPhase::Down; break;
                case platform::PlatformTouchPhase::Move: phase = kitfs::ui::TouchPhase::Move; break;
                case platform::PlatformTouchPhase::Up: phase = kitfs::ui::TouchPhase::Up; break;
                case platform::PlatformTouchPhase::Cancel: phase = kitfs::ui::TouchPhase::Cancel; break;
                }
                browserView_->handleTouchInput(phase, t.x, t.y, &uiViewport_);
            }
            for (const auto& ptr : events.pointerEvents) {
                browserView_->handlePointerInput(
                    ptr.x, ptr.y, ptr.leftClick, ptr.rightClick, ptr.scrollY, &uiViewport_
                );
            }
        }

        for (const auto& uiEv : events.uiEvents) {
            handleUiEvent(uiEv);
        }

        if (currentScreen_ == TvScreen::Playing) {
            if (inputRouter_.consumePauseRequest()) {
                emulationHost_.pause();
                platform_.setAudioPaused(true);
                saveActiveBatteryRam();
                pauseMenuIndex_ = 0;
                pushScreen(TvScreen::PauseMenu);
            } else {
                if (emulationHost_.videoBuffer().copyLatest(scratchVideoFrame_, lastPresentedFrame_)) {
                    platform_.uploadEmulatorFrame(scratchVideoFrame_);
                }
                platform_.pumpAudio(emulationHost_.audioBuffer());
            }
        }

        renderFrame();

        ++framesExecuted;
        if (options_.headlessFrames > 0 && framesExecuted >= options_.headlessFrames) {
            running_ = false;
        } else {
            SDL_Delay(16);
        }
    }

    shutdown();
    return 0;
}

void TvFrontendApp::shutdown() {
    if (emulationHost_.state() != host::HostState::Idle) {
        emulationHost_.pause();
        saveActiveBatteryRam();
        emulationHost_.unloadCore();
    }
    activeRomMaterialized_.reset();
    if (coreStorageConfig_) {
        coreStorageConfig_->save();
    }
    if (libraryIndex_) {
        libraryIndex_->saveIndex();
    }
    browserView_.reset();
    fileSystem_.disconnectAll();
    platform_.shutdown();
    running_ = false;
}

void TvFrontendApp::pushScreen(TvScreen screen) {
    screenStack_.push_back(currentScreen_);
    currentScreen_ = screen;
}

void TvFrontendApp::popScreen() {
    if (screenStack_.empty()) {
        currentScreen_ = TvScreen::ConsoleLibrary;
        return;
    }
    currentScreen_ = screenStack_.back();
    screenStack_.pop_back();
}

void TvFrontendApp::setRootScreen(TvScreen screen) {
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

    if (console.has_value()) {
        std::string title = std::string(adapters::consoleDisplayName(*console)) + " / BROWSE FILES";
        std::string resolvedCoreId = browserContext_.targetCoreId;
        if (resolvedCoreId.empty()) {
            if (const auto* defCore = registry_.defaultCoreForConsole(*console)) {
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
    ctrl.setHeaderTitle(
        "SET ROMS FOLDER: " + coreDesc->displayName + " (" +
        adapters::consoleDisplayName(coreDesc->console) + ")"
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

    std::string cfgErr;
    if (!coreStorageConfig_->setCoreRomsFolder(coreDesc->coreId, folderUriOrPath, &cfgErr)) {
        if (errorOut) {
            *errorOut = cfgErr;
        }
        statusBanner_ = "INVALID FOLDER URI: " + cfgErr;
        return false;
    }
    coreStorageConfig_->save();

    const std::string normalizedUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
        coreDesc->coreId,
        coreDesc->console
    );
    const auto scan = libraryIndex_->scanCoreFolder(
        fileSystem_,
        coreDesc->console,
        coreDesc->coreId,
        normalizedUri,
        *adapter,
        *saveManager_,
        /*replaceExistingForCore=*/true
    );
    libraryIndex_->saveIndex();

    if (!scan.succeeded) {
        if (errorOut) {
            *errorOut = scan.errorMessage;
        }
        statusBanner_ = coreDesc->displayName + " FOLDER SAVED (SCAN ERROR: " + scan.errorMessage + ")";
        return false;
    }

    gameListIndex_ = 0;
    gameListScroll_ = 0;
    statusBanner_ = coreDesc->displayName + " ROMS FOLDER SET: " +
        formatDisplayUri(normalizedUri) + " (" + std::to_string(scan.scannedCount) +
        (scan.scannedCount == 1 ? " GAME)" : " GAMES)");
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
        *saveManager_,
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

    storage::RomIdentity romId;
    std::string idErr;
    if (!storage::identifyRomResource(resource, console, romId, &idErr)) {
        statusBanner_ = "ROM READ ERROR: " + idErr;
        return;
    }

    storage::LibraryGameEntry entry;
    entry.identity = std::move(romId);
    entry.coreId = chosenCoreId;
    entry.resumeAvailable = saveManager_->hasAnySaveState(console, entry.identity.gameId);
    entry.fileAvailable = true;
    libraryIndex_->upsertGame(entry);
    libraryIndex_->saveIndex();

    selectedConsole_ = console;
    statusBanner_.clear();
    if (currentScreen_ == TvScreen::FileBrowser) {
        popScreen();
    }
    prepareGameLaunch(entry, true);
}

void TvFrontendApp::handleBrowserDirectorySelected(kitfs::Resource directory) {
    std::string err;
    const std::string coreId = !browserContext_.targetCoreId.empty()
        ? browserContext_.targetCoreId
        : (registry_.defaultCoreForConsole(selectedConsole_)
               ? registry_.defaultCoreForConsole(selectedConsole_)->coreId
               : std::string {});
    if (coreId.empty()) {
        statusBanner_ = "NO TARGET CORE SELECTED";
        return;
    }

    (void)setCoreRomsFolderAndScan(coreId, directory.uriString(), &err);
    if (currentScreen_ == TvScreen::FileBrowser) {
        popScreen();
    }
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

void TvFrontendApp::dispatchUiEvent(const platform::PlatformUiEvent& ev) {
    handleUiEvent(ev);
}

void TvFrontendApp::dispatchTextChar(char ch) {
    if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open) {
        handleAddSourceTextChar(ch);
    } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        browserView_->controller().handleTextInput(ch);
    }
}

void TvFrontendApp::dispatchBackspace() {
    if ((currentScreen_ == TvScreen::FileBrowser || currentScreen_ == TvScreen::CoreSettings) &&
        addSourceModal_.open) {
        handleAddSourceBackspace();
    } else if (currentScreen_ == TvScreen::FileBrowser && browserView_) {
        browserView_->controller().handleTextBackspace();
    }
}

void TvFrontendApp::renderSingleFrame() {
    renderFrame();
}

void TvFrontendApp::handleUiEvent(const platform::PlatformUiEvent& ev) {
    switch (currentScreen_) {
    case TvScreen::ConsoleLibrary: handleConsoleLibraryInput(ev); break;
    case TvScreen::ConsoleGames: handleConsoleGamesInput(ev); break;
    case TvScreen::CoreSettings: handleCoreSettingsInput(ev); break;
    case TvScreen::FileBrowser: handleFileBrowserInput(ev); break;
    case TvScreen::AssignControllers: handleAssignControllersInput(ev); break;
    case TvScreen::ControlsWizard: handleControlsWizardInput(ev); break;
    case TvScreen::Cheats: handleCheatsInput(ev); break;
    case TvScreen::Playing:
        if (ev.command == platform::UiCommand::Menu ||
            (ev.fromRemoteOrKeyboard && ev.command == platform::UiCommand::Back)) {
            emulationHost_.pause();
            platform_.setAudioPaused(true);
            saveActiveBatteryRam();
            pauseMenuIndex_ = 0;
            pushScreen(TvScreen::PauseMenu);
        }
        break;
    case TvScreen::PauseMenu: handlePauseMenuInput(ev); break;
    case TvScreen::DisconnectPrompt: handleDisconnectPromptInput(ev); break;
    }
}

void TvFrontendApp::handleConsoleLibraryInput(const platform::PlatformUiEvent& ev) {
    // Indices 0..5: 3x2 console grid. Indices 6..7: Bottom utility row (Browse Files, Core Folders).
    const int consoleCount = static_cast<int>(kLibraryConsoleOrder.size());
    switch (ev.command) {
    case platform::UiCommand::Left:
        if (consoleGridIndex_ < consoleCount) {
            if (consoleGridIndex_ % 3 > 0) --consoleGridIndex_;
        } else if (consoleGridIndex_ == consoleCount + 1) {
            consoleGridIndex_ = consoleCount;
        }
        break;
    case platform::UiCommand::Right:
        if (consoleGridIndex_ < consoleCount) {
            if (consoleGridIndex_ % 3 < 2 && consoleGridIndex_ + 1 < consoleCount) {
                ++consoleGridIndex_;
            }
        } else if (consoleGridIndex_ == consoleCount) {
            consoleGridIndex_ = consoleCount + 1;
        }
        break;
    case platform::UiCommand::Up:
        if (consoleGridIndex_ >= consoleCount) {
            consoleGridIndex_ = (consoleGridIndex_ == consoleCount) ? 3 : 5;
        } else if (consoleGridIndex_ >= 3) {
            consoleGridIndex_ -= 3;
        }
        break;
    case platform::UiCommand::Down:
        if (consoleGridIndex_ < 3 && consoleGridIndex_ + 3 < consoleCount) {
            consoleGridIndex_ += 3;
        } else if (consoleGridIndex_ >= 3 && consoleGridIndex_ < consoleCount) {
            consoleGridIndex_ = (consoleGridIndex_ <= 4) ? consoleCount : (consoleCount + 1);
        }
        break;
    case platform::UiCommand::Menu:
        openFileBrowser(std::nullopt, {});
        break;
    case platform::UiCommand::Select: {
        if (consoleGridIndex_ == consoleCount) {
            openFileBrowser(std::nullopt, {});
            return;
        }
        if (consoleGridIndex_ == consoleCount + 1) {
            openCoreSettings(std::nullopt);
            return;
        }
        const auto console = kLibraryConsoleOrder[static_cast<std::size_t>(consoleGridIndex_)];
        if (!registry_.findAdapter(console)) {
            statusBanner_ = std::string(adapters::consoleDisplayName(console)) + " PLANNED FOR PHASE 2/3";
            return;
        }
        selectedConsole_ = console;
        gameListIndex_ = 0;
        gameListScroll_ = 0;
        statusBanner_.clear();
        pushScreen(TvScreen::ConsoleGames);
        break;
    }
    case platform::UiCommand::Back:
        running_ = false;
        break;
    default:
        break;
    }
}

void TvFrontendApp::handleConsoleGamesInput(const platform::PlatformUiEvent& ev) {
    const auto games = libraryIndex_->gamesForConsole(selectedConsole_);
    const int gameCount = static_cast<int>(games.size());
    // Trailing actions:
    // +0: Browse for ROM File (KitFS)
    // +1: Set ROMs Folder (<Core>)
    // +2: Core Folders & Sources
    // +3: Configure Controller (Wizard)
    constexpr int kActionRows = 4;
    const int totalItems = gameCount + kActionRows;
    if (gameListIndex_ >= totalItems) {
        gameListIndex_ = std::max(0, totalItems - 1);
    }

    auto clampGameScroll = [&]() {
        constexpr int kVisibleRows = 7;
        if (gameListIndex_ < gameListScroll_) {
            gameListScroll_ = gameListIndex_;
        }
        if (gameListIndex_ >= gameListScroll_ + kVisibleRows) {
            gameListScroll_ = gameListIndex_ - kVisibleRows + 1;
        }
        const int maxScroll = std::max(0, totalItems - kVisibleRows);
        gameListScroll_ = std::clamp(gameListScroll_, 0, maxScroll);
    };

    switch (ev.command) {
    case platform::UiCommand::Up:
        gameListIndex_ = (gameListIndex_ + totalItems - 1) % totalItems;
        clampGameScroll();
        break;
    case platform::UiCommand::Down:
        gameListIndex_ = (gameListIndex_ + 1) % totalItems;
        clampGameScroll();
        break;
    case platform::UiCommand::Menu:
        openControlsWizardFromCurrentContext();
        break;
    case platform::UiCommand::Select: {
        if (gameListIndex_ < gameCount) {
            const auto& game = games[static_cast<std::size_t>(gameListIndex_)];
            if (!game.fileAvailable) {
                statusBanner_ = "ROM FILE EVICTED OR MISSING - RE-IMPORT OR BROWSE WITH KITFS";
                return;
            }
            prepareGameLaunch(game, true);
        } else if (gameListIndex_ == gameCount + 0) {
            const auto* defCore = registry_.defaultCoreForConsole(selectedConsole_);
            openFileBrowser(selectedConsole_, defCore ? defCore->coreId : std::string {});
        } else if (gameListIndex_ == gameCount + 1) {
            const auto cores = registry_.coresForConsole(selectedConsole_);
            if (cores.size() == 1) {
                openCoreRomsFolderPicker(cores.front().coreId);
            } else {
                openCoreSettings(selectedConsole_);
            }
        } else if (gameListIndex_ == gameCount + 2) {
            openCoreSettings(std::nullopt);
        } else {
            openControlsWizardFromCurrentContext();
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
        constexpr int kVisible = 6;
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
                openFileBrowser(std::nullopt, {});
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

void TvFrontendApp::handleAddSourceModalPointer(const platform::PlatformPointerEvent& ptr) {
    if (!addSourceModal_.open || !ptr.leftClick) {
        return;
    }
    const auto outSize = platform_.outputSize();
    const int w = outSize.x > 0 ? outSize.x : kUiWidth;
    const int h = outSize.y > 0 ? outSize.y : kUiHeight;
    const auto& proto = kSourceProtocols[static_cast<std::size_t>(addSourceModal_.protocolIndex)];
    const int fieldRows = proto.isRemote ? (proto.isSmb ? 8 : 7) : 3;
    const int mw = 820;
    const int baseH = 160 + fieldRows * 44;
    const int mh = addSourceModal_.oskOpen ? (baseH + 186) : baseH;
    const int mx = (w - mw) / 2;
    const int my = std::max(16, (h - mh) / 2);

    const auto fields = visibleAddSourceFields();
    int fy = my + 84;
    for (const auto f : fields) {
        if (f == AddSourceModalState::Field::Submit || f == AddSourceModalState::Field::Cancel) {
            continue;
        }
        const kit2d::Rect box { mx + 220, fy, mw - 248, 36 };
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
        fy += 44;
    }

    const int btnY = fy + 10;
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
        const int keyH = 30;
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
    const bool inModal = ctrl.focusPane() == kitfs::ui::FocusPane::CredentialsModal ||
        ctrl.focusPane() == kitfs::ui::FocusPane::ConflictModal;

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
        if (ev.command == platform::UiCommand::Left) {
            const auto res = portAssigner_.moveLeft(ev.sourceDeviceId);
            if (res == input::AssignmentResult::SlotOccupied) {
                statusBanner_ = "SLOT OCCUPIED - MOVE EXISTING PLAYER FIRST";
            } else {
                statusBanner_.clear();
            }
            return;
        }
        if (ev.command == platform::UiCommand::Right) {
            const auto res = portAssigner_.moveRight(ev.sourceDeviceId);
            if (res == input::AssignmentResult::SlotOccupied) {
                statusBanner_ = "SLOT OCCUPIED - MOVE EXISTING PLAYER FIRST";
            } else {
                statusBanner_.clear();
            }
            return;
        }
    }

    if (ev.command == platform::UiCommand::Start || ev.command == platform::UiCommand::Select) {
        if (!portAssigner_.canStartGame()) {
            statusBanner_ = "ASSIGN A GAMEPAD TO PLAYER 1 TO PLAY";
            return;
        }
        if (activeGame_.has_value()) {
            profileStore_->savePortPreferences(
                selectedConsole_,
                activeGame_->identity.gameId,
                portAssigner_.exportPreferences()
            );
        }
        if (emulationHost_.state() == host::HostState::GameLoadedPaused) {
            // Returning from in-game Assign Controllers -> resume gameplay.
            setRootScreen(TvScreen::Playing);
            emulationHost_.resume();
            platform_.setAudioPaused(false);
        } else {
            startLoadedGameSession();
        }
        return;
    }

    if (ev.command == platform::UiCommand::Back) {
        popScreen();
    }
}

void TvFrontendApp::handleControlsWizardInput(const platform::PlatformUiEvent& ev) {
    if (ev.command == platform::UiCommand::Back) {
        if (mappingWizard_.state() == input::WizardState::Review) {
            mappingWizard_.goBack();
        } else {
            mappingWizard_.cancel();
            popScreen();
        }
        return;
    }

    if (ev.command == platform::UiCommand::Select &&
        mappingWizard_.state() == input::WizardState::Review) {
        if (mappingWizard_.confirm()) {
            profileMemory_.upsert(mappingWizard_.resultProfile());
            profileStore_->saveProfiles(profileMemory_.allProfiles());
            statusBanner_ = "CONTROLLER MAPPING SAVED";
            popScreen();
        }
        return;
    }

    if (mappingWizard_.state() == input::WizardState::Review &&
        (ev.command == platform::UiCommand::Up || ev.command == platform::UiCommand::Down)) {
        mappingWizard_.cycleTurboSpeed(ev.command == platform::UiCommand::Up ? 1 : -1);
        return;
    }

    if (ev.command == platform::UiCommand::Menu && ev.fromRemoteOrKeyboard) {
        mappingWizard_.cycleTurboSpeed(1);
        return;
    }

    if (ev.command == platform::UiCommand::Right && ev.fromRemoteOrKeyboard) {
        mappingWizard_.skipCurrent();
    } else if (ev.command == platform::UiCommand::Left && ev.fromRemoteOrKeyboard) {
        mappingWizard_.goBack();
    }
}

void TvFrontendApp::handleCheatsInput(const platform::PlatformUiEvent& ev) {
    const auto* nesAdapter = dynamic_cast<const adapters::NesAdapter*>(
        registry_.findAdapter(selectedConsole_)
    );

    if (ev.command == platform::UiCommand::Back) {
        if (cheatsFocusOnKeyboard_) {
            cheatsFocusOnKeyboard_ = false;
            return;
        }
        if (activeGame_.has_value()) {
            cheatStore_->saveGameCheats(selectedConsole_, activeGame_->identity.gameId, activeGameCheats_);
            std::vector<std::string> errors;
            if (emulationHost_.state() == host::HostState::GameLoadedPaused ||
                emulationHost_.state() == host::HostState::Running) {
                emulationHost_.applyCheatGroups(activeGameCheats_, &errors);
            }
            if (!errors.empty()) {
                statusBanner_ = errors.front();
            }
        }
        popScreen();
        return;
    }

    if (ev.command == platform::UiCommand::Menu) {
        cheatsFocusOnKeyboard_ = !cheatsFocusOnKeyboard_;
        return;
    }

    if (!cheatsFocusOnKeyboard_) {
        const int count = static_cast<int>(activeGameCheats_.size()) + 1; // +1 for "Add Code"
        switch (ev.command) {
        case platform::UiCommand::Up:
            cheatSelectionIndex_ = (cheatSelectionIndex_ + count - 1) % count;
            break;
        case platform::UiCommand::Down:
            cheatSelectionIndex_ = (cheatSelectionIndex_ + 1) % count;
            break;
        case platform::UiCommand::Select:
            if (cheatSelectionIndex_ == static_cast<int>(activeGameCheats_.size())) {
                cheatsFocusOnKeyboard_ = true;
            } else if (!activeGameCheats_.empty()) {
                auto& grp = activeGameCheats_[static_cast<std::size_t>(cheatSelectionIndex_)];
                grp.enabled = !grp.enabled;
                if (activeGame_.has_value()) {
                    cheatStore_->saveGameCheats(selectedConsole_, activeGame_->identity.gameId, activeGameCheats_);
                }
            }
            break;
        default:
            break;
        }
    } else if (nesAdapter) {
        switch (ev.command) {
        case platform::UiCommand::Up: gameGenieKeyboard_.moveUp(); break;
        case platform::UiCommand::Down: gameGenieKeyboard_.moveDown(); break;
        case platform::UiCommand::Left: gameGenieKeyboard_.moveLeft(); break;
        case platform::UiCommand::Right: gameGenieKeyboard_.moveRight(); break;
        case platform::UiCommand::Select: {
            std::string newCode;
            if (gameGenieKeyboard_.activate(*nesAdapter, newCode)) {
                adapters::CheatGroup group;
                group.id = "custom_" + std::to_string(activeGameCheats_.size() + 1);
                group.name = "Custom Cheat " + std::to_string(activeGameCheats_.size() + 1);
                group.enabled = true;
                group.format = adapters::CheatFormat::NesGameGenie;
                group.codes.push_back(newCode);
                activeGameCheats_.push_back(std::move(group));
                if (activeGame_.has_value()) {
                    cheatStore_->saveGameCheats(
                        selectedConsole_,
                        activeGame_->identity.gameId,
                        activeGameCheats_
                    );
                }
            }
            break;
        }
        default:
            break;
        }
    }
}

void TvFrontendApp::handlePauseMenuInput(const platform::PlatformUiEvent& ev) {
    const int count = static_cast<int>(kPauseMenuItems.size());
    switch (ev.command) {
    case platform::UiCommand::Up:
        pauseMenuIndex_ = (pauseMenuIndex_ + count - 1) % count;
        break;
    case platform::UiCommand::Down:
        pauseMenuIndex_ = (pauseMenuIndex_ + 1) % count;
        break;
    case platform::UiCommand::Back:
        popScreen();
        emulationHost_.resume();
        platform_.setAudioPaused(false);
        break;
    case platform::UiCommand::Select:
        switch (pauseMenuIndex_) {
        case 0: // Resume
            popScreen();
            emulationHost_.resume();
            platform_.setAudioPaused(false);
            break;
        case 1: // Save State
            if (saveQuickStateSlot(0)) {
                statusBanner_ = "SAVED TO SLOT 1";
            }
            break;
        case 2: // Load State
            if (loadQuickStateSlot(0)) {
                statusBanner_ = "LOADED SLOT 1";
                popScreen();
                emulationHost_.resume();
                platform_.setAudioPaused(false);
            }
            break;
        case 3: // Controls (shared screen)
            openControlsWizardFromCurrentContext();
            break;
        case 4: // Assign Controllers (shared screen)
            pushScreen(TvScreen::AssignControllers);
            break;
        case 5: // Cheats (shared screen)
            openCheatsFromCurrentContext();
            break;
        case 6: // Restart
            emulationHost_.reset();
            popScreen();
            emulationHost_.resume();
            platform_.setAudioPaused(false);
            break;
        case 7: // Exit to Library
            exitGameToLibrary();
            break;
        default:
            break;
        }
        break;
    default:
        break;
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

bool TvFrontendApp::prepareGameLaunch(
    const storage::LibraryGameEntry& game,
    bool showAssignmentFirst
) {
    activeGame_ = game;
    selectedConsole_ = game.identity.console;

    const auto* adapter = registry_.findAdapter(selectedConsole_);
    if (!adapter) {
        statusBanner_ = "NO CONSOLE ADAPTER REGISTERED";
        return false;
    }

    portAssigner_.configure(
        adapter->portCountForGame(false),
        adapter->profile().supportsTvRemote,
        deviceRegistry_.connectedDevices()
    );
    portAssigner_.prepopulatePreferences(
        profileStore_->loadPortPreferences(selectedConsole_, game.identity.gameId)
    );

    activeGameCheats_ = cheatStore_->loadGameCheats(selectedConsole_, game.identity.gameId);
    if (showAssignmentFirst) {
        pushScreen(TvScreen::AssignControllers);
    }
    return true;
}

bool TvFrontendApp::startLoadedGameSession() {
    if (!activeGame_.has_value()) {
        return false;
    }
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    const adapters::CoreDescriptor* coreDesc = nullptr;
    if (!activeGame_->coreId.empty()) {
        coreDesc = registry_.findCore(activeGame_->coreId);
    }
    if (!coreDesc) {
        coreDesc = registry_.defaultCoreForConsole(selectedConsole_);
    }
    if (!adapter || !coreDesc) {
        statusBanner_ = "CORE CONFIGURATION MISSING";
        return false;
    }

    // Resolve and materialize ROM via KitFS (protocol-agnostic: Local, WebDAV, FTP, SMB).
    const std::string romUriStr = activeGame_->identity.effectiveUri();
    auto resourceRes = fileSystem_.resolve(romUriStr);
    if (!resourceRes) {
        statusBanner_ = "ROM URI INVALID: " + resourceRes.error().message;
        return false;
    }

    auto materializedRes = resourceRes->materializeToLocalFile();
    if (!materializedRes) {
        if (materializedRes.error().isAuthError()) {
            openFileBrowserForLaunchAuth(resourceRes->uri());
            return false;
        }
        statusBanner_ = "ROM ACCESS FAILED: " + materializedRes.error().message;
        return false;
    }

    std::string err;
    std::vector<std::uint8_t> romBytes;
    if (!storage::readFileBytes(materializedRes->path(), romBytes, 32u * 1024u * 1024u, &err)) {
        statusBanner_ = "ROM READ FAILED: " + err;
        return false;
    }

    std::unique_ptr<host::CoreBackend> backend;
#if defined(RETROBLAST_HAS_STATIC_FCEUMM)
    backend = host::StaticCoreBackend::createStaticFceumm(&err);
#else
    const auto corePath = platform::resolveBundledCorePath(*coreDesc, options_.corePathOverride);
    backend = host::DynamicLibraryCoreBackend::load(corePath.string(), &err);
#endif
    if (!backend) {
        // Graceful fallback to MockNesCore only when explicitly running headless smoke test.
        if (options_.headlessFrames > 0) {
            backend = host::MockNesCore::create();
        } else {
            statusBanner_ = "CORE LOAD FAILED: " + err;
            return false;
        }
    }

    host::HostConfig hostCfg;
    hostCfg.systemDirectory = storageLayout_.biosDir().string();
    hostCfg.saveDirectory = storageLayout_.batterySavesDir(selectedConsole_).string();
    hostCfg.preferredRegion = activeGame_->identity.detectedRegion;

    if (!emulationHost_.loadCore(std::move(backend), *adapter, *coreDesc, hostCfg, &err)) {
        statusBanner_ = "CORE INIT FAILED: " + err;
        return false;
    }

    activeRomMaterialized_ = std::move(*materializedRes);
    if (!emulationHost_.loadRom(activeRomMaterialized_->path().string(), romBytes, &err)) {
        statusBanner_ = "ROM LOAD FAILED: " + err;
        activeRomMaterialized_.reset();
        emulationHost_.unloadCore();
        return false;
    }

    activeCoreId_ = coreDesc->coreId;
    inputRouter_.configureSession(*adapter, activeGame_->identity.gameId);

    // Restore battery save RAM if present.
    const auto savedRam = saveManager_->readBatterySave(selectedConsole_, activeGame_->identity.gameId);
    if (!savedRam.empty()) {
        emulationHost_.writeSaveRam(savedRam);
    }

    // Apply persisted game cheats automatically after core init.
    std::vector<std::string> cheatErrors;
    emulationHost_.applyCheatGroups(activeGameCheats_, &cheatErrors);
    if (!cheatErrors.empty()) {
        statusBanner_ = cheatErrors.front();
    }

    const auto timing = emulationHost_.timingInfo();
    platform_.configureAudio(timing.sampleRateHz);
    platform_.setAudioPaused(false);

    libraryIndex_->recordPlayed(
        activeGame_->identity.gameId,
        nowUnixSeconds(),
        saveManager_->hasAnySaveState(selectedConsole_, activeGame_->identity.gameId)
    );
    libraryIndex_->saveIndex();

    lastPresentedFrame_ = 0;
    setRootScreen(TvScreen::Playing);
    return emulationHost_.start();
}

void TvFrontendApp::openControlsWizardFromCurrentContext() {
    const auto* adapter = registry_.findAdapter(selectedConsole_);
    if (!adapter) {
        return;
    }

    input::DeviceIdentity targetDevice;
    const auto gamepads = deviceRegistry_.connectedGamepads();
    if (!gamepads.empty()) {
        targetDevice = gamepads.front();
    } else {
        targetDevice.runtimeId = -1;
        targetDevice.controllerTypeKey = "dualshock4";
        targetDevice.individualDeviceKey = "preview_pad";
        targetDevice.baseName = "Connect Gamepad";
        targetDevice.displayName = "Connect Gamepad";
    }

    const std::string gameId = activeGame_.has_value() ? activeGame_->identity.gameId : "";
    const auto existing = profileMemory_.resolve(selectedConsole_, targetDevice, gameId);
    mappingWizard_.begin(*adapter, targetDevice, existing, false);
    pushScreen(TvScreen::ControlsWizard);
}

void TvFrontendApp::openCheatsFromCurrentContext() {
    cheatsFocusOnKeyboard_ = false;
    cheatSelectionIndex_ = 0;
    gameGenieKeyboard_.clearInput();
    pushScreen(TvScreen::Cheats);
}

void TvFrontendApp::saveActiveBatteryRam() {
    if (!activeGame_.has_value()) {
        return;
    }
    const auto ram = emulationHost_.readSaveRam();
    if (!ram.empty()) {
        saveManager_->writeBatterySave(selectedConsole_, activeGame_->identity.gameId, ram);
    }
}

bool TvFrontendApp::saveQuickStateSlot(int slotIndex) {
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
    record.metadata.slotIndex = slotIndex;
    record.metadata.coreId = activeCoreId_;
    record.metadata.gameId = activeGame_->identity.gameId;
    record.metadata.romSha256 = activeGame_->identity.contentSha256;
    record.metadata.timestampUnix = nowUnixSeconds();

    const auto shot = emulationHost_.videoBuffer().snapshot();
    record.metadata.screenshotWidth = shot.width;
    record.metadata.screenshotHeight = shot.height;
    record.metadata.screenshotRgba = shot.rgbaPixels;
    record.coreState = std::move(coreState);

    if (!saveManager_->writeSaveState(selectedConsole_, record, &err)) {
        statusBanner_ = "SAVE STATE WRITE FAILED: " + err;
        return false;
    }
    libraryIndex_->recordPlayed(activeGame_->identity.gameId, nowUnixSeconds(), true);
    libraryIndex_->saveIndex();
    return true;
}

bool TvFrontendApp::loadQuickStateSlot(int slotIndex) {
    if (!activeGame_.has_value()) {
        return false;
    }
    std::string err;
    const auto record = saveManager_->readSaveState(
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
    emulationHost_.unloadRom();
    emulationHost_.unloadCore();
    activeRomMaterialized_.reset();
    activeGame_.reset();
    setRootScreen(TvScreen::ConsoleLibrary);
}

void TvFrontendApp::renderFrame() {
    auto& g = platform_.graphics();
    const auto outSize = platform_.outputSize();
    const int w = outSize.x > 0 ? outSize.x : kUiWidth;
    const int h = outSize.y > 0 ? outSize.y : kUiHeight;
    uiViewport_.update(w, h);

    g.setColor(13, 27, 42, 255);
    g.clear();

    switch (currentScreen_) {
    case TvScreen::ConsoleLibrary: renderConsoleLibrary(g, w, h); break;
    case TvScreen::ConsoleGames: renderConsoleGames(g, w, h); break;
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

    if (!statusBanner_.empty()) {
        g.setColor(18, 36, 56, 235);
        g.fillRect({ 40, h - 54, w - 80, 36 });
        BitmapFont::drawText(g, truncateText(statusBanner_, 92), 56, h - 43, 2, 45, 212, 191);
    }

    g.present();
}

void TvFrontendApp::renderConsoleLibrary(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "GAME LIBRARY", 64, 42, 4, 241, 245, 249);
    BitmapFont::drawText(g, "CHOOSE A CONSOLE OR BROWSE FILES WITH KITFS", 64, 86, 2, 148, 163, 184);

    const int marginX = 64;
    const int topY = 132;
    const int gap = 22;
    const int cardW = (w - marginX * 2 - gap * 2) / 3;
    const int cardH = 156;

    for (int i = 0; i < static_cast<int>(kLibraryConsoleOrder.size()); ++i) {
        const auto console = kLibraryConsoleOrder[static_cast<std::size_t>(i)];
        const int col = i % 3;
        const int row = i / 3;
        const kit2d::Rect card { marginX + col * (cardW + gap), topY + row * (cardH + gap), cardW, cardH };
        const bool focused = (i == consoleGridIndex_);
        drawCard(g, card, focused);

        BitmapFont::drawText(g, adapters::consoleDisplayName(console), card.x + 24, card.y + 32, 3, 241, 245, 249);

        const bool active = registry_.findAdapter(console) != nullptr;
        std::string subtitle;
        if (active) {
            const auto count = libraryIndex_->gamesForConsole(console).size();
            subtitle = std::to_string(count) + (count == 1 ? " GAME" : " GAMES");
        } else {
            subtitle = "PHASE 2/3 ROADMAP";
        }
        BitmapFont::drawText(g, subtitle, card.x + 24, card.y + 84, 2, 148, 163, 184);
    }

    // Bottom utility row: KitFS File Browser + Core ROM Folders & Sources
    const int utilY = topY + 2 * (cardH + gap) + 6;
    const int utilW = (w - marginX * 2 - gap) / 2;
    const int utilH = 98;
    const int consoleCount = static_cast<int>(kLibraryConsoleOrder.size());

    const kit2d::Rect browseCard { marginX, utilY, utilW, utilH };
    drawCard(g, browseCard, consoleGridIndex_ == consoleCount);
    BitmapFont::drawText(g, "BROWSE FILES (KITFS)", browseCard.x + 24, browseCard.y + 22, 3, 45, 212, 191);
    BitmapFont::drawText(
        g,
        "OPEN ROMS & MANAGE LOCAL / WEBDAV / FTP / SMB",
        browseCard.x + 24,
        browseCard.y + 62,
        2,
        186,
        204,
        224
    );

    const kit2d::Rect foldersCard { marginX + utilW + gap, utilY, utilW, utilH };
    drawCard(g, foldersCard, consoleGridIndex_ == consoleCount + 1);
    BitmapFont::drawText(g, "CORE ROM FOLDERS & SOURCES", foldersCard.x + 24, foldersCard.y + 22, 3, 45, 212, 191);
    BitmapFont::drawText(
        g,
        "SET ROMS FOLDER PER CORE & MANAGE MOUNTS",
        foldersCard.x + 24,
        foldersCard.y + 62,
        2,
        186,
        204,
        224
    );

    BitmapFont::drawText(
        g,
        "SELECT: A / ENTER    MENU: BROWSE FILES    PLATFORM: " + std::string(platform::currentPlatformName()),
        64,
        h - 86,
        2,
        148,
        163,
        184
    );
}

void TvFrontendApp::renderConsoleGames(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, adapters::consoleDisplayName(selectedConsole_), 64, 42, 4, 241, 245, 249);

    const auto* defCore = registry_.defaultCoreForConsole(selectedConsole_);
    std::string headerSub = "GAMES / KITFS FILE BROWSER / CORE ROMS FOLDER / CONTROLS";
    if (defCore) {
        const std::string folderUri = coreStorageConfig_->effectiveCoreRomsFolderUri(
            defCore->coreId,
            selectedConsole_
        );
        headerSub = "CORE: " + defCore->displayName + "  |  ROMS: " +
            truncateText(formatDisplayUri(folderUri), 60);
    }
    BitmapFont::drawText(g, headerSub, 64, 88, 2, 148, 163, 184);

    const auto games = libraryIndex_->gamesForConsole(selectedConsole_);
    const int gameCount = static_cast<int>(games.size());
    constexpr int kActionRows = 4;
    const int totalItems = gameCount + kActionRows;
    constexpr int kVisibleRows = 7;

    const int rowH = 58;
    const int rowGap = 10;
    const int rowW = w - 128;
    int y = 136;

    const int startIdx = std::clamp(gameListScroll_, 0, std::max(0, totalItems - 1));
    const int endIdx = std::min(totalItems, startIdx + kVisibleRows);

    const auto cores = registry_.coresForConsole(selectedConsole_);
    const std::string coreLabel = (cores.size() == 1) ? cores.front().displayName : "SPECIFIC CORE";

    for (int i = startIdx; i < endIdx; ++i) {
        const bool focused = (i == gameListIndex_);
        drawCard(g, { 64, y, rowW, rowH }, focused, focused);

        if (i < gameCount) {
            const auto& game = games[static_cast<std::size_t>(i)];
            std::string label = game.title();
            if (auto parsed = kitfs::Uri::parse(game.identity.effectiveUri());
                parsed.ok() && parsed->isRemote()) {
                label = "[" + std::string(kitfs::protocolBadge(parsed->protocol())) + "] " + label;
            }
            BitmapFont::drawText(g, truncateText(label, 52), 86, y + 20, 2, 241, 245, 249);

            const char* status = !game.fileAvailable
                ? "MISSING - RE-IMPORT"
                : (game.resumeAvailable ? "RESUME AVAILABLE" : "READY TO PLAY");
            BitmapFont::drawText(g, status, w - 340, y + 20, 2, 203, 213, 225);
        } else if (i == gameCount + 0) {
            BitmapFont::drawText(g, "BROWSE FOR ROM FILE (KITFS)", 86, y + 20, 2, 45, 212, 191);
            BitmapFont::drawText(g, "LOCAL / NETWORK", w - 300, y + 20, 2, 186, 204, 224);
        } else if (i == gameCount + 1) {
            BitmapFont::drawText(g, "SET ROMS FOLDER (" + coreLabel + ")", 86, y + 20, 2, 45, 212, 191);
            const char* tag = (defCore && coreStorageConfig_->hasCustomCoreRomsFolder(defCore->coreId))
                ? "CUSTOM FOLDER"
                : "DEFAULT FOLDER";
            BitmapFont::drawText(g, tag, w - 300, y + 20, 2, 186, 204, 224);
        } else if (i == gameCount + 2) {
            BitmapFont::drawText(g, "CORE FOLDERS & STORAGE SOURCES", 86, y + 20, 2, 241, 245, 249);
            BitmapFont::drawText(g, "KITFS SETTINGS", w - 300, y + 20, 2, 186, 204, 224);
        } else {
            BitmapFont::drawText(g, "CONFIGURE CONTROLLER (WIZARD)", 86, y + 20, 2, 241, 245, 249);
            BitmapFont::drawText(g, "CONTROLS", w - 300, y + 20, 2, 186, 204, 224);
        }

        y += rowH + rowGap;
    }

    if (games.empty()) {
        BitmapFont::drawText(
            g,
            "NO GAMES SCANNED YET - USE BROWSE FOR ROM FILE OR SET ROMS FOLDER ABOVE",
            64,
            h - 92,
            2,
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
    BitmapFont::drawText(g, heading, 64, 42, 4, 241, 245, 249);
    BitmapFont::drawText(
        g,
        "SELECT A CORE TO SET ITS ROMS FOLDER VIA KITFS OR MANAGE NETWORK SHARES",
        64,
        88,
        2,
        148,
        163,
        184
    );

    const auto rows = buildCoreSettingsRows();
    const int count = static_cast<int>(rows.size());
    constexpr int kVisible = 6;
    const int startIdx = std::clamp(coreSettingsScroll_, 0, std::max(0, count - 1));
    const int endIdx = std::min(count, startIdx + kVisible);

    const int rowH = 70;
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
            truncateText(row.primaryLabel, 64),
            86,
            y + 14,
            2,
            isAccentRow ? 45 : 241,
            isAccentRow ? 212 : 245,
            isAccentRow ? 191 : 249
        );
        BitmapFont::drawText(
            g,
            truncateText(row.secondaryLabel, 72),
            86,
            y + 42,
            2,
            186,
            204,
            224
        );

        const int metaW = BitmapFont::measureWidth(row.rightMeta, 2);
        BitmapFont::drawText(
            g,
            row.rightMeta,
            w - 86 - metaW,
            y + 26,
            2,
            241,
            245,
            249
        );
        y += rowH + rowGap;
    }

    BitmapFont::drawText(
        g,
        "SELECT/LEFT/RIGHT: EDIT    MENU: RESCAN CORE / REMOVE SOURCE    BACK: RETURN",
        64,
        h - 86,
        2,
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
    const int mw = 820;
    const int baseH = 160 + fieldRows * 44;
    const int mh = addSourceModal_.oskOpen ? (baseH + 186) : baseH;
    const int mx = (w - mw) / 2;
    const int my = std::max(16, (h - mh) / 2);
    drawCard(g, { mx, my, mw, mh }, true);

    BitmapFont::drawText(g, "ADD KITFS STORAGE SOURCE", mx + 28, my + 18, 3, 45, 212, 191);
    BitmapFont::drawText(
        g,
        "TYPE DIRECTLY OR PRESS SELECT FOR ON-SCREEN KEYBOARD (BLANK USER = GUEST/PROMPT)",
        mx + 28,
        my + 52,
        2,
        148,
        163,
        184
    );

    auto drawField = [&](int fy, const char* name, const std::string& val, bool isPlaceholder,
                         AddSourceModalState::Field field) {
        const bool focused = !addSourceModal_.oskOpen && addSourceModal_.focusedField == field;
        BitmapFont::drawText(g, name, mx + 28, fy + 10, 2, 186, 204, 224);
        const kit2d::Rect box { mx + 220, fy, mw - 248, 36 };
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
        BitmapFont::drawText(g, truncateText(display, 44), box.x + 12, box.y + 11, 2, cr, cg, cb);
    };

    int fy = my + 84;
    drawField(
        fy,
        "PROTOCOL",
        std::string("< ") + proto.displayName + " >",
        false,
        AddSourceModalState::Field::Protocol
    );
    fy += 44;

    drawField(
        fy,
        "LABEL (OPT)",
        addSourceModal_.label.empty() ? "LIVING ROOM NAS" : addSourceModal_.label,
        addSourceModal_.label.empty(),
        AddSourceModalState::Field::Label
    );
    fy += 44;

    drawField(
        fy,
        proto.isSmb ? "SERVER/SHARE" : (proto.isRemote ? "HOST / PATH" : "LOCAL PATH"),
        addSourceModal_.location.empty() ? proto.placeholder : addSourceModal_.location,
        addSourceModal_.location.empty(),
        AddSourceModalState::Field::Location
    );
    fy += 44;

    if (proto.isRemote) {
        drawField(
            fy,
            "USER (OPT)",
            addSourceModal_.username.empty() ? "(GUEST OR PROMPT ON CONNECT)" : addSourceModal_.username,
            addSourceModal_.username.empty(),
            AddSourceModalState::Field::Username
        );
        fy += 44;

        const std::string maskedPass(addSourceModal_.password.size(), '*');
        drawField(
            fy,
            "PASS (OPT)",
            maskedPass.empty() ? "(OPTIONAL)" : maskedPass,
            maskedPass.empty(),
            AddSourceModalState::Field::Password
        );
        fy += 44;

        if (proto.isSmb) {
            drawField(
                fy,
                "DOMAIN (OPT)",
                addSourceModal_.domain.empty() ? "(OPTIONAL WORKGROUP)" : addSourceModal_.domain,
                addSourceModal_.domain.empty(),
                AddSourceModalState::Field::Domain
            );
            fy += 44;
        }
        drawField(
            fy,
            "SAVE LOGIN",
            addSourceModal_.saveCredentials ? "[ON]  AUTO-RECONNECT NEXT LAUNCH" : "[OFF] SESSION ONLY",
            false,
            AddSourceModalState::Field::SaveCredentials
        );
        fy += 44;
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
        fy += 44;
    }

    const int btnY = fy + 10;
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
        btnY + 14,
        2,
        241,
        245,
        249
    );

    drawCard(g, { mx + 48 + btnW, btnY, btnW, 44 }, cancelFocus, cancelFocus);
    BitmapFont::drawTextCentered(g, "CANCEL", mx + 48 + btnW + btnW / 2, btnY + 14, 2, 241, 245, 249);

    if (addSourceModal_.oskOpen) {
        const auto& rows = kitfs::ui::BrowserController::oskRows(addSourceModal_.oskUpper);
        const int oskY = btnY + 56;
        const int keyH = 30;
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
                BitmapFont::drawTextCentered(g, ch, kr.x + kr.width / 2, kr.y + 8, 2, 241, 245, 249);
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
            BitmapFont::drawTextCentered(g, utilLabels[static_cast<std::size_t>(c)], kr.x + kr.width / 2, kr.y + 8, 2, 241, 245, 249);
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
    BitmapFont::drawText(g, "SELECT CONTROLLERS", 64, 48, 4, 241, 245, 249);
    const std::string sub = (activeGame_.has_value() ? activeGame_->title() : "NES") + " / " +
        adapters::consoleDisplayName(selectedConsole_);
    BitmapFont::drawText(g, sub, 64, 92, 2, 148, 163, 184);

    const int marginX = 64;
    const int gap = 24;
    const int colW = (w - marginX * 2 - gap * 2) / 3;
    const int colY = 160;
    const int colH = 340;

    // Column 0: Player 1
    drawCard(g, { marginX, colY, colW, colH }, portAssigner_.deviceForPort(0).has_value());
    BitmapFont::drawTextCentered(g, "PLAYER 1", marginX + colW / 2, colY + 28, 3, 241, 245, 249);
    if (const auto p1Id = portAssigner_.deviceForPort(0)) {
        const auto id = deviceRegistry_.findIdentity(*p1Id);
        BitmapFont::drawTextCentered(g, id ? id->displayName : "GAMEPAD", marginX + colW / 2, colY + 170, 2, 45, 212, 191);
        BitmapFont::drawTextCentered(g, "READY", marginX + colW / 2, colY + 210, 2, 148, 163, 184);
    } else {
        BitmapFont::drawTextCentered(g, "PRESS LEFT TO JOIN", marginX + colW / 2, colY + 180, 2, 148, 163, 184);
    }

    // Column 1: Unassigned
    const int midX = marginX + colW + gap;
    drawCard(g, { midX, colY, colW, colH }, false);
    BitmapFont::drawTextCentered(g, "UNASSIGNED", midX + colW / 2, colY + 28, 3, 241, 245, 249);
    int uy = colY + 100;
    const auto unassigned = portAssigner_.unassignedDevices();
    for (const auto& dev : unassigned) {
        BitmapFont::drawTextCentered(g, dev.displayName, midX + colW / 2, uy, 2, 226, 232, 240);
        BitmapFont::drawTextCentered(g, "MOVE LEFT OR RIGHT", midX + colW / 2, uy + 24, 2, 148, 163, 184);
        uy += 64;
    }
    if (unassigned.empty() && deviceRegistry_.connectedDevices().empty()) {
        BitmapFont::drawTextCentered(g, "NO GAMEPADS CONNECTED", midX + colW / 2, colY + 170, 2, 248, 113, 113);
    }

    // Column 2: Player 2
    const int rightX = midX + colW + gap;
    drawCard(g, { rightX, colY, colW, colH }, portAssigner_.deviceForPort(1).has_value());
    BitmapFont::drawTextCentered(g, "PLAYER 2", rightX + colW / 2, colY + 28, 3, 241, 245, 249);
    if (const auto p2Id = portAssigner_.deviceForPort(1)) {
        const auto id = deviceRegistry_.findIdentity(*p2Id);
        BitmapFont::drawTextCentered(g, id ? id->displayName : "GAMEPAD", rightX + colW / 2, colY + 170, 2, 45, 212, 191);
        BitmapFont::drawTextCentered(g, "READY", rightX + colW / 2, colY + 210, 2, 148, 163, 184);
    } else {
        BitmapFont::drawTextCentered(g, "OPTIONAL", rightX + colW / 2, colY + 180, 2, 148, 163, 184);
    }

    // Start CTA button
    const kit2d::Rect startBtn { w / 2 - 190, h - 150, 380, 58 };
    drawCard(g, startBtn, portAssigner_.canStartGame(), portAssigner_.canStartGame());
    BitmapFont::drawTextCentered(g, "START: PLAY", w / 2, startBtn.y + 20, 3, 241, 245, 249);
}

void TvFrontendApp::renderControlsWizard(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "CONFIGURE NES CONTROLLER", 64, 42, 4, 241, 245, 249);

    const std::string stepLabel = mappingWizard_.targetDevice().displayName + " / STEP " +
        std::to_string(mappingWizard_.currentStepIndex() + 1) + " OF " +
        std::to_string(mappingWizard_.totalSteps());
    BitmapFont::drawText(g, stepLabel, 64, 88, 2, 148, 163, 184);

    const auto activeAction = mappingWizard_.currentAction();
    const kit2d::Rect diagramBounds { w / 2 - 280, 145, 560, 250 };
    ControllerDiagram::drawNesController(
        g,
        diagramBounds,
        activeAction ? std::optional<adapters::ActionId>(activeAction->id) : std::nullopt
    );

    if (mappingWizard_.state() == input::WizardState::Review) {
        BitmapFont::drawTextCentered(g, "REVIEW LAYOUT - PRESS SELECT TO CONFIRM", w / 2, 440, 3, 45, 212, 191);
    } else if (activeAction.has_value()) {
        BitmapFont::drawTextCentered(
            g,
            "PRESS THE BUTTON FOR " + activeAction->displayName,
            w / 2,
            435,
            3,
            241,
            245,
            249
        );
    }

    BitmapFont::drawTextCentered(g, mappingWizard_.lastStatusMessage(), w / 2, 488, 2, 148, 163, 184);

    // Show configured Turbo B / Turbo A bindings and repeat speed.
    const auto& wp = mappingWizard_.workingProfile();
    const auto& devType = mappingWizard_.targetDevice().controllerTypeKey;
    const auto tb = wp.bindingFor(adapters::ActionId::TurboB);
    const auto ta = wp.bindingFor(adapters::ActionId::TurboA);
    const std::string turboInfo = "TURBO B: " + (tb ? tb->displayLabel(devType) : "UNBOUND") +
        "    TURBO A: " + (ta ? ta->displayLabel(devType) : "UNBOUND") +
        "    SPEED: " + input::turboSpeedLabel(wp.turboSpeed);
    BitmapFont::drawTextCentered(g, turboInfo, w / 2, 534, 2, 45, 212, 191);

    // Progress bar matching Page 3 mockup
    const int barX = 96;
    const int barW = w - 192;
    const int barY = h - 98;
    g.setColor(49, 73, 98, 255);
    g.fillRect({ barX, barY, barW, 12 });
    const std::size_t total = std::max<std::size_t>(1, mappingWizard_.totalSteps());
    const std::size_t completed = mappingWizard_.state() == input::WizardState::Review
        ? total
        : mappingWizard_.currentStepIndex();
    const int fillW = static_cast<int>((barW * completed) / total);
    g.setColor(45, 212, 191, 255);
    g.fillRect({ barX, barY, fillW, 12 });
}

void TvFrontendApp::renderCheats(kit2d::Graphics& g, int w, int h) {
    const std::string title = (activeGame_.has_value() ? activeGame_->title() : "NES") + " / CHEATS";
    BitmapFont::drawText(g, title, 64, 42, 4, 241, 245, 249);
    BitmapFont::drawText(g, "SAVED CHEATS FOR THIS GAME (MENU TO SWITCH KEYBOARD)", 64, 86, 2, 148, 163, 184);

    int y = 132;
    const int rowW = w - 128;
    for (int i = 0; i < static_cast<int>(activeGameCheats_.size()); ++i) {
        const auto& grp = activeGameCheats_[static_cast<std::size_t>(i)];
        const bool focused = (!cheatsFocusOnKeyboard_ && i == cheatSelectionIndex_);
        drawCard(g, { 64, y, rowW, 50 }, focused);
        BitmapFont::drawText(g, grp.name, 86, y + 17, 2, 241, 245, 249);

        const std::string countStr = std::to_string(grp.codes.size()) + " GAME GENIE CODE" +
            (grp.codes.size() == 1 ? "" : "S");
        BitmapFont::drawText(g, countStr, w - 420, y + 17, 2, 148, 163, 184);

        // Toggle pill
        const kit2d::Rect pill { w - 140, y + 12, 56, 26 };
        g.setColor(grp.enabled ? 18 : 71, grp.enabled ? 138 : 85, grp.enabled ? 132 : 105, 255);
        g.fillRect(pill);
        g.setColor(241, 245, 249, 255);
        g.fillRect({ grp.enabled ? pill.x + 32 : pill.x + 4, pill.y + 4, 18, 18 });
        y += 60;
    }

    const int kbY = std::max(y + 44, h - 220);
    gameGenieKeyboard_.render(g, 64, kbY, w - 128);
}

void TvFrontendApp::renderPlaying(kit2d::Graphics& g, int w, int h) {
    g.setColor(0, 0, 0, 255);
    g.clear();

    if (platform_.hasEmulatorTexture()) {
        const auto timing = emulationHost_.timingInfo();
        const float targetAspect = timing.aspectRatio > 0.1f ? timing.aspectRatio : (4.0f / 3.0f);
        int dstW = w;
        int dstH = static_cast<int>(static_cast<float>(w) / targetAspect);
        if (dstH > h) {
            dstH = h;
            dstW = static_cast<int>(static_cast<float>(h) * targetAspect);
        }
        const int dstX = (w - dstW) / 2;
        const int dstY = (h - dstH) / 2;
        platform_.renderEmulatorFrame(dstX, dstY, dstW, dstH);
    } else {
        BitmapFont::drawTextCentered(g, "LOADING EMULATOR FRAME...", w / 2, h / 2 - 12, 3, 148, 163, 184);
    }
}

void TvFrontendApp::renderPauseOverlay(kit2d::Graphics& g, int w, int h) {
    g.setColor(8, 15, 26, 200);
    g.fillRect({ 0, 0, w, h });

    const int panelW = 460;
    const int panelH = 520;
    const int panelX = (w - panelW) / 2;
    const int panelY = (h - panelH) / 2;
    drawCard(g, { panelX, panelY, panelW, panelH }, false);
    BitmapFont::drawTextCentered(g, "PAUSED", w / 2, panelY + 24, 3, 241, 245, 249);

    int y = panelY + 76;
    for (int i = 0; i < static_cast<int>(kPauseMenuItems.size()); ++i) {
        const bool focused = (i == pauseMenuIndex_);
        drawCard(g, { panelX + 28, y, panelW - 56, 44 }, focused, focused);
        BitmapFont::drawTextCentered(g, kPauseMenuItems[static_cast<std::size_t>(i)], w / 2, y + 14, 2, 241, 245, 249);
        y += 52;
    }
}

void TvFrontendApp::renderDisconnectOverlay(kit2d::Graphics& g, int w, int h) {
    g.setColor(8, 15, 26, 215);
    g.fillRect({ 0, 0, w, h });

    const kit2d::Rect box { w / 2 - 340, h / 2 - 130, 680, 260 };
    drawCard(g, box, true);
    BitmapFont::drawTextCentered(g, "CONTROLLER DISCONNECTED", w / 2, box.y + 36, 3, 245, 196, 81);
    BitmapFont::drawTextCentered(g, "RECONNECT YOUR CONTROLLER TO RESUME", w / 2, box.y + 105, 2, 241, 245, 249);
    BitmapFont::drawTextCentered(g, "SELECT: ASSIGN REPLACEMENT    BACK: EXIT TO LIBRARY", w / 2, box.y + 172, 2, 148, 163, 184);
}

} // namespace retroblast::frontend
