#include "TestHarness.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/frontend/FocusGraph.hpp"
#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/kitfs.hpp>

#include <chrono>
#include <filesystem>
#include <map>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::frontend;
using namespace retroblast::platform;
using namespace retroblast::storage;

std::vector<std::uint8_t> makeSyntheticNesRom(std::uint8_t marker) {
    std::vector<std::uint8_t> rom(16 + 16384 + 8192, 0);
    rom[0] = 'N';
    rom[1] = 'E';
    rom[2] = 'S';
    rom[3] = 0x1A;
    rom[4] = 1;
    rom[5] = 1;
    rom[16 + 0] = 0x4C;
    rom[16 + 1] = 0x00;
    rom[16 + 2] = 0x80;
    rom[16 + 3] = marker;
    rom[16 + 0x3FFC] = 0x00;
    rom[16 + 0x3FFD] = 0x80;
    return rom;
}

class ProtectedMockRemoteFtp final : public kitfs::VfsBackend {
public:
    ProtectedMockRemoteFtp() {
        files_["/RemoteQuest.nes"] = makeSyntheticNesRom(0x77);
    }

    std::string name() const override { return "ftp"; }
    kitfs::BackendCapabilities capabilities() const noexcept override {
        kitfs::BackendCapabilities caps;
        caps.requiresConnection = true;
        return caps;
    }
    bool buffersWritesUntilClose() const noexcept override { return true; }

    kitfs::Result<void> connect(
        const kitfs::Uri& endpoint,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "retro" || creds->password != "blast") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "NAS login required");
        }
        connected_.insert(endpoint.endpointKey());
        return kitfs::Result<void>::success();
    }
    void disconnect(const std::string& key) override { connected_.erase(key); }
    bool isConnected(const std::string& key) const override { return connected_.count(key) > 0; }

    kitfs::Result<std::vector<kitfs::Entry>> list(
        const kitfs::Uri& directory,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "retro" || creds->password != "blast") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "NAS login required");
        }
        std::vector<kitfs::Entry> out;
        if (directory.path() == "/") {
            for (const auto& [p, bytes] : files_) {
                kitfs::Entry e;
                e.name = p.substr(1);
                e.uri = directory.withoutCredentials().withPath(p).toString(false);
                e.type = kitfs::EntryType::File;
                e.size = bytes.size();
                out.push_back(std::move(e));
            }
        }
        return out;
    }

    kitfs::Result<kitfs::Entry> stat(
        const kitfs::Uri& target,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "retro" || creds->password != "blast") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "NAS login required");
        }
        if (target.path() == "/") {
            kitfs::Entry e;
            e.name = "/";
            e.uri = target.withoutCredentials().toString(false);
            e.type = kitfs::EntryType::Directory;
            return e;
        }
        if (const auto it = files_.find(target.path()); it != files_.end()) {
            kitfs::Entry e;
            e.name = target.filename();
            e.uri = target.withoutCredentials().toString(false);
            e.type = kitfs::EntryType::File;
            e.size = it->second.size();
            return e;
        }
        return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Not found");
    }

    kitfs::Result<std::unique_ptr<kitfs::InputStream>> openRead(
        const kitfs::Uri& target,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "retro" || creds->password != "blast") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "NAS login required");
        }
        const auto it = files_.find(target.path());
        if (it == files_.end()) {
            return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Not found");
        }
        return std::unique_ptr<kitfs::InputStream>(new kitfs::MemoryInputStream(it->second));
    }

    kitfs::Result<std::unique_ptr<kitfs::OutputStream>> openWrite(
        const kitfs::Uri&, kitfs::WriteMode, const std::optional<kitfs::Credentials>&
    ) override {
        return kitfs::Error::make(kitfs::ErrorCode::UnsupportedOperation, "Read-only mock");
    }
    kitfs::Result<void> mkdir(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override {
        return kitfs::Result<void>::success();
    }
    kitfs::Result<void> remove(const kitfs::Uri&, bool, const std::optional<kitfs::Credentials>&) override {
        return kitfs::Result<void>::success();
    }
    kitfs::Result<void> rename(
        const kitfs::Uri&, const kitfs::Uri&, const std::optional<kitfs::Credentials>&
    ) override {
        return kitfs::Result<void>::success();
    }

private:
    std::unordered_set<std::string> connected_;
    std::map<std::string, std::vector<std::uint8_t>> files_;
};

class MockSmbServerBackend final : public kitfs::VfsBackend {
public:
    MockSmbServerBackend() {
        files_["/Games/Contra.nes"] = makeSyntheticNesRom(0x88);
    }

    std::string name() const override { return "smb"; }
    kitfs::BackendCapabilities capabilities() const noexcept override {
        kitfs::BackendCapabilities caps;
        caps.requiresConnection = true;
        return caps;
    }
    bool buffersWritesUntilClose() const noexcept override { return false; }

