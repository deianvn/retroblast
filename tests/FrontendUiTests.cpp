#include "TestHarness.hpp"
#include "retroblast/input/MenuShortcutCapture.hpp"
#include "ZipTestHelpers.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/frontend/FocusGraph.hpp"
#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/kitfs.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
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
    int readCount {0};
    void addFile(std::string path, std::vector<std::uint8_t> bytes) { files_[std::move(path)] = std::move(bytes); }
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
        ++readCount;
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

    // Console-only Home -> NES -> ROMs -> Browse for ROM file.
    for (int i = 0; i < 3; ++i) app.dispatchUiEvent({ UiCommand::Select, 0, true });
    RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered KitFS FileBrowser through ROMs");
    RB_REQUIRE(app.browserController() != nullptr, "BrowserController available");

    // Open externalDir and render a frame through KitFS BrowserView + kit2d SpriteBatch.
    RB_REQUIRE(app.browserController()->openPath(externalDir.string()), "Opened externalDir in KitFS");
    app.renderSingleFrame();

    // The console ROM filter hides unrelated files before selection.
    int readmeIdx = -1;
    int romIdx = -1;
    const auto& rows = app.browserController()->rows();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (rows[static_cast<std::size_t>(i)].label == "readme.txt") readmeIdx = i;
        if (rows[static_cast<std::size_t>(i)].label == "Adventure.nes") romIdx = i;
    }
    RB_REQUIRE(readmeIdx < 0 && romIdx >= 0, "ROM filter shows Adventure.nes and hides readme.txt");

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

        // Open NES menu, then ROMs.
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleMenu, "Entered NES menu");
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

        // Console-only Home -> NES -> ROMs -> Browse for ROM file.
        for (int i = 0; i < 3; ++i) app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser, "Entered FileBrowser through ROMs");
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
        // Filename encoding follows all registered core folder rows.
        for (std::size_t i = 0; i < app.coreRegistry().registeredConsoles().size(); ++i)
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

void testConsoleMenusPagingAndController() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_console_menus";
    std::filesystem::remove_all(root);
    const auto romDir = root / "roms";
    std::filesystem::create_directories(romDir);
    for (int i = 0; i < 27; ++i) {
        const auto bytes = makeSyntheticNesRom(static_cast<std::uint8_t>(i));
        RB_REQUIRE(writeFileAtomic(romDir / ("Game" + std::to_string(i) + ".nes"), bytes.data(), bytes.size()), "Write ROM");
    }
    LaunchOptions opts;
    opts.dataDirOverride = root / "data";
    opts.hidden = true;
    opts.headlessFrames = 1;
    TvFrontendApp app;
    std::string err;
    RB_REQUIRE(app.initialize(opts, &err), "Initialize menus: " + err);
    auto send = [&](UiCommand cmd) { app.dispatchUiEvent({cmd, 0, true}); };
    send(UiCommand::Right);
    send(UiCommand::Left);
    send(UiCommand::Menu);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Home only exposes vertical console navigation");
    send(UiCommand::Down);
    send(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Snes,
        "Down from NES opens SNES");
    send(UiCommand::Back);
    send(UiCommand::Down);
    send(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Genesis,
        "SEGA follows SNES in the vertical list");
    send(UiCommand::Back);
    for (int i = 0; i < 7; ++i) send(UiCommand::Down);
    // Eight consoles and a separated navigation entry wrap back to NES.
    RB_REQUIRE(app.setCoreRomsFolderAndScan("fceumm", romDir.string(), &err), "Set source: " + err);
    send(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleMenu, "Console opens submenu");
    RB_REQUIRE(app.emulationHost().state() == retroblast::host::HostState::CoreLoaded, "Console automatically loads core");
    app.renderSingleFrame();
    send(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleGames, "ROMS opens full list");
    send(UiCommand::Right);
    RB_REQUIRE(app.focusedGameIndex() == 7, "Right selects next page");
    send(UiCommand::Right);
    RB_REQUIRE(app.focusedGameIndex() == 14, "Second Right selects third page");
    send(UiCommand::Left);
    RB_REQUIRE(app.focusedGameIndex() == 7, "Left selects previous page");
    send(UiCommand::Left);
    int windowCount = 0;
    auto** windows = SDL_GetWindows(&windowCount);
    RB_REQUIRE(windows && windowCount == 1, "One frontend window available");
    auto* window = windows[0];
    SDL_free(windows);
    RB_REQUIRE(SDL_SetWindowSize(window, 1920, 1080), "Resize frontend to 1080p");
    app.renderSingleFrame();
    send(UiCommand::Right);
    RB_REQUIRE(app.focusedGameIndex() == 12, "1080p uses twelve larger rows instead of a fixed page limit");
    RB_REQUIRE(SDL_SetWindowSize(window, 1280, 720), "Restore frontend to 720p");

    app.renderSingleFrame();
    send(UiCommand::Menu);
    RB_REQUIRE(app.currentScreen() == TvScreen::FileBrowser && app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
        "ROMs source directory shortcut opens picker");
    send(UiCommand::Back);
    // Browser Back may navigate to its parent; return through the selected directory action instead.
    RB_REQUIRE(app.browserController()->openPath(romDir.string()), "Open source");
    send(UiCommand::Start);
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleGames, "Source picker returns to ROMs");
    send(UiCommand::Back);
    send(UiCommand::Down); // Configure Controller follows ROMs; cheats are in-game only.
    const auto layout = retroblast::storage::StorageLayout::fromSingleRoot(opts.dataDirOverride);
    retroblast::input::DeviceIdentity pad;
    pad.runtimeId = 101;
    pad.controllerTypeKey = "test_pad";
    pad.individualDeviceKey = "pad1";
    pad.baseName = "Test Pad";
    app.deviceRegistry().registerDevice(pad);
    pad.runtimeId = 202;
    pad.individualDeviceKey = "pad2";
    app.deviceRegistry().registerDevice(pad);
    app.dispatchUiEvent({UiCommand::Select, 202, false});
    RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Controller opens the two-section configuration page");
    app.renderSingleFrame();
    app.dispatchUiEvent({UiCommand::Right, 202, false}); // Yes
    app.dispatchUiEvent({UiCommand::Select, 101, false});
    RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Other pad cannot start target mapping");
    app.dispatchUiEvent({UiCommand::Select, 202, false});
    RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().totalSteps() == 4 && app.mappingWizard().section() == retroblast::input::MappingSection::Analog,
        "The lower section configures only stick directions");
    RB_REQUIRE(app.mappingWizard().targetDevice().runtimeId == 202, "Configures the entering pad, not first pad");
    app.renderSingleFrame();
    send(UiCommand::Back); // Cancel stick mapping and keep the same setup page.
    app.dispatchUiEvent({UiCommand::Up, 202, false}); // Buttons section.
    app.dispatchUiEvent({UiCommand::Select, 202, false});
    RB_REQUIRE(app.mappingWizard().totalSteps() == 10 && !app.mappingWizard().workingProfile().analogDpadEnabled,
        "The upper section configures only buttons");
    send(UiCommand::Back); // Cancel buttons.
    send(UiCommand::Back); // Return to console menu.
    send(UiCommand::Down); // Video
    send(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::VideoSettings, "Video opens core options");
    send(UiCommand::Right); // 4:3 aspect
    send(UiCommand::Down);
    send(UiCommand::Right); // Integer scaling
    send(UiCommand::Down);
    send(UiCommand::Right); // Linear filter
    app.renderSingleFrame();
    std::string saved;
    RB_REQUIRE(readFileText(layout.profilesDir() / "video_fceumm.rbcfg", saved), "Video settings persisted");
    RB_REQUIRE(saved.find("\"_frontend.aspect\" \"1\"") != std::string::npos &&
        saved.find("\"_frontend.linear\" \"1\"") != std::string::npos, "Display settings saved per core");
    app.shutdown();
    TvFrontendApp restarted;
    RB_REQUIRE(restarted.initialize(opts, &err), "Restart after saving video");
    restarted.dispatchUiEvent({UiCommand::Select, 0, true});
    for (int i = 0; i < 2; ++i) restarted.dispatchUiEvent({UiCommand::Down, 0, true});
    restarted.dispatchUiEvent({UiCommand::Select, 0, true});
    RB_REQUIRE(restarted.currentScreen() == TvScreen::VideoSettings, "Reopen saved video settings");
    restarted.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(readFileText(layout.profilesDir() / "video_fceumm.rbcfg", saved), "Read video after restart");
    RB_REQUIRE(saved.find("\"_frontend.aspect\" \"2\"") != std::string::npos &&
        saved.find("\"_frontend.linear\" \"1\"") != std::string::npos,
        "Saved aspect and filtering restored before editing after restart");
    restarted.shutdown();
    std::filesystem::remove_all(root);
}

