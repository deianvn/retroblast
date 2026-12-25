#pragma once
#include "retroblast/frontend/StatusMessage.hpp"

#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/frontend/FocusGraph.hpp"
#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/MenuNavigationRepeat.hpp"
#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/MappingWizard.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/storage/CheatStore.hpp"
#include "retroblast/storage/EmulatorSettings.hpp"
#include "retroblast/storage/CoreStorageConfig.hpp"
#include "retroblast/storage/LibraryIndex.hpp"
#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/RomContent.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <kit2d/scene/Viewport.hpp>
#include <kit2d/sprite/SpriteBatch.hpp>
#include <kitfs/kitfs.hpp>
#include <kitfs/ui/ui.hpp>

#include <cstdint>
#include <future>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <unordered_set>

namespace retroblast::frontend {

enum class TvScreen : std::uint8_t {
    ConsoleLibrary = 0,
    ConsoleMenu,
    ConsoleGames,
    ArchiveGames,
    LoadHistory,
    EmulatorSettings,
    NavigationSetup,
    ControllerSetup,
    VideoSettings,
    CoreSettings,
    FileBrowser,
    AssignControllers,
    ControlsWizard,
    Cheats,
    Playing,
    PauseMenu,
    DisconnectPrompt,
    Loading,
    GlobalSettings,
    ModifierButtons,
    UsbControllers,
};

struct LaunchOptions {
    std::filesystem::path dataDirOverride;
    std::filesystem::path corePathOverride;
    std::filesystem::path initialRomPath;
    std::string initialRomUri;
    std::string initialFilenameEncoding; // e.g. "cp1251", "cp1253", "koi8-r", "auto"
    std::vector<std::pair<std::string, std::string>> coreRomsFolderOverrides; // (coreId, uriOrPath)
    std::vector<std::pair<std::string, std::string>> initialMounts;           // (label, uri)
    bool fullscreen { false };
    bool hidden { false };
    int headlessFrames { 0 }; // >0 runs N frames cleanly and exits (automated smoke testing)
};

// Coordinates the TV-first screen stack, KitFS file browser & core ROM folder workflows,
// shared Controls/Cheats/Assignment flows, kit2d UI rendering, and decoupled LibretroHost execution.
class TvFrontendApp {
public:
    TvFrontendApp();
    ~TvFrontendApp();

    bool initialize(const LaunchOptions& options, std::string* errorOut = nullptr);
    int run();
    void shutdown();

    TvScreen currentScreen() const noexcept { return currentScreen_; }
    const std::string& statusBanner() const noexcept { return statusBanner_; }

    // Programmatic accessors & triggers (used by UI flows and automated integration tests).
    input::DeviceRegistry& deviceRegistry() noexcept { return deviceRegistry_; }
    const input::MappingWizard& mappingWizard() const noexcept { return mappingWizard_; }
    const host::LibretroHost& emulationHost() const noexcept { return emulationHost_; }
    const storage::EmulatorSettings& emulatorSettings() const noexcept { return *emulatorSettings_; }
    int focusedGameIndex() const noexcept { return gameListIndex_; }
    kitfs::FileSystem& fileSystem() noexcept { return fileSystem_; }
    const kitfs::FileSystem& fileSystem() const noexcept { return fileSystem_; }
    storage::CoreStorageConfig& coreStorageConfig() noexcept { return *coreStorageConfig_; }
    const storage::CoreStorageConfig& coreStorageConfig() const noexcept { return *coreStorageConfig_; }
    storage::LibraryIndex& libraryIndex() noexcept { return *libraryIndex_; }
    const storage::LibraryIndex& libraryIndex() const noexcept { return *libraryIndex_; }
    adapters::ConsoleId selectedConsole() const noexcept { return selectedConsole_; }
    adapters::CoreRegistry& coreRegistry() noexcept { return registry_; }
    const adapters::CoreRegistry& coreRegistry() const noexcept { return registry_; }
    kitfs::ui::BrowserController* browserController() noexcept;