    kitfs::Result<void> connect(
        const kitfs::Uri& endpoint,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "nasuser" ||
            creds->password != "naspass" || creds->domain != "WORKGROUP") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "SMB logon required");
        }
        connected_.insert(endpoint.endpointKey());
        return kitfs::Result<void>::success();
    }
    void disconnect(const std::string& key) override { connected_.erase(key); }
    bool isConnected(const std::string& key) const override { return connected_.count(key) > 0; }

    kitfs::Result<std::vector<kitfs::Entry>> list(
        const kitfs::Uri& directory,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "nasuser" ||
            creds->password != "naspass" || creds->domain != "WORKGROUP") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "SMB logon required");
        }
        std::vector<kitfs::Entry> out;
        if (directory.smbShare().empty()) {
            kitfs::Entry share;
            share.name = "Games";
            share.uri = directory.withoutCredentials().withPath("/Games").toString(false);
            share.type = kitfs::EntryType::Directory;
            out.push_back(std::move(share));
            return out;
        }
        if (directory.path() == "/Games") {
            kitfs::Entry rom;
            rom.name = "Contra.nes";
            rom.uri = directory.withoutCredentials().withPath("/Games/Contra.nes").toString(false);
            rom.type = kitfs::EntryType::File;
            rom.size = files_["/Games/Contra.nes"].size();
            out.push_back(std::move(rom));
        }
        return out;
    }

    kitfs::Result<kitfs::Entry> stat(
        const kitfs::Uri& target,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "nasuser" ||
            creds->password != "naspass" || creds->domain != "WORKGROUP") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "SMB logon required");
        }
        if (target.path() == "/" || target.path() == "/Games") {
            kitfs::Entry e;
            e.name = target.smbShare().empty() ? target.host() : "Games";
            e.uri = target.withoutCredentials().toString(false);
            e.type = kitfs::EntryType::Directory;
            return e;
        }
        if (const auto it = files_.find(target.path()); it != files_.end()) {
            kitfs::Entry e;
            e.name = "Contra.nes";
            e.uri = target.withoutCredentials().toString(false);
            e.type = kitfs::EntryType::File;
            e.size = it->second.size();
            return e;
        }
        return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Not found");
    }

    kitfs::Result<std::unique_ptr<kitfs::InputStream>> openRead(
        const kitfs::Uri& target,
        const std::optional<kitfs::Credentials>& creds
    ) override {
        if (!creds.has_value() || creds->username != "nasuser" ||
            creds->password != "naspass" || creds->domain != "WORKGROUP") {
            return kitfs::Error::make(kitfs::ErrorCode::AuthRequired, "SMB logon required");
        }
        const auto it = files_.find(target.path());
        if (it == files_.end()) {
            return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Not found");
        }
        return std::unique_ptr<kitfs::InputStream>(new kitfs::MemoryInputStream(it->second));
    }

    kitfs::Result<std::unique_ptr<kitfs::OutputStream>> openWrite(
        const kitfs::Uri&, kitfs::WriteMode, const std::optional<kitfs::Credentials>&
    ) override {
        return kitfs::Error::make(kitfs::ErrorCode::UnsupportedOperation, "Read-only mock");
    }
    kitfs::Result<void> mkdir(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override {
        return kitfs::Result<void>::success();
    }
    kitfs::Result<void> remove(const kitfs::Uri&, bool, const std::optional<kitfs::Credentials>&) override {
        return kitfs::Result<void>::success();
    }
    kitfs::Result<void> rename(
        const kitfs::Uri&, const kitfs::Uri&, const std::optional<kitfs::Credentials>&
    ) override {
        return kitfs::Result<void>::success();
    }

private:
    std::unordered_set<std::string> connected_;
    std::map<std::string, std::vector<std::uint8_t>> files_;
};

void testFocusGraphNavigation() {
    FocusGraph graph;
    // 3x2 console grid
    graph.addNode({ "nes", 0, 0, 200, 120, true });
    graph.addNode({ "snes", 220, 0, 200, 120, true });
    graph.addNode({ "n64", 440, 0, 200, 120, true });
    graph.addNode({ "genesis", 0, 140, 200, 120, true });
    graph.addNode({ "psx", 220, 140, 200, 120, true });
    graph.addNode({ "gba", 440, 140, 200, 120, true });

    RB_REQUIRE(graph.focusedId() == "nes", "Initial focus is NES");
    RB_REQUIRE(graph.move(FocusDirection::Right) && graph.focusedId() == "snes", "Right moves to SNES");
    RB_REQUIRE(graph.move(FocusDirection::Down) && graph.focusedId() == "psx", "Down moves to PlayStation");
    RB_REQUIRE(graph.move(FocusDirection::Right) && graph.focusedId() == "gba", "Right moves to GBA");
    RB_REQUIRE(graph.move(FocusDirection::Up) && graph.focusedId() == "n64", "Up moves to N64");
    RB_REQUIRE(graph.move(FocusDirection::Left) && graph.focusedId() == "snes", "Left moves back to SNES");
}