void testSdlStickClicksForRawAndPartiallyMappedControllers() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    retroblast::platform::TvPlatform platform;
    retroblast::platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize controller platform: " + error);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    auto exercise = [&](const char* name, bool mapped, bool includeClicks) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
        desc.name = name;
        desc.nbuttons = 16;
        desc.naxes = 4;
        desc.nhats = 1;
        const auto id = SDL_AttachVirtualJoystick(&desc);
        RB_REQUIRE(id != 0, "Attach virtual controller");
        if (mapped) {
            char guid[33];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
            std::string mapping = std::string(guid) + "," + name + ",a:b1,b:b2,x:b0,y:b3,back:b6,start:b7,leftx:a0,lefty:a1,rightx:a2,righty:a3,";
            if (includeClicks) mapping += "leftstick:b8,rightstick:b9,";
            RB_REQUIRE(SDL_AddGamepadMapping(mapping.c_str()) >= 0, "Install virtual gamepad mapping");
        }
        platform.pollEvents(devices);
        RB_REQUIRE(devices.isConnected(id), "Virtual controller discovered");
        auto* joystick = SDL_OpenJoystick(id);
        RB_REQUIRE(joystick != nullptr, "Open virtual joystick");
        NesAdapter nes;
        MappingWizard wizard;
        wizard.begin(nes, *devices.findIdentity(id), MappingProfile::createDefaultForConsole(ConsoleId::Nes));
        auto feed = [&]() {
            SDL_UpdateJoysticks();
            const auto frame = platform.pollEvents(devices);
            for (const auto& event : frame.wizardEvents) wizard.handleEvent(event);
            if (wizard.state() == WizardState::HoldingInput) wizard.tick(MappingWizard::Clock::now() + std::chrono::seconds(2));
            return frame;
        };
        wizard.retestAction(ActionId::Select);
        RB_REQUIRE(SDL_SetJoystickVirtualAxis(joystick, 0, 25000), "Move stick while clicking");
        feed();
        RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Stick motion does not steal Select capture");
        RB_REQUIRE(SDL_SetJoystickVirtualButton(joystick, 8, true), "Press left stick click");
        const auto pressed = feed();
        RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "L3 click reaches wizard: " + std::string(name));
        const auto expectedL3 = mapped && includeClicks ? PhysicalControl::fromButton(PhysicalButton::LeftStick) : PhysicalControl::fromRawButton(8);
        RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::Select) == expectedL3, "Distinct L3 identity is captured");
        const auto eventsForClick = std::count_if(pressed.wizardEvents.begin(), pressed.wizardEvents.end(),
            [&](const auto& event) { return event.pressed && event.control == expectedL3; });
        RB_REQUIRE(eventsForClick == 1, "Mapped click is delivered once, without raw duplication");
        SDL_SetJoystickVirtualButton(joystick, 8, false);
        feed();
        RB_REQUIRE(wizard.currentAction()->id == ActionId::Start, "L3 release advances to Start");
        SDL_SetJoystickVirtualButton(joystick, 9, true);
        feed();
        SDL_SetJoystickVirtualButton(joystick, 9, false);
        feed();
        const auto expectedR3 = mapped && includeClicks ? PhysicalControl::fromButton(PhysicalButton::RightStick) : PhysicalControl::fromRawButton(9);
        RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::Start) == expectedR3 &&
            wizard.workingProfile().bindingFor(ActionId::Select) == expectedL3,
            "R3 Start and L3 Select coexist without raw button alias conflicts");
        // Arbitrary extra HID buttons must be capturable too, including buttons past the old 12-button limit.
        wizard.retestAction(ActionId::B);
        SDL_SetJoystickVirtualButton(joystick, 15, true);
        feed();
        SDL_SetJoystickVirtualButton(joystick, 15, false);
        feed();
        RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::B) == PhysicalControl::fromRawButton(15),
            "Extra raw button is captured even on a partially mapped gamepad");
        // Saved navigation must route stick clicks and suppress the old default OK button.
        platform.setNavigationResolver([=](DeviceRuntimeId source, PhysicalButton button) -> std::optional<UiCommand> {
            if (source != id) return std::nullopt;
            if (button == expectedL3.button) return UiCommand::Select;
            if (button == expectedR3.button) return UiCommand::Back;
            return UiCommand::None;
        });
        SDL_SetJoystickVirtualButton(joystick, 8, true);
        auto navigation = feed();
        RB_REQUIRE(std::any_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Select; }),
            "Configured L3/raw button routes frontend OK");
        SDL_SetJoystickVirtualButton(joystick, 8, false);
        feed();
        SDL_SetJoystickVirtualButton(joystick, 9, true);
        navigation = feed();
        RB_REQUIRE(std::any_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Back; }),
            "Configured R3/raw button routes frontend Back");
        SDL_SetJoystickVirtualButton(joystick, 9, false);
        feed();
        SDL_SetJoystickVirtualButton(joystick, 1, true);
        navigation = feed();
        RB_REQUIRE(std::none_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Select; }),
            "Old default OK button stops navigating after reconfiguration");
        SDL_SetJoystickVirtualButton(joystick, 1, false);
        feed();
        SDL_CloseJoystick(joystick);
        SDL_DetachVirtualJoystick(id);
        platform.pollEvents(devices);
    };
    exercise("RetroBlast Raw Click Pad", false, false);
    exercise("RetroBlast Partial Click Pad", true, false);
    exercise("RetroBlast Full Click Pad", true, true);
    platform.shutdown();
}