    void openFileBrowser(
        std::optional<adapters::ConsoleId> console = std::nullopt,
        std::string coreId = {}
    );
    void openCoreRomsFolderPicker(const std::string& coreId);
    void openCoreSettings(std::optional<adapters::ConsoleId> filterConsole = std::nullopt);
    void openAddSourceModal(bool openAfterAdd = true);
    bool isAddSourceModalOpen() const noexcept { return addSourceModal_.open; }
    bool setCoreRomsFolderAndScan(
        const std::string& coreId,
        std::string_view folderUriOrPath,
        std::string* errorOut = nullptr
    );
    void setFilenameEncoding(kitfs::TextEncoding encoding);
    kitfs::TextEncoding filenameEncoding() const noexcept { return selectedFsEncoding_; }
    void dispatchDeviceConnected(const input::DeviceIdentity& device);
    void dispatchDeviceDisconnected(input::DeviceRuntimeId device);
    void updateControllerMapping(input::MappingWizard::TimePoint now = input::MappingWizard::Clock::now(),
                                 float elapsedSeconds = 0);
    void dispatchControllerInputBatch(const std::vector<input::WizardCaptureEvent>& captures,
        const std::vector<platform::PlatformUiEvent>& commands);
    void dispatchControllerEvent(const input::WizardCaptureEvent& event);
    void dispatchUiEvent(const platform::PlatformUiEvent& ev);
    void dispatchTextChar(char ch);
    void dispatchBackspace();
    void renderSingleFrame();
    void updateLoading();
    bool isLoading() const noexcept { return loadingInProgress_.load(); }

private:
    enum class BrowserPurpose : std::uint8_t {
        BrowseAndLaunchRom = 0,
        SelectCoreRomsFolder,
        PendingLaunchAuth,
    };

    struct BrowserSessionContext {
        BrowserPurpose purpose { BrowserPurpose::BrowseAndLaunchRom };
        std::optional<adapters::ConsoleId> targetConsole;
        std::string targetCoreId;
    };

    struct CoreSettingsRow {
        enum class Kind : std::uint8_t {
            CoreSetFolder,
            CoreResetDefault,
            FilenameEncoding,
            AddSource,
            CustomMount,
        };
        Kind kind { Kind::CoreSetFolder };
        adapters::ConsoleId console { adapters::ConsoleId::Nes };
        std::string coreId;
        std::string mountId;
        std::string primaryLabel;
        std::string secondaryLabel;
        std::string rightMeta;
    };

    struct AddSourceModalState {
        enum class Field : int {
            Protocol = 0,
            Label = 1,
            Location = 2,
            Username = 3,
            Password = 4,
            Domain = 5,
            SaveCredentials = 6,
            FilenameEncoding = 7,
            Submit = 8,
            Cancel = 9
        };

        bool open { false };
        bool openAfterAdd { false };
        int protocolIndex { 0 }; // 0=smb, 1=smbs, 2=ftp, 3=ftps, 4=webdav, 5=webdavs, 6=file
        std::string label;
        std::string location;
        std::string username;
        std::string password;
        std::string domain;
        bool saveCredentials { true };
        int filenameEncodingIndex { 0 }; // 0 = App Default, 1..N = kitfs::supportedTextEncodings()
        Field focusedField { Field::Protocol };
        bool oskOpen { false };
        int oskRow { 1 };
        int oskCol { 0 };
        bool oskUpper { false };
    };

    void pushScreen(TvScreen screen);
    void popScreen();
    void setRootScreen(TvScreen screen);

    void configureFileSystemMounts();
    void scanAllConfiguredCoreFolders();
    bool isTextEntryActive() const noexcept;
    void openFileBrowserForLaunchAuth(const kitfs::Uri& fileUri);
    void handleBrowserFileOpened(kitfs::Resource resource);
    void handleBrowserDirectorySelected(kitfs::Resource directory);
    std::vector<CoreSettingsRow> buildCoreSettingsRows() const;
    void cycleFilenameEncoding(int delta);
    std::string formatDisplayUri(std::string_view uriStr) const;
    void rescanCoreFolder(const std::string& coreId);

    void handleUiEvent(const platform::PlatformUiEvent& ev);
    void handleConsoleLibraryInput(const platform::PlatformUiEvent& ev);
    void handleConsoleMenuInput(const platform::PlatformUiEvent& ev);