void testGameGenieKeyboardInput() {
    NesAdapter nes;
    GameGenieKeyboard kb;
    std::string submitted;

    // Helper to navigate to a specific (row, col) and press Select.
    auto pressKey = [&](int targetRow, int targetCol) -> bool {
        while (kb.focusedRow() != targetRow) kb.moveDown();
        while (kb.focusedCol() != targetCol) kb.moveRight();
        return kb.activate(nes, submitted);
    };

    // Type "OZTLLX" (Row 1 Col 1 = O, Row 0 Col 2 = Z, Row 0 Col 6 = T, Row 0 Col 3 = L, L, Row 1 Col 2 = X).
    RB_REQUIRE(!pressKey(1, 1), "Typed O");
    RB_REQUIRE(!pressKey(0, 2), "Typed Z");
    RB_REQUIRE(!pressKey(0, 6), "Typed T");
    RB_REQUIRE(!pressKey(0, 3), "Typed L");
    RB_REQUIRE(!pressKey(0, 3), "Typed L");

    // Trying to submit 5 chars fails with visible error instead of crashing or silently ignoring.
    RB_REQUIRE(!pressKey(1, 8), "5-char submit must fail");
    RB_REQUIRE(kb.lastError(), "Error flag set on invalid length");

    // Type final 'X' and submit.
    RB_REQUIRE(!pressKey(1, 2), "Typed X");
    RB_REQUIRE(kb.buffer() == "OZTLLX", "Buffer matches OZTLLX");
    RB_REQUIRE(pressKey(1, 8), "Valid 6-char Game Genie code submits cleanly");
    RB_REQUIRE(submitted == "OZTLLX" && kb.buffer().empty(), "Submitted code returned and buffer cleared");
}

void testHeadlessAppWithKit2dExternalBackend() {
    const auto dataDir = std::filesystem::temp_directory_path() / "retroblast_ui_smoke";
    std::filesystem::remove_all(dataDir);

    LaunchOptions opts;
    opts.dataDirOverride = dataDir;
    opts.hidden = true;
    opts.headlessFrames = 3;

    TvFrontendApp app;
    std::string err;
    RB_REQUIRE(app.initialize(opts, &err), "TvFrontendApp failed to init with kit2d+SDL3 backend: " + err);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "App boots on Console Library screen");
    RB_REQUIRE(app.run() == 0, "Headless UI render loop exited cleanly");

    std::filesystem::remove_all(dataDir);
}

void testKitfsBrowseAndLaunchRomEndToEnd() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ui_kitfs_browse";
    std::filesystem::remove_all(root);
    const auto dataDir = root / "data";
    const auto externalDir = root / "external_roms";
    std::filesystem::create_directories(externalDir);

    const auto romBytes = makeSyntheticNesRom(0x41);
    RB_REQUIRE(
        writeFileAtomic(externalDir / "Adventure.nes", romBytes.data(), romBytes.size()),
        "Write Adventure.nes"
    );
    RB_REQUIRE(writeTextAtomic(externalDir / "readme.txt", "notes"), "Write readme.txt");

    LaunchOptions opts;
    opts.dataDirOverride = dataDir;
    opts.hidden = true;

    TvFrontendApp app;
    std::string err;
    RB_REQUIRE(app.initialize(opts, &err), "Init TvFrontendApp: " + err);

    // Navigate ConsoleLibrary down twice to reach "BROWSE FILES (KITFS)" card (index 6) and open it.
    app.dispatchUiEvent({ UiCommand::Down, 0, true });
    app.dispatchUiEvent({ UiCommand::Down, 0, true });
    app.dispatchUiEvent({ UiCommand::Select, 0, true });
    RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered KitFS FileBrowser from Home");
    RB_REQUIRE(app.browserController() != nullptr, "BrowserController available");

    // Open externalDir and render a frame through KitFS BrowserView + kit2d SpriteBatch.
    RB_REQUIRE(app.browserController()->openPath(externalDir.string()), "Opened externalDir in KitFS");
    app.renderSingleFrame();

    // Find and confirm readme.txt -> unsupported extension stays in browser with banner.
    int readmeIdx = -1;
    int romIdx = -1;
    const auto& rows = app.browserController()->rows();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (rows[static_cast<std::size_t>(i)].label == "readme.txt") readmeIdx = i;
        if (rows[static_cast<std::size_t>(i)].label == "Adventure.nes") romIdx = i;
    }
    RB_REQUIRE(readmeIdx >= 0 && romIdx >= 0, "Both readme.txt and Adventure.nes visible in KitFS");

    app.browserController()->activateFileRow(readmeIdx);
    RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Unsupported file stays in FileBrowser");
    RB_REQUIRE(
        app.statusBanner().find("UNSUPPORTED") != std::string::npos,
        "Unsupported file shows clear banner"
    );

    // Confirm Adventure.nes -> identifies ROM, adds to LibraryIndex, transitions to AssignControllers.
    app.browserController()->activateFileRow(romIdx);
    RB_REQUIRE(
        app.currentScreen() == TvScreen::AssignControllers,
        "Opening .nes ROM in KitFS launches into AssignControllers"
    );
    const auto games = app.libraryIndex().gamesForConsole(ConsoleId::Nes);
    RB_REQUIRE(games.size() == 1 && games[0].title() == "Adventure", "Browsed ROM indexed cleanly");

    app.shutdown();
    std::filesystem::remove_all(root);
}