void testStandalonePauseMenuRollingHistoryAndInGameCheats() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_pause_history";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto rom = makeSyntheticNesRom(0x71);
    RB_REQUIRE(writeFileAtomic(root / "History.nes", rom.data(), rom.size()), "Write history ROM");
    LaunchOptions options;
    options.dataDirOverride = root / "data";
    options.initialRomPath = root / "History.nes";
    options.hidden = true;
    options.headlessFrames = 1;
    const auto layout = retroblast::storage::StorageLayout::fromSingleRoot(options.dataDirOverride);
    retroblast::storage::SaveManager saves(layout);
    std::string gameId;
    {
        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(options, &err), "Launch history game: " + err);
        auto send = [&](UiCommand cmd) { app.dispatchUiEvent({cmd, 0, true}); };
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Start game directly");
        gameId = app.libraryIndex().gamesForConsole(ConsoleId::Nes)[0].identity.gameId;
        retroblast::input::DeviceIdentity pad;
        pad.runtimeId = 601;
        pad.controllerTypeKey = "hotplug_pad";
        pad.individualDeviceKey = "hotplug_unique";
        pad.baseName = "New Gamepad";
        app.dispatchDeviceConnected(pad);
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup &&
            app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "New controller immediately pauses game for navigation setup");
        auto secondPad = pad;
        secondPad.runtimeId = 602;
        secondPad.individualDeviceKey = "second_hotplug_unique";
        app.dispatchDeviceConnected(secondPad);
        const auto pausedAt = app.emulationHost().emulatedFrameCount();
        for (auto button : {retroblast::input::PhysicalButton::LeftStick, retroblast::input::PhysicalButton::RightStick, retroblast::input::PhysicalButton::Touchpad}) {
            app.dispatchControllerEvent({601, retroblast::input::PhysicalControl::fromButton(button), true, 1});
            app.updateControllerMapping(retroblast::input::MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({601, retroblast::input::PhysicalControl::fromButton(button), false, 0});
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup && app.emulationHost().emulatedFrameCount() == pausedAt,
            "Queued controllers each complete navigation while the game stays paused");
        for (auto button : {retroblast::input::PhysicalButton::South, retroblast::input::PhysicalButton::East, retroblast::input::PhysicalButton::Guide}) {
            app.dispatchControllerEvent({602, retroblast::input::PhysicalControl::fromButton(button), true, 1});
            app.updateControllerMapping(retroblast::input::MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({602, retroblast::input::PhysicalControl::fromButton(button), false, 0});
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers &&
            app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "Finishing navigation opens player-side selection with gameplay paused");
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Left, 601, false}); // First pad chooses Player 1.
        app.dispatchUiEvent({UiCommand::Right, 602, false}); // Second pad chooses Player 2.
        app.dispatchUiEvent({UiCommand::Select, 601, false});
        RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu && app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "Player selection returns to pause dialog and does not auto-resume");
        RB_REQUIRE(app.emulationHost().emulatedFrameCount() == pausedAt &&
            retroblast::storage::ProfileStore(layout).loadPortPreferences(ConsoleId::Nes, gameId).size() == 2,
            "Player sides persist without running any frames during the setup sequence");
        send(UiCommand::Select); // Explicit Resume.
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Resume starts gameplay after controller setup");
        send(UiCommand::Menu);
        send(UiCommand::Down); // Save.
        for (int i = 0; i < 25; ++i) send(UiCommand::Select);
        auto history = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        RB_REQUIRE(history.size() == 20 && history.front().slotIndex == 24 && history.back().slotIndex == 5,
            "Save action always appends and rotates at default twenty");
        app.renderSingleFrame();
        send(UiCommand::Down); // Load.
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::LoadHistory, "Load opens a history list");
        app.renderSingleFrame();
        send(UiCommand::Down); // Previous save, not latest.
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Load a previous save and return directly to game");
        history = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        RB_REQUIRE(history.size() == 20 && history.front().slotIndex == 25,
            "Loading appends a checkpoint of current progress and rotates history");
        send(UiCommand::Menu);
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Pause Back always resumes directly, independent of parent menus");
        send(UiCommand::Menu);
        for (int i = 0; i < 3; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Reset immediately after Load.
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && app.statusBanner() == "GAME RESET" &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 20,
            "Fourth entry resets and resumes while preserving save history");
        send(UiCommand::Menu);
        for (int i = 0; i < 5; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Close.
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary && app.emulationHost().state() == retroblast::host::HostState::Idle,
            "Sixth in-game entry closes the emulator session");
        send(UiCommand::Select); // NES.
        for (int i = 0; i < 3; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Settings.
        RB_REQUIRE(app.currentScreen() == TvScreen::EmulatorSettings, "Per-emulator settings available outside game");
        for (int i = 0; i < 19; ++i) send(UiCommand::Left);
        RB_REQUIRE(app.emulatorSettings().saveLimit(ConsoleId::Nes) == 1 && app.emulatorSettings().saveLimit(ConsoleId::Snes) == 20,
            "Save count configured independently for each emulator");
        RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 1, "Lowering limit immediately rotates existing history");
        app.renderSingleFrame();
        app.shutdown();
    }
    {
        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(options, &err), "Restart with saved limit: " + err);
        auto send = [&](UiCommand cmd) { app.dispatchUiEvent({cmd, 0, true}); };
        RB_REQUIRE(app.emulatorSettings().saveLimit(ConsoleId::Nes) == 1, "Save limit survives app restart");
        const int before = saves.listSaveStateSlots(ConsoleId::Nes, gameId)[0].slotIndex;
        send(UiCommand::Menu);
        send(UiCommand::Down);
        send(UiCommand::Down);
        send(UiCommand::Select);
        send(UiCommand::Select); // Load the only save; its file is rotated out by the checkpoint.
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 1 &&
            !std::filesystem::exists(saves.saveStatePath(ConsoleId::Nes, gameId, before)),
            "Limit-one loading keeps the selected state in memory before rotating its file");
        auto history = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        auto incompatible = *saves.readSaveState(ConsoleId::Nes, gameId, history[0].slotIndex, "", "");
        incompatible.metadata.slotIndex += 1;
        incompatible.metadata.coreId = "other_core";
        RB_REQUIRE(saves.writeSaveState(ConsoleId::Nes, incompatible), "Write incompatible save fixture");
        send(UiCommand::Menu);
        send(UiCommand::Down);
        send(UiCommand::Down);
        send(UiCommand::Select);
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::LoadHistory && app.statusBanner().find("incompatible") != std::string::npos &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 2,
            "Incompatible states are rejected before creating a checkpoint or deleting history");
        send(UiCommand::Back); // Pause menu.
        send(UiCommand::Back); // Game.
        send(UiCommand::Menu);
        for (int i = 0; i < 4; ++i) send(UiCommand::Down);
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::Cheats, "Fifth in-game entry opens cheats for active game");
        send(UiCommand::Select);
        for (char c : std::string("oztllx")) app.dispatchTextChar(c);
        send(UiCommand::Down);
        for (int i = 0; i < 8; ++i) send(UiCommand::Right);
        send(UiCommand::Select);
        for (char c : std::string("AATLGZ")) app.dispatchTextChar(c);
        send(UiCommand::Select);
        const auto groups = retroblast::storage::CheatStore(layout).loadGameCheats(ConsoleId::Nes, gameId);
        RB_REQUIRE(groups.size() == 1 && groups[0].codes.size() == 2 && groups[0].enabled,
            "Composite cheats remain supported in the in-game menu");
        send(UiCommand::Start);
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu, "Cheats returns to in-game menu");
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Back resumes after nested Cheats screen");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testAutomaticAndManualNavigationSetup() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_navigation_setup";
    std::filesystem::remove_all(root);
    LaunchOptions options;
    options.dataDirOverride = root;
    options.hidden = true;
    options.headlessFrames = 1;
    DeviceIdentity first;
    first.runtimeId = 501;
    first.controllerTypeKey = "navigation_pad";
    first.individualDeviceKey = "first_pad";
    first.baseName = "Navigation Pad";
    auto second = first;
    second.runtimeId = 502;
    second.individualDeviceKey = "second_pad";
    retroblast::storage::ProfileStore store(retroblast::storage::StorageLayout::fromSingleRoot(root));
    {
        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(options, &err), "Initialize navigation app: " + err);
        app.dispatchDeviceConnected(first);
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup, "Unknown controller immediately opens navigation configuration");
        app.renderSingleFrame();
        app.dispatchDeviceConnected(second);
        auto tap = [&](DeviceRuntimeId id, PhysicalButton button) {
            app.dispatchControllerEvent({id, PhysicalControl::fromButton(button), true, 1});
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({id, PhysicalControl::fromButton(button), false, 0});
        };
        tap(502, PhysicalButton::South);
        RB_REQUIRE(store.loadNavigationProfiles().empty(), "Other controller cannot capture first controller navigation");
        tap(501, PhysicalButton::LeftStick);
        tap(501, PhysicalButton::LeftStick);
        RB_REQUIRE(store.loadNavigationProfiles().empty(), "OK and Back must be different buttons");
        tap(501, PhysicalButton::RightStick);
        RB_REQUIRE(store.loadNavigationProfiles().empty(), "Navigation waits for menu hotkey after OK and Back");
        tap(501, PhysicalButton::Touchpad);
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup && store.loadNavigationProfiles().size() == 1,
            "Second new controller is configured next without overwriting first");
        tap(502, PhysicalButton::South);
        tap(502, PhysicalButton::East);
        tap(502, PhysicalButton::Guide);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary && store.loadNavigationProfiles().size() == 2 && store.loadProfiles().empty(),
            "Navigation setup finishes independently of emulator/game mappings");
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Up, 501, false}); // Bottom separated navigation entry.
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup, "Parent menu exposes Reconfigure Navigation below consoles");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(store.loadNavigationProfiles()[0].ok == PhysicalButton::LeftStick, "Cancel preserves previous navigation");
        app.dispatchUiEvent({UiCommand::Select, 501, false}); // Reconfigure again.
        tap(501, PhysicalButton::LeftStick);
        tap(501, PhysicalButton::RightStick);
        app.dispatchControllerInputBatch({{501, PhysicalControl::fromButton(PhysicalButton::Back), true, 1},
            {501, PhysicalControl::fromButton(PhysicalButton::Start), true, 1}}, {{UiCommand::Back, 501, false}, {UiCommand::Start, 501, false}});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.renderSingleFrame();
        app.dispatchControllerEvent({501, PhysicalControl::fromButton(PhysicalButton::Back), false, 0});
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup && store.loadNavigationProfiles()[0].menuShortcut ==
            std::vector<PhysicalButton>({PhysicalButton::Touchpad}), "Hotkey capture waits for every button to release and consumes menu actions");
        app.dispatchControllerEvent({501, PhysicalControl::fromButton(PhysicalButton::Start), false, 0});
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary && store.loadNavigationProfiles()[0].menuShortcut ==
            std::vector<PhysicalButton>({PhysicalButton::Back, PhysicalButton::Start}), "Record combination directly in navigation without a type selector");

        app.dispatchUiEvent({UiCommand::Down, 501, false}); // Bottom navigation entry wraps to NES.
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        app.dispatchUiEvent({UiCommand::Down, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false}); // No optional stick.
        RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard, "Configure gameplay after setting a navigation hotkey combination");
        tap(501, PhysicalButton::LeftStick);
        tap(501, PhysicalButton::RightStick);
        RB_REQUIRE(app.mappingWizard().currentStepIndex() == 2, "OK and Back can also be mapped to gameplay actions");
        tap(501, PhysicalButton::Back);
        tap(501, PhysicalButton::Start);
        tap(501, PhysicalButton::Guide);
        RB_REQUIRE(app.mappingWizard().currentStepIndex() == 5 && app.mappingWizard().workingProfile().bindingFor(ActionId::DPadLeft) ==
            PhysicalControl::fromButton(PhysicalButton::Back),
            "Combination members and the replaced default Guide hotkey remain available individually");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        app.dispatchDeviceDisconnected(501);
        first.runtimeId = 550;
        app.dispatchDeviceConnected(first);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Known controller reconnects with saved navigation");
        app.shutdown();
    }
    {
        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(options, &err), "Restart navigation app: " + err);
        app.dispatchDeviceConnected(first);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Navigation configuration survives app restart");
        RB_REQUIRE(store.loadNavigationProfiles()[0].menuShortcut == std::vector<PhysicalButton>({PhysicalButton::Back, PhysicalButton::Start}),
            "Navigation hotkey survives restart independently of gameplay mappings");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testPs4TouchpadClickMenuShortcut() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    retroblast::platform::TvPlatform platform;
    retroblast::platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize touchpad test: " + error);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    desc.name = "RetroBlast PS4 Touchpad Test";
    desc.nbuttons = 16;
    const auto id = SDL_AttachVirtualJoystick(&desc);
    RB_REQUIRE(id != 0, "Attach virtual PS4-style controller");
    char guid[33];
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
    const std::string mapping = std::string(guid) + ",RetroBlast PS4 Touchpad Test,a:b0,b:b1,start:b7,touchpad:b14,";
    RB_REQUIRE(SDL_AddGamepadMapping(mapping.c_str()) >= 0, "Map dedicated SDL touchpad button");
    platform.pollEvents(devices);
    auto* joystick = SDL_OpenJoystick(id);
    RB_REQUIRE(joystick != nullptr && devices.isConnected(id), "Discover touchpad-capable controller");
    MenuShortcutCapture capture;
    capture.begin(id, false, devices.stateOf(id));
    auto poll = [&]() {
        SDL_UpdateJoysticks();
        const auto frame = platform.pollEvents(devices);
        for (const auto& event : frame.wizardEvents) capture.handleEvent(event);
        return frame;
    };
    SDL_Event finger {};
    finger.type = SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN;
    finger.gtouchpad.which = id;
    finger.gtouchpad.pressure = 1.0f;
    RB_REQUIRE(SDL_PushEvent(&finger), "Deliver finger contact without clicking");
    poll();
    RB_REQUIRE(capture.active() && capture.buttons().empty(), "Finger contact alone does not trigger a button shortcut");
    RB_REQUIRE(SDL_SetJoystickVirtualButton(joystick, 14, true), "Press touchpad click");
    const auto press = poll();
    const auto touchpad = PhysicalControl::fromButton(PhysicalButton::Touchpad);
    RB_REQUIRE(std::count_if(press.wizardEvents.begin(), press.wizardEvents.end(), [&](const auto& event) {
        return event.pressed && event.control == touchpad;
    }) == 1, "Touchpad click is delivered once under its dedicated identity");
    RB_REQUIRE(capture.active() && !capture.completed(), "Wait for touchpad release before saving shortcut");
    SDL_SetJoystickVirtualButton(joystick, 14, false);
    poll();
    RB_REQUIRE(capture.completed() && capture.buttons() == std::vector<PhysicalButton>({PhysicalButton::Touchpad}),
        "Record touchpad click as a single-button menu shortcut");
    RB_REQUIRE(touchpad.displayLabel("dualshock4") == "Touchpad" && PhysicalControl::fromKey(touchpad.toKey()) == touchpad,
        "Touchpad label and persisted identity are correct");
    const auto root = std::filesystem::temp_directory_path() / "retroblast_touchpad_shortcut";
    std::filesystem::remove_all(root);
    const auto layout = retroblast::storage::StorageLayout::fromSingleRoot(root);
    retroblast::storage::ProfileStore store(layout);
    const auto device = *devices.findIdentity(id);
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::Nes, device.controllerTypeKey);
    profile.individualDeviceKey = device.individualDeviceKey;
    profile.menuShortcut = capture.buttons();
    RB_REQUIRE(store.saveProfiles({profile}), "Persist touchpad shortcut");
    ProfileStoreMemory profiles;
    profiles.replaceAll(store.loadProfiles());
    RB_REQUIRE(profiles.allProfiles().size() == 1 && profiles.allProfiles()[0].menuShortcut == profile.menuShortcut,
        "Touchpad shortcut survives profile reload");
    PortAssigner assigner;
    assigner.configure(1, false, devices.connectedDevices());
    assigner.assignToPort(id, 0);
    NesAdapter nes;
    InputRouter router;
    router.configureSession(nes, "touchpad_game");
    SDL_SetJoystickVirtualButton(joystick, 14, true);
    poll();
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Persisted touchpad shortcut opens in-game menu");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Holding touchpad does not repeatedly trigger menu");
    SDL_SetJoystickVirtualButton(joystick, 14, false);
    poll();
    SDL_CloseJoystick(joystick);
    SDL_DetachVirtualJoystick(id);
    platform.pollEvents(devices);
    platform.shutdown();
    std::filesystem::remove_all(root);
}

