#pragma once

#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/frontend/FocusGraph.hpp"
#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/MappingWizard.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/storage/CheatStore.hpp"
#include "retroblast/storage/CoreStorageConfig.hpp"
#include "retroblast/storage/LibraryIndex.hpp"
#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <kit2d/scene/Viewport.hpp>
#include <kit2d/sprite/SpriteBatch.hpp>
#include <kitfs/kitfs.hpp>
#include <kitfs/ui/ui.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace retroblast::frontend {

enum class TvScreen : std::uint8_t {
    ConsoleLibrary = 0,
    ConsoleGames,
    CoreSettings,
    FileBrowser,
    AssignControllers,
    ControlsWizard,
    Cheats,
    Playing,
    PauseMenu,
    DisconnectPrompt,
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
    kitfs::FileSystem& fileSystem() noexcept { return fileSystem_; }
    const kitfs::FileSystem& fileSystem() const noexcept { return fileSystem_; }
    storage::CoreStorageConfig& coreStorageConfig() noexcept { return *coreStorageConfig_; }
    const storage::CoreStorageConfig& coreStorageConfig() const noexcept { return *coreStorageConfig_; }
    storage::LibraryIndex& libraryIndex() noexcept { return *libraryIndex_; }
    const storage::LibraryIndex& libraryIndex() const noexcept { return *libraryIndex_; }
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
    void dispatchUiEvent(const platform::PlatformUiEvent& ev);
    void dispatchTextChar(char ch);
    void dispatchBackspace();
    void renderSingleFrame();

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
    void handleConsoleGamesInput(const platform::PlatformUiEvent& ev);
    void handleCoreSettingsInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceModalInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceModalPointer(const platform::PlatformPointerEvent& ptr);
    void handleAddSourceOskInput(const platform::PlatformUiEvent& ev);
    void handleAddSourceTextChar(char ch);
    void handleAddSourceBackspace();
    std::vector<AddSourceModalState::Field> visibleAddSourceFields() const;
    std::string* activeAddSourceTextBuffer();
    void submitAddSourceModal();
    void handleFileBrowserInput(const platform::PlatformUiEvent& ev);
    void handleAssignControllersInput(const platform::PlatformUiEvent& ev);
    void handleControlsWizardInput(const platform::PlatformUiEvent& ev);
    void handleCheatsInput(const platform::PlatformUiEvent& ev);
    void handlePauseMenuInput(const platform::PlatformUiEvent& ev);
    void handleDisconnectPromptInput(const platform::PlatformUiEvent& ev);

    bool prepareGameLaunch(const storage::LibraryGameEntry& game, bool showAssignmentFirst);
    bool startLoadedGameSession();
    void openControlsWizardFromCurrentContext();
    void openCheatsFromCurrentContext();
    void saveActiveBatteryRam();
    bool saveQuickStateSlot(int slotIndex);
    bool loadQuickStateSlot(int slotIndex);
    void exitGameToLibrary();

    void renderFrame();
    void renderConsoleLibrary(kit2d::Graphics& g, int w, int h);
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
    std::unique_ptr<storage::CheatStore> cheatStore_;
    std::unique_ptr<storage::ProfileStore> profileStore_;
    std::unique_ptr<storage::CoreStorageConfig> coreStorageConfig_;
    std::unique_ptr<storage::LibraryIndex> libraryIndex_;

    kitfs::FileSystem fileSystem_;
    kitfs::TextEncoding selectedFsEncoding_ { kitfs::TextEncoding::Auto };
    std::unique_ptr<kitfs::ui::BrowserView> browserView_;
    BrowserSessionContext browserContext_ {};
    std::optional<kitfs::MaterializedFile> activeRomMaterialized_;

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
    std::vector<TvScreen> screenStack_;

    adapters::ConsoleId selectedConsole_ { adapters::ConsoleId::Nes };
    std::optional<adapters::ConsoleId> coreSettingsFilterConsole_;
    int consoleGridIndex_ { 0 };
    int gameListIndex_ { 0 };
    int gameListScroll_ { 0 };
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
    std::string statusBanner_;
    bool running_ { false };
};

} // namespace retroblast::frontend