void testKitfsSetCoreRomsFolderAndRemoteAuthEndToEnd() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ui_kitfs_core_folder";
    std::filesystem::remove_all(root);
    const auto dataDir = root / "data";
    const auto dirA = root / "nes_folder_a";
    const auto dirB = root / "nes_folder_b";
    std::filesystem::create_directories(dirA);
    std::filesystem::create_directories(dirB);

    const auto romA = makeSyntheticNesRom(0x10);
    const auto romB = makeSyntheticNesRom(0x20);
    const auto romC = makeSyntheticNesRom(0x30);
    RB_REQUIRE(writeFileAtomic(dirA / "Alpha.nes", romA.data(), romA.size()), "Write Alpha.nes");
    RB_REQUIRE(writeFileAtomic(dirB / "Beta.nes", romB.data(), romB.size()), "Write Beta.nes");
    RB_REQUIRE(writeFileAtomic(dirB / "Gamma.nes", romC.data(), romC.size()), "Write Gamma.nes");

    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(opts, &err), "Init TvFrontendApp: " + err);

        // Open NES ConsoleGames screen (index 0 on Home)
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleGames, "Entered NES ConsoleGames");

        // With 0 games: row 0 = Browse ROM File, row 1 = Set ROMs Folder (FCEUmm)
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered KitFS folder picker for FCEUmm");
        RB_REQUIRE(
            app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
            "KitFS BrowserController is in SelectDirectory mode"
        );

        // Navigate into dirA, render SelectDirectory UI, confirm row 0 (SelectCurrentDirectory).
        RB_REQUIRE(app.browserController()->openPath(dirA.string()), "Opened dirA in folder picker");
        app.renderSingleFrame();
        RB_REQUIRE(
            app.browserController()->focusedRow() &&
                app.browserController()->focusedRow()->kind ==
                    kitfs::ui::BrowserRow::Kind::SelectCurrentDirectory,
            "Row 0 is SelectCurrentDirectory"
        );
        app.dispatchUiEvent({ UiCommand::Select, 0, true });

        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleGames, "Returned to ConsoleGames after setting folder");
        RB_REQUIRE(
            app.coreStorageConfig().coreRomsFolder("fceumm").value() ==
                kitfs::Uri::fromLocalPath(dirA).toString(false),
            "FCEUmm ROMs folder persisted as dirA"
        );
        RB_REQUIRE(
            app.libraryIndex().gamesForCore(ConsoleId::Nes, "fceumm").size() == 1,
            "dirA scanned 1 game for FCEUmm"
        );

        // Open CoreSettings screen, render it, select FCEUmm row (index 0), and switch folder to dirB!
        app.openCoreSettings(std::nullopt);
        RB_REQUIRE(app.currentScreen() == TvScreen::CoreSettings, "Entered CoreSettings");
        app.renderSingleFrame();
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered folder picker from CoreSettings");
        RB_REQUIRE(app.browserController()->openPath(dirB.string()), "Opened dirB");
        app.dispatchUiEvent({ UiCommand::Start, 0, true }); // Test Start shortcut to confirm folder!

        RB_REQUIRE(app.currentScreen() == TvScreen::CoreSettings, "Returned to CoreSettings");
        RB_REQUIRE(
            app.coreStorageConfig().coreRomsFolder("fceumm").value() ==
                kitfs::Uri::fromLocalPath(dirB).toString(false),
            "FCEUmm ROMs folder updated to dirB"
        );
        RB_REQUIRE(
            app.libraryIndex().gamesForCore(ConsoleId::Nes, "fceumm").size() == 2,
            "dirB replaced scanned games with Beta and Gamma"
        );

        // Test protocol-agnostic remote ROM browse + CredentialsModal auth on mock FTP backend!
        auto mockFtp = std::make_shared<ProtectedMockRemoteFtp>();
        app.fileSystem().registerBackend("ftp", mockFtp);
        RB_REQUIRE(
            app.fileSystem().addMount({
                "nas", "Living Room NAS", "ftp://nas.local/", true, std::nullopt, false, std::nullopt
            }).ok(),
            "Added remote FTP mount"
        );
        app.openFileBrowser(std::nullopt, {});
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Opened global KitFS FileBrowser");

        // Find Living Room NAS row in Sources root and activate -> opens CredentialsModal
        int nasRow = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].mountId == "nas") {
                nasRow = i;
                break;
            }
        }
        RB_REQUIRE(nasRow >= 0, "Remote FTP mount visible in KitFS Sources");
        app.browserController()->activateFileRow(nasRow);
        RB_REQUIRE(
            app.browserController()->focusPane() == kitfs::ui::FocusPane::CredentialsModal,
            "Protected remote mount triggers KitFS CredentialsModal"
        );
        app.renderSingleFrame();

        for (char c : std::string("retro")) app.browserController()->handleTextInput(c);
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Password
        for (char c : std::string("blast")) app.browserController()->handleTextInput(c);
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Save Credentials (ON by default)
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Connect
        app.dispatchUiEvent({ UiCommand::Select, 0, true });

        RB_REQUIRE(
            app.browserController()->focusPane() == kitfs::ui::FocusPane::FileList,
            "Signed in and listed remote FTP root"
        );
        int remoteRomRow = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].label == "RemoteQuest.nes") {
                remoteRomRow = i;
                break;
            }
        }
        RB_REQUIRE(remoteRomRow >= 0, "RemoteQuest.nes listed over FTP");
        app.browserController()->activateFileRow(remoteRomRow);
        RB_REQUIRE(
            app.currentScreen() == TvScreen::AssignControllers,
            "Opening remote FTP ROM transitions cleanly to AssignControllers"
        );

        app.shutdown();
    }

    // Verify FCEUmm's custom ROMs folder (dirB) and indexed games persist across full app restart!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp restarted;
        std::string err;
        RB_REQUIRE(restarted.initialize(opts, &err), "Re-init TvFrontendApp: " + err);
        RB_REQUIRE(
            restarted.coreStorageConfig().coreRomsFolder("fceumm").value() ==
                kitfs::Uri::fromLocalPath(dirB).toString(false),
            "Custom FCEUmm ROMs folder persisted across app restart"
        );
        const auto fceGames = restarted.libraryIndex().gamesForCore(ConsoleId::Nes, "fceumm");
        RB_REQUIRE(fceGames.size() >= 2, "Persisted/rescanned FCEUmm games available after restart");
        restarted.shutdown();
    }

    std::filesystem::remove_all(root);
}