void testSdlAnalogStickCenterRelease() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    retroblast::platform::TvPlatform platform;
    retroblast::platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize analog release test: " + error);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    for (bool mapped : {false, true}) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
        desc.name = mapped ? "RetroBlast Mapped Analog Release" : "RetroBlast Raw Analog Release";
        desc.naxes = 4;
        desc.nbuttons = 2;
        const auto id = SDL_AttachVirtualJoystick(&desc);
        RB_REQUIRE(id != 0, "Attach analog test controller");
        if (mapped) {
            char guid[33];
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
            const std::string mapping = std::string(guid) + ",RetroBlast Mapped Analog Release,a:b0,b:b1,leftx:a0,lefty:a1,rightx:a2,righty:a3,";
            RB_REQUIRE(SDL_AddGamepadMapping(mapping.c_str()) >= 0, "Map analog controller");
        }
        platform.pollEvents(devices);
        auto* joystick = SDL_OpenJoystick(id);
        RB_REQUIRE(joystick && devices.isConnected(id), "Discover analog controller");
        NesAdapter nes;
        MappingWizard wizard;
        wizard.begin(nes, *devices.findIdentity(id), MappingProfile::createDefaultForConsole(ConsoleId::Nes), false, true);
        for (int step = 0; step < 8; ++step) RB_REQUIRE(wizard.skipCurrent(), "Keep digital buttons before analog steps");
        auto move = [&](int axis, Sint16 value) {
            RB_REQUIRE(SDL_SetJoystickVirtualAxis(joystick, axis, value), "Move virtual stick");
            SDL_UpdateJoysticks();
            const auto frame = platform.pollEvents(devices);
            for (const auto& event : frame.wizardEvents) wizard.handleEvent(event);
        };
        const ActionId actions[] = {ActionId::AnalogUp, ActionId::AnalogDown, ActionId::AnalogLeft, ActionId::AnalogRight};
        for (int direction = 0; direction < 4; ++direction) {
            RB_REQUIRE(wizard.currentAction()->id == actions[direction], "Analog prompts remain in sequence");
            const int axis = direction < 2 ? 1 : 0;
            const Sint16 sign = direction % 2 == 0 ? -1 : 1;
            move(axis, static_cast<Sint16>(sign * 30000));
            RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Full movement begins hold");
            wizard.tick(MappingWizard::Clock::now() + std::chrono::seconds(2));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "Completed movement hold waits for neutral");
            move(axis, static_cast<Sint16>(sign * 15000));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease && wizard.currentStepIndex() == static_cast<std::size_t>(9 + direction),
                "Partial return cannot advance to the next direction");
            move(axis, static_cast<Sint16>(-sign * 1000));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForInput && wizard.currentStepIndex() == static_cast<std::size_t>(9 + direction),
                "Opposite-sign SDL center event releases exactly one captured direction");
        }
        RB_REQUIRE(wizard.currentAction()->id == ActionId::Select, "All four stick directions finish before Select");
        wizard.skipCurrent();
        wizard.skipCurrent();
        RB_REQUIRE(wizard.confirm(), "Analog configuration can finish after actual SDL center events");
        SDL_CloseJoystick(joystick);
        SDL_DetachVirtualJoystick(id);
        platform.pollEvents(devices);
    }
    platform.shutdown();
}