    void handleControllerSetupInput(const platform::PlatformUiEvent& ev);
    void handleModifierButtonsInput(const platform::PlatformUiEvent& ev);
    void renderModifierButtons(kit2d::Graphics& g, int w, int h);
    void beginControllerSection(input::MappingSection section);
    void renderControllerConfiguration(kit2d::Graphics& g, int w, int h, bool recording);
    void renderKeyboardConfiguration(kit2d::Graphics& g, int w, int h, bool recording);
    void handleVideoSettingsInput(const platform::PlatformUiEvent& ev);
    void openVideoSettings();
    int emulatorSettingsIndex_ = 0;
    const adapters::CoreDescriptor* selectedCore() const;
    bool loadSelectedCore(const adapters::CoreDescriptor& core);
    void saveVideoSettings();
    std::vector<host::CoreOptionInfo> videoOptions() const;
    std::vector<storage::LibraryGameEntry> currentGameList() const;
    void handleConsoleGamesInput(const platform::PlatformUiEvent& ev);
    void handleCoreSettingsInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceModalInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceModalPointer(const kit2d::PointerEvent& ptr);
    void handleAddSourceOskInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceTextChar(char ch);
    void handleAddSourceBackspace();
    std::vector<AddSourceModalState::Field> visibleAddSourceFields() const;
    std::string* activeAddSourceTextBuffer();
    void submitAddSourceModal();
    void handleFileBrowserInput(const platform::PlatformUiEvent& ev);
    void handleAssignControllersInput(const platform::PlatformUiEvent& ev);
    bool confirmControlsMapping();
    void finishControlsMappingIfReady();
    void handleControlsWizardInput(const platform::PlatformUiEvent& ev);
    void handleCheatsInput(const platform::PlatformUiEvent& ev);
    enum class PauseAction { Resume, Save, Load, Reset, Cheats, Disc, Analog, Close };
    struct PauseMenuEntry {
        PauseAction action;
        std::string label;
        input::DeviceRuntimeId deviceId {0};
    };
    std::vector<PauseMenuEntry> buildPauseMenuEntries() const;
    void setAnalogEnabled(input::DeviceRuntimeId deviceId, std::optional<bool> enabled);
    void handlePauseMenuInput(const platform::PlatformUiEvent& ev);
    void handleDisconnectPromptInput(const platform::PlatformUiEvent& ev);