void testKitfsRegisterSmbServerDirectlyFromFileBrowser() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ui_kitfs_smb_register";
    std::filesystem::remove_all(root);
    const auto dataDir = root / "data";

    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(opts, &err), "Init TvFrontendApp: " + err);

        auto mockSmb = std::make_shared<MockSmbServerBackend>();
        app.fileSystem().registerBackend("smb", mockSmb);

        // Open KitFS FileBrowser directly from Home (Browse Files card).
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered FileBrowser from Home");
        RB_REQUIRE(app.browserController()->isAtSourcesRoot(), "FileBrowser starts at Sources root");

        // Find the "+ Add Network / Storage Source" row right inside KitFS Sources and activate it.
        int addRow = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].kind ==
                kitfs::ui::BrowserRow::Kind::AddSourceAction) {
                addRow = i;
                break;
            }
        }
        RB_REQUIRE(addRow >= 0, "AddSourceAction row must appear at KitFS Sources root");

        app.browserController()->activateFileRow(addRow);
        RB_REQUIRE(app.isAddSourceModalOpen(), "Add Source modal opened directly over FileBrowser");
        app.renderSingleFrame();

        // Modal defaults to SMB protocol and focuses Server/Share location field.
        // Type Windows-style SMB path "\\192.168.1.50\Games" to verify backslash normalization.
        for (char ch : std::string("\\\\192.168.1.50\\Games")) app.dispatchTextChar(ch);
        // Down -> Username
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        for (char ch : std::string("nasuser")) app.dispatchTextChar(ch);
        // Down -> Password
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        for (char ch : std::string("naspass")) app.dispatchTextChar(ch);
        // Down -> Domain
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        for (char ch : std::string("WORKGROUP")) app.dispatchTextChar(ch);
        // Down -> Save Login (ON by default)
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        // Down -> Filename Enc (App Default)
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        // Down -> Submit ("ADD & BROWSE") and confirm
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        app.dispatchUiEvent({ UiCommand::Select, 0, true });

        RB_REQUIRE(!app.isAddSourceModalOpen(), "Add Source modal closed after submit");
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Stayed in FileBrowser to browse SMB share");
        RB_REQUIRE(
            !app.browserController()->isAtSourcesRoot() &&
                app.browserController()->currentDirectory().toString(false) == "smb://192.168.1.50/Games",
            "Immediately opened newly registered SMB share in FileBrowser"
        );
        RB_REQUIRE(
            app.coreStorageConfig().customMounts().size() == 1 &&
                app.coreStorageConfig().customMounts()[0].rootUri == "smb://192.168.1.50/Games",
            "Registered SMB mount persisted in CoreStorageConfig"
        );

        // Contra.nes should be listed directly from the SMB share; activate it to launch!
        int romIdx = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].label == "Contra.nes") {
                romIdx = i;
                break;
            }
        }
        RB_REQUIRE(romIdx >= 0, "Contra.nes listed inside registered SMB share");
        app.browserController()->activateFileRow(romIdx);
        RB_REQUIRE(
            app.currentScreen() == TvScreen::AssignControllers,
            "Opening Contra.nes from SMB transitions cleanly to AssignControllers"
        );

        // Also verify setting FCEUmm's ROMs folder from a bare SMB host (share enumeration!)
        app.openCoreRomsFolderPicker("fceumm");
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Opened FCEUmm folder picker");
        RB_REQUIRE(
            app.browserController()->isAtSourcesRoot(),
            "Folder picker starts at Sources root when no custom folder is configured"
        );
        RB_REQUIRE(app.browserController()->openPath("smb://192.168.1.50/"), "Opened bare SMB server root");
        // Rows: [0]=SelectCurrentDirectory, [1]="..", [2]="Games"
        int shareIdx = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].label == "Games") {
                shareIdx = i;
                break;
            }
        }
        RB_REQUIRE(shareIdx >= 0, "Share 'Games' enumerated from bare SMB host");
        app.browserController()->activateFileRow(shareIdx); // Enter /Games
        app.dispatchUiEvent({ UiCommand::Select, 0, true }); // Confirm row 0 (SelectCurrentDirectory)
        RB_REQUIRE(
            app.coreStorageConfig().coreRomsFolder("fceumm").value() == "smb://192.168.1.50/Games",
            "FCEUmm ROMs folder set to SMB share"
        );
        RB_REQUIRE(
            app.libraryIndex().gamesForCore(ConsoleId::Nes, "fceumm").size() == 1,
            "SMB share scanned Contra.nes into FCEUmm library"
        );

        // Add SMB /Games folder to KitFS Favourites -> appears at top of Page 1!
        app.openFileBrowser(std::nullopt, {});
        RB_REQUIRE(app.browserController()->openPath("smb://192.168.1.50/Games"), "Opened SMB /Games");
        app.browserController()->activateAction(kitfs::ui::ActionKind::Favourite);
        app.browserController()->openSourcesRoot();
        RB_REQUIRE(
            !app.browserController()->rows().empty() &&
                app.browserController()->rows()[0].kind == kitfs::ui::BrowserRow::Kind::FavouriteFolder &&
                app.browserController()->rows()[0].label == "Games",
            "Favourited SMB Games folder appears at top of Page 1 in RetroBlast"
        );

        app.shutdown();
    }

    // Verify registered SMB mount, Favourites on Page 1 & FCEUmm SMB ROM folder survive app restart!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp restarted;
        std::string err;
        RB_REQUIRE(restarted.initialize(opts, &err), "Re-init TvFrontendApp: " + err);
        auto mockSmb2 = std::make_shared<MockSmbServerBackend>();
        restarted.fileSystem().registerBackend("smb", mockSmb2);
        restarted.openFileBrowser(std::nullopt, {});
        RB_REQUIRE(
            !restarted.browserController()->rows().empty() &&
                restarted.browserController()->rows()[0].kind == kitfs::ui::BrowserRow::Kind::FavouriteFolder &&
                restarted.browserController()->rows()[0].label == "Games",
            "Favourited SMB Games folder persisted on Page 1 across RetroBlast restart"
        );
        RB_REQUIRE(
            restarted.coreStorageConfig().customMounts().size() == 1 &&
                restarted.coreStorageConfig().customMounts()[0].rootUri == "smb://192.168.1.50/Games",
            "SMB mount persisted across restart"
        );
        RB_REQUIRE(
            restarted.coreStorageConfig().coreRomsFolder("fceumm").value() == "smb://192.168.1.50/Games",
            "SMB core ROMs folder persisted across restart"
        );
        RB_REQUIRE(
            restarted.fileSystem().credentials().hasSavedCredentialsForUri(
                kitfs::Uri::parse("smb://192.168.1.50/Games").value()
            ),
            "SMB credentials persisted in vault across restart"
        );
        RB_REQUIRE(
            restarted.browserController()->openPath("smb://192.168.1.50/Games"),
            "Auto-reconnected to SMB share after restart with zero password prompt"
        );
        restarted.shutdown();
    }

    std::filesystem::remove_all(root);
}