void testAnalogWizardReviewConfirmation() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_analog_confirmation";
    std::filesystem::remove_all(root);
    const auto layout = retroblast::storage::StorageLayout::fromSingleRoot(root);
    retroblast::storage::ProfileStore store(layout);
    const NavigationProfile navigation {"dualshock4", "analog_confirmation_pad", PhysicalButton::Touchpad, PhysicalButton::LeftShoulder, {PhysicalButton::Guide}};
    RB_REQUIRE(store.saveNavigationProfiles({navigation}), "Configure navigation distinct from game Select");
    LaunchOptions options;
    options.dataDirOverride = root;
    options.hidden = true;
    options.headlessFrames = 1;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize full mapping confirmation: " + error);
    DeviceIdentity pad;
    pad.runtimeId = 701;
    pad.controllerTypeKey = navigation.controllerTypeKey;
    pad.individualDeviceKey = navigation.individualDeviceKey;
    pad.baseName = "DualShock 4";
    app.dispatchDeviceConnected(pad);
    auto ui = [&](UiCommand command) { app.dispatchUiEvent({command, 701, false}); };
    ui(UiCommand::Select); // NES.
    ui(UiCommand::Down);   // Configure controller.
    bool testHoldInterruption = true;
    auto button = [&](PhysicalButton key, UiCommand command = UiCommand::None) {
        std::vector<PlatformUiEvent> commands;
        if (command != UiCommand::None) commands.push_back({command, 701, false});
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(key), true, 1}}, commands);
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        if (testHoldInterruption) {
            testHoldInterruption = false;
            DeviceIdentity other = pad;
            other.runtimeId = 702;
            other.individualDeviceKey = "new_during_hold";
            app.dispatchDeviceConnected(other);
            RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup, "New controller interrupts a completed hold awaiting release");
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(key), false, 0}}, {});
            app.dispatchUiEvent({UiCommand::Back, 0, true});
            RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && !app.mappingWizard().awaitingRelease(),
                "Release during navigation setup unlocks the interrupted mapping step");
        }
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(key), false, 0}}, {});
    };
    auto move = [&](PhysicalAxis axis, bool positive) {
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromAxis(axis, positive), true, 1}}, {});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromAxis(axis, !positive), false, 0.04f}}, {});
    };
    for (int confirmation = 0; confirmation < 4; ++confirmation) {
        ui(UiCommand::Select); // Controller setup page (or start the selected buttons section).
        if (app.currentScreen() == TvScreen::ControllerSetup) {
            ui(UiCommand::Left);
            ui(UiCommand::Select);
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard, "Begin full mapping sequence");
        for (auto reserved : {PhysicalButton::Guide}) {
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(reserved), true, 1}}, {{UiCommand::Menu, 701, false}});
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(reserved), false, 0}}, {});
            RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().currentStepIndex() == 0 &&
                app.mappingWizard().lastStatusMessage().find("Reserved") != std::string::npos,
                "The single-button hotkey cannot be mapped or cancel the wizard");
        }

        for (auto key : {PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight,
            PhysicalButton::West, PhysicalButton::South, PhysicalButton::North, PhysicalButton::East}) button(key);
        RB_REQUIRE(app.mappingWizard().currentAction()->id == ActionId::Select, "Select follows buttons without analog steps");
        button(confirmation == 3 ? PhysicalButton::West : PhysicalButton::LeftStick, UiCommand::Back);
        button(PhysicalButton::RightStick);
        RB_REQUIRE(app.mappingWizard().state() == WizardState::Review, "Final Start release reaches review");
        app.renderSingleFrame();
        app.dispatchControllerInputBatch({{702, PhysicalControl::fromButton(PhysicalButton::Touchpad), true, 1}}, {{UiCommand::Select, 702, false}});
        RB_REQUIRE(app.mappingWizard().state() == WizardState::Review, "Another controller cannot confirm mapping");
        if (confirmation == 0) {
            // A queued Back command must not escape to the parent after saving.
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(PhysicalButton::LeftStick), true, 1},
                {701, PhysicalControl::fromButton(PhysicalButton::LeftStick), false, 0}}, {{UiCommand::Back, 701, false}});
        } else if (confirmation == 2) {
            app.dispatchUiEvent({UiCommand::Select, 0, true}); // Keyboard Enter fallback.
        } else {
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(PhysicalButton::Touchpad), true, 1},
                {701, PhysicalControl::fromButton(PhysicalButton::Touchpad), false, 0}}, {{UiCommand::Select, 701, false}});
            if (confirmation == 3) {
                RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().currentAction()->id == ActionId::B,
                    "A missing required binding opens a focused repair step instead of ignoring confirmation");
                button(PhysicalButton::RightShoulder);
                RB_REQUIRE(app.mappingWizard().state() == WizardState::Review, "Repair returns to review");
                app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(PhysicalButton::Touchpad), true, 1}}, {{UiCommand::Select, 701, false}});
            }
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Button confirmation returns to the same two-section page");
        const auto buttonsSaved = store.loadProfiles();
        ui(UiCommand::Right); // Analog section.
        ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().totalSteps() == 4, "Independent NES stick wizard has four directions");
        move(PhysicalAxis::LeftY, false);
        move(PhysicalAxis::LeftY, true);
        move(PhysicalAxis::LeftX, false);
        move(PhysicalAxis::LeftX, true);
        RB_REQUIRE(app.mappingWizard().state() == WizardState::Review, "Stick release reaches its own review");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup && store.loadProfiles()[0].bindingFor(ActionId::Select) ==
            buttonsSaved[0].bindingFor(ActionId::Select), "Analog confirmation preserves button mappings");
        ui(UiCommand::Left); // Next iteration configures buttons again.
        const auto saved = store.loadProfiles();
        RB_REQUIRE(saved.size() == 1 && saved[0].analogDpadEnabled && saved[0].bindingFor(ActionId::AnalogDown) ==
            PhysicalControl::fromAxis(PhysicalAxis::LeftY, true) && saved[0].bindingFor(ActionId::AnalogLeft) ==
            PhysicalControl::fromAxis(PhysicalAxis::LeftX, false), "All stick directions persist after confirmation");
    }
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testZipLaunchAndSourceOnlyRomReads() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_zip_frontend";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    auto runningCore = [](const TvFrontendApp& app) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (app.emulationHost().emulatedFrameCount() == 0 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return app.emulationHost().state() == retroblast::host::HostState::Running && app.emulationHost().emulatedFrameCount() > 0;
    };
    const auto rom = makeSyntheticNesRom(0x66);
    const auto single = retroblast::test::makeZip({{"inside/Single.nes", rom, true}});
    const auto multiple = retroblast::test::makeZip({{"B.nes", rom, false}, {"A.nes", makeSyntheticNesRom(0x67), true}});
    RB_REQUIRE(writeFileAtomic(root / "Single.zip", single.data(), single.size()), "Write single-game ZIP");
    RB_REQUIRE(writeFileAtomic(root / "Multiple.zip", multiple.data(), multiple.size()), "Write collection ZIP");
    LaunchOptions options;
    options.dataDirOverride = root / "data";
    options.hidden = true;
    options.headlessFrames = 1;
    options.initialRomPath = root / "Single.zip";
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Initialize zipped launch: " + error);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && runningCore(app),
            "Real bundled FCEUmm launches a compressed ROM from memory");
        const auto game = app.libraryIndex().gamesForConsole(ConsoleId::Nes)[0];
        RB_REQUIRE(game.identity.archiveMember == "inside/Single.nes" && game.identity.filePath == root / "Single.zip",
            "Library remembers original archive and selected member");
        RB_REQUIRE(std::filesystem::is_empty(root / "data" / "roms" / "nes"), "No ROM copied into application ROM storage");
        app.shutdown();
    }
    options.initialRomPath = root / "Multiple.zip";
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Initialize multi-ROM launch: " + error);
        RB_REQUIRE(app.currentScreen() == TvScreen::ArchiveGames, "ZIP with multiple games opens highlighted game picker");
        retroblast::input::DeviceIdentity pad;
        pad.runtimeId = 991;
        pad.controllerTypeKey = "zip_pad";
        pad.individualDeviceKey = "zip_unique";
        app.deviceRegistry().registerDevice(pad);
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Down, 0, true}); // B.nes.
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers, "Selected ZIP game reaches controller assignment");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && runningCore(app),
            "Selected collection member loads into real core");
        bool selected = false;
        for (const auto& game : app.libraryIndex().gamesForConsole(ConsoleId::Nes))
            selected |= game.identity.archiveMember == "B.nes" && !game.identity.contentSha256.empty();
        RB_REQUIRE(selected, "Selected member resolves its identity at launch");
        app.shutdown();
    }
    options.initialRomPath.clear();
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Initialize remote source test: " + error);
        auto backend = std::make_shared<ProtectedMockRemoteFtp>();
        backend->addFile("/Collection.zip", multiple);
        app.fileSystem().registerBackend("ftp", backend);
        const auto uri = *kitfs::Uri::parse("ftp://nas.test/");
        kitfs::Credentials creds;
        creds.username = "retro";
        creds.password = "blast";
        app.fileSystem().credentials().setForUri(uri, creds);
        retroblast::input::DeviceIdentity pad;
        pad.runtimeId = 992;
        pad.controllerTypeKey = "zip_pad";
        pad.individualDeviceKey = "zip_remote";
        app.deviceRegistry().registerDevice(pad);
        app.openFileBrowser(ConsoleId::Nes, "fceumm");
        app.browserController()->openUri(uri);
        RB_REQUIRE(backend->readCount == 0, "Browsing remote source does not read any ROM or ZIP contents");
        auto open = [&](const std::string& name) {
            int row = -1;
            const auto& rows = app.browserController()->rows();
            for (int i = 0; i < static_cast<int>(rows.size()); ++i) if (rows[i].label == name) row = i;
            RB_REQUIRE(row >= 0, "Remote file visible: " + name);
            app.browserController()->activateFileRow(row);
        };
        open("RemoteQuest.nes");
        RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers && backend->readCount == 1,
            "Selecting remote ROM reads it exactly once");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && runningCore(app) && backend->readCount == 1,
            "Core launches from already-read bytes without materialization or a second download");
        app.dispatchUiEvent({UiCommand::Menu, 0, true});
        for (int i = 0; i < 5; ++i) app.dispatchUiEvent({UiCommand::Down, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true}); // Close.
        app.openFileBrowser(ConsoleId::Nes, "fceumm");
        app.browserController()->openUri(uri);
        open("Collection.zip");
        RB_REQUIRE(app.currentScreen() == TvScreen::ArchiveGames && backend->readCount == 2, "Remote ZIP downloaded once for selection");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && runningCore(app) && backend->readCount == 2,
            "Remote ZIP selection, identity and core launch share one download");
        RB_REQUIRE(std::filesystem::is_empty(root / "data" / "roms" / "nes"), "Remote plain and ZIP launches keep ROM storage empty");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testNavigationFaceButtonsWithCaptureMenuHotkey() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_shared_navigation_buttons";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root);
    ProfileStore store(layout);
    const NavigationProfile navigation {"switch_pro", "ps4_via_receiver", PhysicalButton::West, PhysicalButton::South, {PhysicalButton::Misc1}};
    RB_REQUIRE(store.saveNavigationProfiles({navigation}), "Configure face-button navigation with the adapter touchpad/Capture hotkey");
    LaunchOptions options;
    options.dataDirOverride = root;
    options.hidden = true;
    options.headlessFrames = 1;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize shared navigation test: " + error);
    DeviceIdentity pad;
    pad.runtimeId = 891;
    pad.controllerTypeKey = navigation.controllerTypeKey;
    pad.individualDeviceKey = navigation.individualDeviceKey;
    app.dispatchDeviceConnected(pad);
    auto ui = [&](UiCommand command) { app.dispatchUiEvent({command, 891, false}); };
    ui(UiCommand::Select); // NES.
    ui(UiCommand::Down); // Configure Controller.
    ui(UiCommand::Select);
    ui(UiCommand::Select); // No optional analog movement.
    RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard, "Open controller mapping with shared face buttons");
    RB_REQUIRE(app.mappingWizard().workingProfile().bindingFor(ActionId::B) == PhysicalControl::fromButton(PhysicalButton::West) &&
        app.mappingWizard().workingProfile().bindingFor(ActionId::A) == PhysicalControl::fromButton(PhysicalButton::South),
        "Navigation OK/Back do not erase existing game A/B bindings");
    auto hold = [&](PhysicalButton button, UiCommand command) {
        app.dispatchControllerInputBatch({{891, PhysicalControl::fromButton(button), true, 1}}, {{command, 891, false}});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerInputBatch({{891, PhysicalControl::fromButton(button), false, 0}}, {});
    };
    for (int i = 0; i < 4; ++i) app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.mappingWizard().currentAction()->id == ActionId::B, "Keep the existing D-pad and configure game B");
    hold(PhysicalButton::Misc1, UiCommand::Menu);
    RB_REQUIRE(app.mappingWizard().currentAction()->id == ActionId::B && app.mappingWizard().lastStatusMessage().find("in-game menu shortcut") != std::string::npos,
        "Only the actual touchpad/Capture hotkey is reserved");
    hold(PhysicalButton::West, UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().currentAction()->id == ActionId::A,
        "The navigation OK button can be captured without confirming or leaving the wizard");
    hold(PhysicalButton::South, UiCommand::Back);
    RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().currentStepIndex() == 6,
        "The navigation Back button can be captured without canceling the wizard");
    for (int i = 0; i < 4; ++i) app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.mappingWizard().state() == WizardState::Review, "Complete the remaining mappings");
    app.dispatchControllerInputBatch({{891, PhysicalControl::fromButton(PhysicalButton::West), true, 1}}, {{UiCommand::Select, 891, false}});
    const auto saved = store.loadProfiles();
    RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup && saved.size() == 1 &&
        saved[0].bindingFor(ActionId::B) == PhysicalControl::fromButton(PhysicalButton::West) &&
        saved[0].bindingFor(ActionId::A) == PhysicalControl::fromButton(PhysicalButton::South),
        "Face-button mappings persist and the final confirmation does not activate the parent menu");
    RB_REQUIRE(store.loadNavigationProfiles()[0].menuShortcut == std::vector<PhysicalButton>({PhysicalButton::Misc1}),
        "Gameplay configuration preserves the touchpad menu hotkey");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testPauseAnalogDpadAvailabilityAndPerControllerPersistence() {
    using namespace retroblast::input;
    for (int scenario = 0; scenario < 3; ++scenario) {
        const auto root = std::filesystem::temp_directory_path() / ("retroblast_pause_analog_" + std::to_string(scenario));
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        const auto rom = makeSyntheticNesRom(0x55);
        RB_REQUIRE(writeFileAtomic(root / "Analog.nes", rom.data(), rom.size()), "Write pause test ROM");
        LaunchOptions options;
        options.dataDirOverride = root / "data"; options.initialRomPath = root / "Analog.nes";
        options.hidden = true; options.headlessFrames = 1;
        auto layout = StorageLayout::fromSingleRoot(options.dataDirOverride);
        RB_REQUIRE(layout.ensureDirectories(), "Prepare controller storage");
        ProfileStore store(layout);
        auto saved = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "pause_toggle_pad");
        saved.analogDpadEnabled = true;
        saved.bindings[ActionId::AnalogUp] = PhysicalControl::fromAxis(PhysicalAxis::LeftY, false);
        saved.bindings[ActionId::AnalogDown] = PhysicalControl::fromAxis(PhysicalAxis::LeftY, true);
        saved.bindings[ActionId::AnalogLeft] = PhysicalControl::fromAxis(PhysicalAxis::LeftX, false);
        saved.bindings[ActionId::AnalogRight] = PhysicalControl::fromAxis(PhysicalAxis::LeftX, true);
        if (scenario == 1) saved.bindings.erase(ActionId::AnalogDown);
        RB_REQUIRE(store.saveProfiles({saved}), "Persist configured stick before launch");
        DeviceIdentity first;
        first.runtimeId = 950; first.controllerTypeKey = scenario == 2 ? "unconfigured_pad" : "pause_toggle_pad";
        first.individualDeviceKey = "pause_first"; first.baseName = "First controller";
        auto second = first;
        second.runtimeId = 951; second.individualDeviceKey = "pause_second";
        second.controllerTypeKey = "pause_toggle_pad"; second.baseName = "Second controller";
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Start analog pause test: " + error);
        app.dispatchDeviceConnected(first);
        app.dispatchDeviceConnected(second);
        for (const auto& device : {first, second}) {
            for (const auto button : {PhysicalButton::South, PhysicalButton::East, PhysicalButton::Guide}) {
                app.dispatchControllerEvent({device.runtimeId, PhysicalControl::fromButton(button), true, 1});
                app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
                app.dispatchControllerEvent({device.runtimeId, PhysicalControl::fromButton(button), false, 0});
            }
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers, "Navigation setup opens player assignment");
        app.dispatchUiEvent({UiCommand::Left, first.runtimeId, false});
        if (scenario != 2) app.dispatchUiEvent({UiCommand::Right, second.runtimeId, false});
        app.dispatchUiEvent({UiCommand::Select, first.runtimeId, false});
        RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu, "Player assignment returns to paused game");
        auto send = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
        app.renderSingleFrame();
        for (int i = 0; i < 5; ++i) send(UiCommand::Down);
        if (scenario != 0) {
            send(UiCommand::Select);
            RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary,
                "Incomplete or unassigned stick mappings add no pause option; Close remains sixth");
            RB_REQUIRE(store.loadProfiles().size() == 1, "Hidden option cannot create an accidental controller override");
        } else {
            const auto frame = app.emulationHost().emulatedFrameCount();
            auto reload = [&]() { ProfileStoreMemory profiles; profiles.replaceAll(store.loadProfiles()); return profiles; };
            send(UiCommand::Left);
            auto profiles = reload();
            RB_REQUIRE(!profiles.resolve(ConsoleId::Nes, first).analogDpadEnabled && profiles.resolve(ConsoleId::Nes, second).analogDpadEnabled,
                "Player 1 opt-out persists without changing an identical Player 2 controller");
            RB_REQUIRE(profiles.resolve(ConsoleId::Nes, first).bindings == saved.bindings,
                "Switching off keeps all saved stick and gameplay bindings");
            send(UiCommand::Right);
            RB_REQUIRE(reload().resolve(ConsoleId::Nes, first).analogDpadEnabled, "Right explicitly enables the stick");
            send(UiCommand::Select);
            RB_REQUIRE(!reload().resolve(ConsoleId::Nes, first).analogDpadEnabled, "OK toggles the setting");
            send(UiCommand::Down);
            send(UiCommand::Select);
            profiles = reload();
            RB_REQUIRE(!profiles.resolve(ConsoleId::Nes, first).analogDpadEnabled && !profiles.resolve(ConsoleId::Nes, second).analogDpadEnabled,
                "Second player's row controls only their own saved preference");
            RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu && app.emulationHost().emulatedFrameCount() == frame,
                "Changing preferences keeps gameplay paused");
            app.renderSingleFrame();
            send(UiCommand::Back);
            RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Back still resumes directly after changing analog navigation");
            send(UiCommand::Menu); send(UiCommand::Up); send(UiCommand::Select);
            RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Close remains last with analog rows present");
        }
        app.shutdown();
        std::filesystem::remove_all(root);
    }
}