    struct CoreLoadResult {
        adapters::CoreDescriptor core;
        std::vector<adapters::CoreOption> options;
        int aspect = 0;
        bool integer = false, linear = false;
        std::string error;
    };
    enum class LoadOutcome { Failed, Prepared, Archive, Loaded, Cancelled };
    enum class LoadStage { Reading, Archive, Core, Starting, Cancelling };
    struct LoadingResult {
        LoadOutcome outcome = LoadOutcome::Failed;
        storage::LibraryGameEntry game;
        std::optional<storage::PreparedRom> prepared;
        std::shared_ptr<storage::RomArchive> archive;
        std::string archiveUri, error;
        std::vector<storage::LibraryGameEntry> choices;
        std::optional<kitfs::Uri> authUri;
        std::optional<CoreLoadResult> core;
    };
    CoreLoadResult openCoreForLaunch(const adapters::CoreDescriptor& core, bool reuse);
    void applyCoreLoad(const CoreLoadResult& result);
    LoadingResult prepareRomInBackground(storage::LibraryGameEntry game, bool inferArchiveConsole,
        std::shared_ptr<storage::RomArchive> archive, std::string archiveUri, std::string previousCore);
    void renderLoading(kit2d::Graphics& g, int w, int h);
    bool prepareGameLaunch(const storage::LibraryGameEntry& game, bool showAssignmentFirst,
        bool inferArchiveConsole = false);
    bool startLoadedGameSession();
    void openControlsWizardFromCurrentContext(input::DeviceRuntimeId sourceDeviceId = 0);
    void openCheatsFromCurrentContext();
    void saveActiveBatteryRam();
    storage::StorageLayout storageForCore(const std::string& coreId) const;
    storage::SaveManager savesForCore(const std::string& coreId) const;
    bool saveHistoryEntry();
    void resumeGameplay();
    void openLoadHistory();
    void handleLoadHistoryInput(const platform::PlatformUiEvent& ev);
    void renderLoadHistory(kit2d::Graphics& g, int w, int h);
    void refreshLoadHistory();
    void loadHistoryEntry(const storage::SaveStateSlotMetadata& entry, bool archived, bool versionApproved = false);
    void openSaveActions(const storage::SaveStateSlotMetadata& entry, bool archived);
    void handleSaveDialogInput(const platform::PlatformUiEvent& ev);
    void renderSaveDialog(kit2d::Graphics& g, int w, int h);
    void closeSaveDialog();
    void typeSaveName(char ch);
    void backspaceSaveName();
    void commitSaveName();
    void handleEmulatorSettingsInput(const platform::PlatformUiEvent& ev);
    void renderEmulatorSettings(kit2d::Graphics& g, int w, int h);
    void handleGlobalSettingsInput(const platform::PlatformUiEvent& ev);
    void renderGlobalSettings(kit2d::Graphics& g, int w, int h);
    void handleUsbControllersInput(const platform::PlatformUiEvent& ev);
    void renderUsbControllers(kit2d::Graphics& g, int w, int h);
    void setHideVirtualControllers(bool hide);
    void openNavigationSetup(input::DeviceRuntimeId device = 0);
    void startNextNavigationSetup();
    void finishNavigationSetup();
    void leaveNavigationSetup();
    void handleNavigationSetupInput(const platform::PlatformUiEvent& ev);
    void renderNavigationSetup(kit2d::Graphics& g, int w, int h);
    const input::NavigationProfile* navigationFor(const input::DeviceIdentity& device) const;
    bool loadQuickStateSlot(int slotIndex);
    void exitGameToLibrary();

    void renderFrame();
    void renderConsoleLibrary(kit2d::Graphics& g, int w, int h);
    void renderConsoleMenu(kit2d::Graphics& g, int w, int h);
    void renderControllerSetup(kit2d::Graphics& g, int w, int h);
    void renderVideoSettings(kit2d::Graphics& g, int w, int h);
    void renderConsoleGames(kit2d::Graphics& g, int w, int h);
    void renderCoreSettings(kit2d::Graphics& g, int w, int h);
    void renderAddSourceModal(kit2d::Graphics& g, int w, int h);
    void renderFileBrowser(kit2d::Graphics& g, int w, int h);
    void renderAssignControllers(kit2d::Graphics& g, int w, int h);
    void renderControlsWizard(kit2d::Graphics& g, int w, int h);
    void renderCheats(kit2d::Graphics& g, int w, int h);
    void renderPlaying(kit2d::Graphics& g, int w, int h);
    void renderPauseOverlay(kit2d::Graphics& g, int w, int h);
    void renderDisconnectOverlay(kit2d::Graphics& g, int w, int h);

    LaunchOptions options_ {};
    adapters::CoreRegistry registry_;
    storage::StorageLayout storageLayout_ {};
    std::unique_ptr<storage::SaveManager> saveManager_;
    std::unique_ptr<storage::EmulatorSettings> emulatorSettings_;
    std::unique_ptr<storage::CheatStore> cheatStore_;
    std::unique_ptr<storage::ProfileStore> profileStore_;
    std::unique_ptr<storage::CoreStorageConfig> coreStorageConfig_;
    std::unique_ptr<storage::LibraryIndex> libraryIndex_;

    kitfs::FileSystem fileSystem_;
    kitfs::TextEncoding selectedFsEncoding_ { kitfs::TextEncoding::Auto };
    std::unique_ptr<kitfs::ui::BrowserView> browserView_;
    BrowserSessionContext browserContext_ {};
    std::optional<storage::PreparedRom> preparedRom_;
    std::future<LoadingResult> loadingFuture_;
    std::atomic<bool> loadingInProgress_ {false}, cancelLoading_ {false};
    std::atomic<LoadStage> loadingStage_ {LoadStage::Reading};
    bool loadingAssignment_ = true, loadingStartAfterPrepare_ = false, loadingBackgrounded_ = false;
    bool exitAfterLoading_ = false;
    std::string loadingTitle_;
    std::chrono::steady_clock::time_point loadingStarted_;