void testKitfsAutoListLanServersAndSaveCredentialsAutoReconnect() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ui_kitfs_lan_discovery";
    std::filesystem::remove_all(root);
    const auto dataDir = root / "data";

    class FakeLanProvider final : public kitfs::DiscoveryProvider {
    public:
        std::string name() const override { return "Bonjour"; }
        std::vector<kitfs::DiscoveredServer> discover(
            const std::vector<kitfs::Protocol>&,
            std::chrono::milliseconds,
            const std::atomic<bool>&
        ) override {
            return {
                kitfs::DiscoveredServer {
                    "disc_arcade_nas", "Arcade NAS", kitfs::Protocol::Smb,
                    "192.168.1.77", "arcade.local", 445, "/", "Bonjour"
                }
            };
        }
    };

    auto mockSmb = std::make_shared<MockSmbServerBackend>();

    // Session 1: Open FileBrowser -> Arcade NAS auto-listed -> sign in with Save Credentials ON!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(opts, &err), "Init TvFrontendApp: " + err);
        app.fileSystem().registerBackend("smb", mockSmb);
        app.fileSystem().discovery().stop();
        app.fileSystem().discovery().setProvider(std::make_shared<FakeLanProvider>());

        app.openFileBrowser(std::nullopt, {});
        app.browserController()->triggerNetworkScan();
        for (int i = 0; i < 60 && app.fileSystem().discovery().isScanning(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        app.browserController()->tick(0.016f);

        int discRow = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            const auto& r = app.browserController()->rows()[static_cast<std::size_t>(i)];
            if (r.kind == kitfs::ui::BrowserRow::Kind::DiscoveredServer && r.label == "Arcade NAS") {
                discRow = i;
                break;
            }
        }
        RB_REQUIRE(discRow >= 0, "Arcade NAS auto-listed in RetroBlast KitFS browser");

        app.browserController()->activateFileRow(discRow);
        RB_REQUIRE(
            app.browserController()->focusPane() == kitfs::ui::FocusPane::CredentialsModal,
            "Credentials modal opened for auto-discovered SMB server"
        );
        RB_REQUIRE(
            app.browserController()->credentialsDialog()->showSaveCredentials &&
                app.browserController()->credentialsDialog()->saveCredentials,
            "Save Credentials checkbox visible and enabled by default"
        );
        app.renderSingleFrame();

        // Enter nasuser / naspass / WORKGROUP, keep Save Credentials ON, submit Connect!
        for (char c : std::string("nasuser")) app.browserController()->handleTextInput(c);
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Password
        for (char c : std::string("naspass")) app.browserController()->handleTextInput(c);
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Domain
        for (char c : std::string("WORKGROUP")) app.browserController()->handleTextInput(c);
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Save Credentials (keep ON)
        app.dispatchUiEvent({ UiCommand::Down, 0, true }); // Connect
        app.dispatchUiEvent({ UiCommand::Select, 0, true });

        RB_REQUIRE(
            app.browserController()->focusPane() == kitfs::ui::FocusPane::FileList &&
                app.browserController()->currentDirectory().toString(false) == "smb://192.168.1.77/",
            "Signed in to auto-discovered Arcade NAS and enumerated shares"
        );
        app.shutdown();
    }

    // Session 2: Restart RetroBlast -> Arcade NAS auto-listed with [SAVED] and opens directly!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app2;
        std::string err;
        RB_REQUIRE(app2.initialize(opts, &err), "Restart TvFrontendApp: " + err);
        app2.fileSystem().registerBackend("smb", mockSmb);
        app2.fileSystem().discovery().stop();
        app2.fileSystem().discovery().setProvider(std::make_shared<FakeLanProvider>());

        app2.openFileBrowser(std::nullopt, {});
        app2.browserController()->triggerNetworkScan();
        for (int i = 0; i < 60 && app2.fileSystem().discovery().isScanning(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        app2.browserController()->tick(0.016f);

        int discRow = -1;
        for (int i = 0; i < static_cast<int>(app2.browserController()->rows().size()); ++i) {
            const auto& r = app2.browserController()->rows()[static_cast<std::size_t>(i)];
            if (r.kind == kitfs::ui::BrowserRow::Kind::DiscoveredServer && r.label == "Arcade NAS") {
                discRow = i;
                break;
            }
        }
        RB_REQUIRE(discRow >= 0, "Arcade NAS auto-listed after restart");
        RB_REQUIRE(
            app2.browserController()->rows()[static_cast<std::size_t>(discRow)].hasSavedCredentials,
            "Arcade NAS shows saved login status after restart"
        );

        app2.browserController()->activateFileRow(discRow);
        RB_REQUIRE(
            app2.browserController()->focusPane() == kitfs::ui::FocusPane::FileList &&
                app2.browserController()->currentDirectory().toString(false) == "smb://192.168.1.77/",
            "Auto-reconnected to discovered SMB server with zero login modal!"
        );
        app2.shutdown();
    }

    std::filesystem::remove_all(root);
}