void testTwoSectionControllerPageAndIndependentWizards() {
    using namespace retroblast::input;
    for (const auto [console, index] : {std::pair{ConsoleId::Nes, 0}, std::pair{ConsoleId::PlayStation, 4}, std::pair{ConsoleId::N64, 3}}) {
        const auto root = std::filesystem::temp_directory_path() / (std::string("retroblast_controller_sections_") + consoleKey(console));
        std::filesystem::remove_all(root);
        auto layout = StorageLayout::fromSingleRoot(root);
        RB_REQUIRE(layout.ensureDirectories(), "Prepare section wizard storage");
        ProfileStore store(layout);
        const NavigationProfile nav {"dualshock4", "section_pad", PhysicalButton::Touchpad, PhysicalButton::East, {PhysicalButton::Guide}};
        RB_REQUIRE(store.saveNavigationProfiles({nav}), "Preconfigure independent navigation");
        LaunchOptions options;
        options.dataDirOverride = root; options.hidden = true; options.headlessFrames = 1;
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Start section page: " + error);
        DeviceIdentity pad;
        pad.runtimeId = 1171; pad.controllerTypeKey = nav.controllerTypeKey;
        pad.individualDeviceKey = nav.individualDeviceKey; pad.baseName = "DualShock 4";
        app.dispatchDeviceConnected(pad);
        auto ui = [&](UiCommand command) { app.dispatchUiEvent({command, pad.runtimeId, false}); };
        auto capture = [&](const std::string& name) {
            app.renderSingleFrame();
            const auto* directory = std::getenv("RETROBLAST_CAPTURE_CONTROLLER_UI");
            if (!directory) return;
            std::filesystem::create_directories(directory);
            int count = 0;
            auto** windows = SDL_GetWindows(&count);
            RB_REQUIRE(windows && count == 1, "Capture the controller page window");
            auto* renderer = SDL_GetRenderer(windows[0]);
            SDL_free(windows);
            auto* pixels = SDL_RenderReadPixels(renderer, nullptr);
            RB_REQUIRE(pixels != nullptr, "Read controller page pixels");
            const auto image = std::filesystem::path(directory) / (std::string(consoleKey(console)) + "_" + name + ".bmp");
            RB_REQUIRE(SDL_SaveBMP(pixels, image.c_str()), "Save controller page preview");
            SDL_DestroySurface(pixels);
        };
        for (int i = 0; i < index; ++i) ui(UiCommand::Down);
        ui(UiCommand::Select); ui(UiCommand::Down); ui(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Open the shared two-section page");
        capture("overview");
        ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().section() == MappingSection::Buttons && std::none_of(app.mappingWizard().actions().begin(), app.mappingWizard().actions().end(),
            [](const auto& action) { return action.isAnalog || action.id == ActionId::L3 || action.id == ActionId::R3; }),
            "Upper wizard contains no stick movement or stick clicks");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Cancel buttons returns to the shared page");
        ui(UiCommand::Down); ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().section() == MappingSection::Analog && app.mappingWizard().currentAction()->id == ActionId::AnalogUp,
            "Lower wizard starts separately at stick Up");
        app.dispatchControllerEvent({pad.runtimeId, PhysicalControl::fromAxis(PhysicalAxis::LeftY, false), true, 1});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerEvent({pad.runtimeId, PhysicalControl::fromAxis(PhysicalAxis::LeftY, false), false, 0});
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup && store.loadProfiles().empty(),
            "Cancelling a partially completed analog wizard keeps the saved controller unchanged");
        ui(UiCommand::Select);
        capture("analog");
        const auto originalButtons = app.mappingWizard().originalProfile();
        while (app.mappingWizard().state() != WizardState::Review) {
            const auto action = *app.mappingWizard().currentAction();
            PhysicalControl control;
            if (action.isAnalog) {
                const bool right = action.id >= ActionId::RightAnalogUp && action.id <= ActionId::RightAnalogRight;
                const unsigned offset = static_cast<unsigned>(action.id) - static_cast<unsigned>(right ? ActionId::RightAnalogUp : ActionId::AnalogUp);
                control = PhysicalControl::fromAxis(right ? (offset < 2 ? PhysicalAxis::RightY : PhysicalAxis::RightX)
                    : (offset < 2 ? PhysicalAxis::LeftY : PhysicalAxis::LeftX), offset % 2 == 1);
            } else control = PhysicalControl::fromButton(action.id == ActionId::L3 ? PhysicalButton::LeftStick : PhysicalButton::RightStick);
            app.dispatchControllerEvent({pad.runtimeId, control, true, 1});
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({pad.runtimeId, control, false, 0});
        }
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Saving sticks returns to the same page");
        const auto analogSaved = store.loadProfiles().front();
        RB_REQUIRE(analogSaved.bindingFor(ActionId::A) == originalButtons.bindingFor(ActionId::A) && analogSaved.hasAnalogDpadBindings(),
            "Analog-only save preserves button inputs and persists the stick");
        ui(UiCommand::Up); ui(UiCommand::Select);
        capture("buttons");
        while (app.mappingWizard().state() != WizardState::Review) app.dispatchUiEvent({UiCommand::Right, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        const auto buttonsSaved = store.loadProfiles().front();
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup && buttonsSaved.bindingFor(ActionId::AnalogUp) == analogSaved.bindingFor(ActionId::AnalogUp) &&
            buttonsSaved.bindingFor(ActionId::RightAnalogUp) == analogSaved.bindingFor(ActionId::RightAnalogUp), "Saving buttons preserves both analog sticks");
        if (console == ConsoleId::PlayStation) {
            int count = 0;
            auto** windows = SDL_GetWindows(&count);
            RB_REQUIRE(windows && count == 1 && SDL_SetWindowSize(windows[0], 1920, 1080), "Resize the two-section page to 1080p");
            capture("1080p");
            RB_REQUIRE(SDL_SetWindowSize(windows[0], 1280, 720), "Restore the controller page size");
            SDL_free(windows);
        }
        app.shutdown();
        std::filesystem::remove_all(root);
    }
}

void runAll() {
    testTwoSectionControllerPageAndIndependentWizards();
    testPauseAnalogDpadAvailabilityAndPerControllerPersistence();
    testNavigationFaceButtonsWithCaptureMenuHotkey();
    testZipLaunchAndSourceOnlyRomReads();
    testSdlAnalogStickCenterRelease();
    testAnalogWizardReviewConfirmation();
    testPs4TouchpadClickMenuShortcut();
    testAutomaticAndManualNavigationSetup();
    testStandalonePauseMenuRollingHistoryAndInGameCheats();
    testSdlStickClicksForRawAndPartiallyMappedControllers();
    testConsoleMenusPagingAndController();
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