    input::DeviceRegistry deviceRegistry_;
    input::ProfileStoreMemory profileMemory_;
    input::PortAssigner portAssigner_;
    input::MappingWizard mappingWizard_;
    input::InputRouter inputRouter_;

    host::LibretroHost emulationHost_;
    platform::TvPlatform platform_;
    kit2d::Viewport uiViewport_ { 1280.0f, 720.0f, kit2d::Viewport::Fit };
    kit2d::SpriteBatch spriteBatch_ { 2048 };

    TvScreen currentScreen_ { TvScreen::ConsoleLibrary };
    MenuNavigationRepeat menuNavigationRepeat_;
    bool keyboardSetup_ { false };
    std::vector<TvScreen> screenStack_;

    adapters::ConsoleId selectedConsole_ { adapters::ConsoleId::Nes };
    std::optional<adapters::ConsoleId> coreSettingsFilterConsole_;
    int consoleMenuIndex_ { 0 };
    std::vector<storage::LibraryGameEntry> archiveGames_;
    std::shared_ptr<storage::RomArchive> romArchive_;
    std::string romArchiveUri_;
    std::vector<storage::SaveStateSlotMetadata> loadEntries_;
    int loadSelectionIndex_ {0};
    std::vector<storage::SaveStateSlotMetadata> archivedEntries_;
    int archiveSelectionIndex_ {0};
    bool loadArchivePane_ {false};
    std::optional<storage::SaveStateSlotMetadata> lastSavedEntry_;
    struct SaveDialogState {
        enum class Mode { None, Actions, Name, Delete, VersionWarning } mode { Mode::None };
        storage::SaveStateSlotMetadata entry;
        bool archived {false};
        std::string name;
        bool replaceName {true}, uppercase {false};
        int row {0}, column {0}, action {0};
    } saveDialog_;
    kit2d::Texture savePreview_;
    std::string savePreviewId_;
    std::vector<input::NavigationProfile> navigationProfiles_;
    std::optional<input::DeviceIdentity> navigationController_;
    input::NavigationWizard navigationWizard_;
    bool controllerJoinPending_ {false};
    bool assignmentReturnsToPause_ {false};
    std::vector<input::DeviceRuntimeId> pendingNavigation_;
    std::unordered_set<input::DeviceRuntimeId> navigationPrompted_;
    std::optional<storage::LibraryGameEntry> cheatGame_;
    std::optional<std::size_t> composingCheat_;
    std::optional<input::DeviceIdentity> setupController_;
    bool mappingAutoSaveAttempted_ {false};
    int controllerSetupSection_ {0};
    int modifierSettingsIndex_ {0};
    float controllerTilt_ {0};
    int videoSettingsIndex_ { 0 };
    int aspectMode_ { 0 }; // core aspect, 4:3, fill screen
    bool integerScaling_ { false };
    bool linearFiltering_ { false };
    std::vector<adapters::CoreOption> savedCoreOptions_;
    int consoleListIndex_ { 0 };
    bool libraryActionsFocused_ { false };
    int libraryActionIndex_ { 0 };
    int globalSettingsIndex_ { 0 };
    int usbControllerIndex_ { 0 };
    int gameListIndex_ { 0 };
    int gameListScroll_ { 0 };
    bool gameActionsFocused_ { false };
    int coreSettingsIndex_ { 0 };
    int coreSettingsScroll_ { 0 };
    AddSourceModalState addSourceModal_ {};
    int pauseMenuIndex_ { 0 };
    int cheatSelectionIndex_ { 0 };
    bool cheatsFocusOnKeyboard_ { false };
    GameGenieKeyboard gameGenieKeyboard_;

    std::optional<storage::LibraryGameEntry> activeGame_;
    std::vector<adapters::CheatGroup> activeGameCheats_;
    std::string activeCoreId_;
    std::uint64_t lastPresentedFrame_ { 0 };
    host::VideoFrame scratchVideoFrame_;
    StatusMessage statusBanner_;
    bool running_ { false };
};

} // namespace retroblast::frontend