void testKitfsCyrillicCp1251EncodingAndCoreSettingsPersistence() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ui_cp1251_encoding";
    std::filesystem::remove_all(root);
    const auto dataDir = root / "data";

    class LegacyCp1251FtpBackend final : public kitfs::VfsBackend {
    public:
        LegacyCp1251FtpBackend() {
            // "Танчики.nes" in CP1251: D2 E0 ED F7 E8 EA E8
            rawRomName_ = "\xD2\xE0\xED\xF7\xE8\xEA\xE8.nes";
            romBytes_ = makeSyntheticNesRom(0x99);
        }

        std::string name() const override { return "ftp"; }
        kitfs::BackendCapabilities capabilities() const noexcept override { return {}; }
        bool buffersWritesUntilClose() const noexcept override { return false; }

        kitfs::Result<void> connect(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override {
            return kitfs::Result<void>::success();
        }
        void disconnect(const std::string&) override {}
        bool isConnected(const std::string&) const override { return true; }

        kitfs::Result<std::vector<kitfs::Entry>> list(
            const kitfs::Uri& directory,
            const std::optional<kitfs::Credentials>&
        ) override {
            std::vector<kitfs::Entry> out;
            if (directory.path() == "/" || directory.path() == "/ROMs") {
                kitfs::Entry e;
                e.name = rawRomName_;
                e.uri = directory.withoutCredentials().child(rawRomName_).toString(false);
                e.type = kitfs::EntryType::File;
                e.size = romBytes_.size();
                out.push_back(std::move(e));
            }
            return out;
        }

        kitfs::Result<kitfs::Entry> stat(
            const kitfs::Uri& target,
            const std::optional<kitfs::Credentials>&
        ) override {
            kitfs::Entry e;
            e.name = target.filename();
            e.uri = target.withoutCredentials().toString(false);
            e.type = kitfs::EntryType::File;
            e.size = romBytes_.size();
            return e;
        }

        kitfs::Result<std::unique_ptr<kitfs::InputStream>> openRead(
            const kitfs::Uri& target,
            const std::optional<kitfs::Credentials>&
        ) override {
            if (target.filename() == rawRomName_) {
                return std::unique_ptr<kitfs::InputStream>(new kitfs::MemoryInputStream(romBytes_));
            }
            return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Not found");
        }

        kitfs::Result<std::unique_ptr<kitfs::OutputStream>> openWrite(
            const kitfs::Uri&, kitfs::WriteMode, const std::optional<kitfs::Credentials>&
        ) override {
            return kitfs::Error::make(kitfs::ErrorCode::UnsupportedOperation, "Read-only");
        }
        kitfs::Result<void> mkdir(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override {
            return kitfs::Result<void>::success();
        }
        kitfs::Result<void> remove(const kitfs::Uri&, bool, const std::optional<kitfs::Credentials>&) override {
            return kitfs::Result<void>::success();
        }
        kitfs::Result<void> rename(
            const kitfs::Uri&, const kitfs::Uri&, const std::optional<kitfs::Credentials>&
        ) override {
            return kitfs::Result<void>::success();
        }

    private:
        std::string rawRomName_;
        std::vector<std::uint8_t> romBytes_;
    };

    auto legacyFtp = std::make_shared<LegacyCp1251FtpBackend>();

    // Session 1: Change encoding in Core Settings to CP1251 -> browse & launch CP1251 Cyrillic ROM!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(opts, &err), "Init TvFrontendApp: " + err);
        app.fileSystem().registerBackend("ftp", legacyFtp);

        app.openCoreSettings(std::nullopt);
        // Move down from Row 0 (FCEUmm) to Row 1 (DEFAULT FILENAME ENCODING) and press Right -> UTF-8, Right -> CP1251
        app.dispatchUiEvent({ UiCommand::Down, 0, true });
        app.dispatchUiEvent({ UiCommand::Right, 0, true }); // UTF-8
        app.dispatchUiEvent({ UiCommand::Right, 0, true }); // CP1251
        app.renderSingleFrame();

        RB_REQUIRE(app.filenameEncoding() == kitfs::TextEncoding::Cp1251, "CoreSettings switched encoding to CP1251");
        RB_REQUIRE(
            app.fileSystem().fallbackFilenameEncoding() == kitfs::TextEncoding::Cp1251,
            "KitFS fallback filename encoding updated to CP1251"
        );

        app.openFileBrowser(std::nullopt, {});
        RB_REQUIRE(app.browserController()->openPath("ftp://legacy.lan/ROMs"), "Opened legacy FTP ROMs folder");
        app.renderSingleFrame();

        int romIdx = -1;
        for (int i = 0; i < static_cast<int>(app.browserController()->rows().size()); ++i) {
            if (app.browserController()->rows()[static_cast<std::size_t>(i)].label == "Танчики.nes") {
                romIdx = i;
                break;
            }
        }
        RB_REQUIRE(romIdx >= 0, "CP1251 Cyrillic ROM decoded as UTF-8 'Танчики.nes'");

        app.browserController()->activateFileRow(romIdx);
        RB_REQUIRE(
            app.currentScreen() == TvScreen::AssignControllers,
            "Opened CP1251 Cyrillic ROM cleanly via raw wire URI"
        );
        const auto games = app.libraryIndex().gamesForConsole(ConsoleId::Nes);
        RB_REQUIRE(games.size() == 1 && games[0].title() == "Танчики", "Library stored clean UTF-8 Cyrillic title");
        app.shutdown();
    }

    // Session 2: Restart RetroBlast -> persisted CP1251 encoding passed into KitFS on init!
    {
        LaunchOptions opts;
        opts.dataDirOverride = dataDir;
        opts.hidden = true;

        TvFrontendApp app2;
        std::string err;
        RB_REQUIRE(app2.initialize(opts, &err), "Restart TvFrontendApp: " + err);
        RB_REQUIRE(app2.filenameEncoding() == kitfs::TextEncoding::Cp1251, "RetroBlast persisted CP1251 encoding");
        RB_REQUIRE(
            app2.fileSystem().fallbackFilenameEncoding() == kitfs::TextEncoding::Cp1251,
            "KitFS initialized with persisted CP1251 encoding"
        );
        app2.shutdown();
    }

    std::filesystem::remove_all(root);
}

void runAll() {
    testFocusGraphNavigation();
    testGameGenieKeyboardInput();
    testHeadlessAppWithKit2dExternalBackend();
    testKitfsBrowseAndLaunchRomEndToEnd();
    testKitfsSetCoreRomsFolderAndRemoteAuthEndToEnd();
    testKitfsRegisterSmbServerDirectlyFromFileBrowser();
    testKitfsAutoListLanServersAndSaveCredentialsAutoReconnect();
    testKitfsCyrillicCp1251EncodingAndCoreSettingsPersistence();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("FrontendUiTests", &runAll);
}
