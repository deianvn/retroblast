#include "retroblast/adapters/ConsoleGroups.hpp"
#include "TestHarness.hpp"
#include "N64TestRom.hpp"
#include "retroblast/input/MenuShortcutCapture.hpp"
#include "retroblast/input/KeyboardController.hpp"
#include "retroblast/input/RemoteController.hpp"
#include "ZipTestHelpers.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/frontend/FocusGraph.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/kitfs.hpp>
#include <kit2d/testing/Runtime.hpp>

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

void waitForLoading(TvFrontendApp& app) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (app.isLoading() && std::chrono::steady_clock::now() < deadline) {
        app.updateLoading();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    RB_REQUIRE(!app.isLoading(), "Background ROM loading completes");
}
TvScreen settledScreen(TvFrontendApp& app) { waitForLoading(app); return app.currentScreen(); }
void captureControllerUi(TvFrontendApp& app, const std::string& name) {
    app.renderSingleFrame();
    const auto* directory = std::getenv("RETROBLAST_CAPTURE_CONTROLLER_UI");
    if (!directory) return;
    std::filesystem::create_directories(directory);
    const auto image = std::filesystem::path(directory) / (name + ".bmp");
    kit2d::testing::saveFrame(image.string().c_str());
}

void captureNavigationDirections(TvFrontendApp& app, retroblast::input::DeviceRuntimeId id) {
    using namespace retroblast::input;
    if (app.currentScreen() != TvScreen::NavigationSetup) return;
    for (const auto button : {PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight}) {
        app.dispatchControllerEvent({id, PhysicalControl::fromButton(button),true,1});
        app.updateControllerMapping(MappingWizard::Clock::now()+std::chrono::seconds(2));
        app.dispatchControllerEvent({id, PhysicalControl::fromButton(button),false,0});
    }
}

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
    std::function<void()> beforeRead;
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
        if (beforeRead) beforeRead();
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

void testMenuTextFitting() {
    const std::string path = "/storage/emulated/0/Игры/NES";
    const std::string expected = "...Игры/NES";
    const int width = BitmapFont::measureWidth(expected);
    RB_REQUIRE(BitmapFont::fitTextSuffix(path, width) == expected,
        "Long source paths retain their UTF-8 folder suffix with a leading ellipsis");
    RB_REQUIRE(BitmapFont::fitTextSuffix("/NES", width) == "/NES",
        "Short source paths remain unchanged");
    for (int available = 0; available <= width; ++available)
        RB_REQUIRE(BitmapFont::measureWidth(BitmapFont::fitTextSuffix(path, available)) <= available,
            "Source path fitting respects the actual column width, including narrow columns");
    const std::string prompt = "Right Stick Down";
    const int promptWidth = BitmapFont::measureWidth("Right Stick", BitmapFont::kPromptTextScale);
    const auto fitted = BitmapFont::fitText(prompt, promptWidth, BitmapFont::kPromptTextScale);
    RB_REQUIRE(fitted != prompt && BitmapFont::measureWidth(fitted, BitmapFont::kPromptTextScale) <= promptWidth,
        "Enlarged mapping prompts are fitted using their displayed font size");
}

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

void testPrivateGenesisSettingsAndSaveIsolation() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_private_genesis";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "roms");
    const auto data = root / "data";
    std::vector<std::uint8_t> rom(32768);
    std::copy_n("SEGA GENESIS    ", 16, rom.begin() + 0x100);
    RB_REQUIRE(writeFileAtomic(root / "roms" / "game.md", rom.data(), rom.size()), "Write Genesis scan fixture");
    LaunchOptions options;
    options.hidden = true;
    options.dataDirOverride = data;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize save-isolation fixture: " + error);
    app.coreRegistry() = CoreRegistry::createDefaultPhase0(true);
    RB_REQUIRE(app.setCoreRomsFolderAndScan("ares_md", (root / "roms").string(), &error), "Scan ares source");
    const auto games = app.libraryIndex().gamesForConsole(ConsoleId::Genesis);
    RB_REQUIRE(games.size() == 1, "One Genesis source");
    SaveManager original(StorageLayout::fromSingleRoot(data));
    SaveStateRecord record;
    record.metadata.gameId = games[0].identity.gameId;
    record.metadata.coreId = "ares_md";
    record.coreState = {1, 2, 3};
    RB_REQUIRE(original.writeSaveState(ConsoleId::Genesis, record) &&
        original.writeBatterySave(ConsoleId::Genesis, record.metadata.gameId, {4, 5, 6}), "Seed old ares progress");
    RB_REQUIRE(app.setCoreRomsFolderAndScan("clownmdemu", (root / "roms").string(), &error), "Scan private core source");
    auto indexed = app.libraryIndex().gamesForConsole(ConsoleId::Genesis);
    auto fast = std::find_if(indexed.begin(), indexed.end(), [](const auto& game) { return game.coreId == "clownmdemu"; });
    RB_REQUIRE(fast != indexed.end() && !fast->resumeAvailable, "Ares states are not advertised as ClownMDEmu states");
    SaveManager isolated(StorageLayout::fromSplitRoots(data / "core-data" / "clownmdemu", data));
    record.metadata.coreId = "clownmdemu";
    record.coreState = {7, 8, 9};
    RB_REQUIRE(isolated.writeSaveState(ConsoleId::Genesis, record), "Write separate private-core state");
    RB_REQUIRE(app.setCoreRomsFolderAndScan("clownmdemu", (root / "roms").string(), &error), "Rescan private saves");
    indexed = app.libraryIndex().gamesForConsole(ConsoleId::Genesis);
    fast = std::find_if(indexed.begin(), indexed.end(), [](const auto& game) { return game.coreId == "clownmdemu"; });
    RB_REQUIRE(fast != indexed.end() && fast->resumeAvailable, "Private save badges use the isolated storage root");
    const auto old = original.readSaveState(ConsoleId::Genesis, record.metadata.gameId, 0, "ares_md", "");
    RB_REQUIRE(old && old->coreState == std::vector<std::uint8_t>({1, 2, 3}) &&
        original.readBatterySave(ConsoleId::Genesis, record.metadata.gameId) == std::vector<std::uint8_t>({4, 5, 6}),
        "Existing ares states and battery saves remain intact");
    app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Select, 0, true});
    RB_REQUIRE(app.selectedConsole() == ConsoleId::Genesis, "Open Genesis menu");
    for (int i = 0; i < 3; ++i) app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Select, 0, true});
    app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.emulatorSettings().genesisCore() == "clownmdemu", "Genesis selector chooses the fast private core");
    app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.emulatorSettings().genesisCore() == "ares_md", "Genesis selector can restore ares");
    app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.emulatorSettings().saveLimit(ConsoleId::Genesis) == EmulatorSettings::kDefaultSaveLimit + 1 &&
        app.emulatorSettings().hideVirtualControllers(),
        "Core-choice settings wrap to save history without exposing global controller visibility");
    app.dispatchUiEvent({UiCommand::Menu, 0, true});
    RB_REQUIRE(app.emulatorSettings().saveLimit(ConsoleId::Genesis) == EmulatorSettings::kDefaultSaveLimit,
        "Per-core Menu still resets save history");
    app.renderSingleFrame();
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testIrRemoteNavigationCapture() {
    using namespace retroblast;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_ir_navigation";
    std::filesystem::remove_all(root);
    LaunchOptions options;
    options.hidden = true;
    options.dataDirOverride = root;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize IR navigation fixture: " + error);
    app.dispatchUiEvent({UiCommand::Right, 0, true});
    app.dispatchUiEvent({UiCommand::Down, 0, true});
    app.dispatchUiEvent({UiCommand::Select, 0, true});
    RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup, "Open navigation setup from remote menu input");
    const input::RemoteKey keys[] {input::RemoteKey::Select, input::RemoteKey::Back,
        input::RemoteKey::Up, input::RemoteKey::Down, input::RemoteKey::Left,
        input::RemoteKey::Right, input::RemoteKey::Menu};
    for (const auto key : keys) {
        const auto control = input::remoteKeyControl(key);
        app.dispatchControllerInputBatch({{input::kTvRemoteController, control, true, 1}},
            {{key == input::RemoteKey::Back ? UiCommand::Back : UiCommand::Select, input::kTvRemoteController, true}});
        app.updateControllerMapping(input::MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerInputBatch({{input::kTvRemoteController, control, false, 0}}, {});
    }
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "All seven IR holds save and finish setup");
    ProfileStore store(StorageLayout::fromSingleRoot(root));
    const auto profiles = store.loadNavigationProfiles();
    const auto saved = std::find_if(profiles.begin(), profiles.end(), [](const auto& profile) {
        return profile.matches(input::tvRemoteController());
    });
    RB_REQUIRE(saved != profiles.end() && saved->ok == input::remoteKeyControl(input::RemoteKey::Select).button &&
        saved->back == input::remoteKeyControl(input::RemoteKey::Back).button &&
        !app.deviceRegistry().isConnected(input::kTvRemoteController),
        "IR navigation persists without creating another assignable controller");
    app.dispatchUiEvent({UiCommand::Select, 0, true});
    const auto back = input::remoteKeyControl(input::RemoteKey::Back);
    app.dispatchControllerInputBatch({{input::kTvRemoteController, back, true, 1}}, {});
    app.dispatchControllerInputBatch({{input::kTvRemoteController, back, false, 0}}, {});
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "A short remote Back cancels without replacing the saved profile");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testHeadlessAppWithKit2d() {
    const auto dataDir = std::filesystem::temp_directory_path() / "retroblast_ui_smoke";
    std::filesystem::remove_all(dataDir);

    LaunchOptions opts;
    opts.dataDirOverride = dataDir;
    opts.hidden = true;
    opts.headlessFrames = 3;

    TvFrontendApp app;
    std::string err;
    RB_REQUIRE(app.initialize(opts, &err), "TvFrontendApp failed to initialize with Kit2D: " + err);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary, "App boots on Console Library screen");
    RB_REQUIRE(app.run() == 0, "Headless UI render loop exited cleanly");

    std::filesystem::remove_all(dataDir);
}

void testModifierButtonsConfiguration() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_modifier_buttons";
    std::filesystem::remove_all(root);
    LaunchOptions options;
    options.hidden = true;
    options.dataDirOverride = root;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize modifier configuration: " + error);
    DeviceIdentity pad;
    pad.runtimeId = 8084;
    pad.controllerTypeKey = "generic_gamepad";
    pad.individualDeviceKey = "modifier_ui_pad";
    pad.baseName = "SNES Clone";
    app.deviceRegistry().registerDevice(pad);
    auto ui = [&](UiCommand command, bool remote = false) { app.dispatchUiEvent({command, remote ? 0 : pad.runtimeId, remote}); };
    auto event = [&](PhysicalButton button, bool pressed) {
        app.dispatchControllerEvent({pad.runtimeId, PhysicalControl::fromButton(button), pressed, pressed ? 1.0f : 0.0f});
    };
    auto hold = [&](PhysicalButton button) {
        event(button, true);
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        event(button, false);
    };
    for (int i = 0; i < 3; ++i) ui(UiCommand::Down);
    ui(UiCommand::Select); ui(UiCommand::Down); ui(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Open N64 controller configuration");
    ui(UiCommand::Down); ui(UiCommand::Down); ui(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ModifierButtons, "Third section opens Modifier Buttons");
    captureControllerUi(app, "modifier_buttons");
    ui(UiCommand::Select);
    RB_REQUIRE(app.mappingWizard().section() == MappingSection::Shift1, "First row configures Shift 1 independently");
    captureControllerUi(app, "alt1_capture");
    hold(PhysicalButton::LeftShoulder);
    ProfileStore store(StorageLayout::fromSingleRoot(root));
    RB_REQUIRE(app.currentScreen() == TvScreen::ModifierButtons &&
        store.loadProfiles()[0].modifierButtons[0] == PhysicalButton::LeftShoulder,
        "Modifier saves automatically after the two-second hold and release");
    ui(UiCommand::Down); ui(UiCommand::Select);
    hold(PhysicalButton::LeftShoulder);
    RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard &&
        !app.mappingWizard().workingProfile().modifierButtons[1],
        "Second modifier rejects reusing the first modifier's button");
    ui(UiCommand::Back, true);
    ui(UiCommand::Select);
    hold(PhysicalButton::RightShoulder);
    ui(UiCommand::Menu);
    RB_REQUIRE(!store.loadProfiles()[0].modifierButtons[1] &&
        store.loadProfiles()[0].modifierButtons[0] == PhysicalButton::LeftShoulder,
        "Clear removes only the selected optional modifier");
    ui(UiCommand::Select); hold(PhysicalButton::RightShoulder);
    ui(UiCommand::Back);
    ui(UiCommand::Left); ui(UiCommand::Select);
    while (app.mappingWizard().currentAction()->id != ActionId::CameraLeft) ui(UiCommand::Right, true);
    event(PhysicalButton::LeftShoulder, true);
    event(PhysicalButton::South, true);
    captureControllerUi(app, "alt_combination_capture");
    app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
    event(PhysicalButton::South, false);
    RB_REQUIRE(app.mappingWizard().awaitingRelease(), "UI capture waits for the Shift button to release too");
    event(PhysicalButton::LeftShoulder, false);
    while (app.currentScreen() == TvScreen::ControlsWizard) ui(UiCommand::Right, true);
    const auto saved = store.loadProfiles();
    RB_REQUIRE(saved.size() == 1 && saved[0].modifierButtons[1] == PhysicalButton::RightShoulder &&
        saved[0].modifiersFor(ActionId::CameraLeft) == 1 &&
        saved[0].bindingFor(ActionId::CameraLeft) == PhysicalControl::fromButton(PhysicalButton::South) &&
        saved[0].bindingFor(ActionId::A) == PhysicalControl::fromButton(PhysicalButton::South),
        "Normal Buttons setup saves Shift+A for C-Left while retaining the ordinary A mapping");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testUsbControllerOnlyNavigationSetup() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_usb_only_setup";
    std::filesystem::remove_all(root);
    LaunchOptions options;
    options.hidden = true;
    options.dataDirOverride = root;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize first-controller USB setup: " + error);
    TvPlatform bridge;
    const std::string id = "-1000042";
    auto send = [&](const std::vector<std::string>& record) {
        PlatformFrameEvents events;
        bridge.handleUsbControllerEvent(record, app.deviceRegistry(), events);
        if (record[0] == "button" || record[0] == "axis")
            RB_REQUIRE(!events.wizardEvents.empty() && events.wizardEvents[0].sourceDeviceId == -1000042,
                "USB events reach navigation capture with their full device identity");
        for (const auto& device : events.connectedDevices) app.dispatchDeviceConnected(device);
        for (auto device : events.disconnectedDevices) app.dispatchDeviceDisconnected(device);
        app.dispatchControllerInputBatch(events.wizardEvents, events.uiEvents);
    };
    send({"connect", id, "USB gamepad", "rawjoy:usb-hid:081f:e401:unit-0", "2079", "58369"});
    RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup,
        "First exclusive USB controller opens its own navigation registration without another input device");
    for (const auto& record : std::vector<std::vector<std::string>>{
            {"button", id, "0", "1", "", ""}, {"button", id, "1", "1", "", ""},
            {"axis", id, "1", "-1", "", ""}, {"axis", id, "1", "1", "", ""},
            {"axis", id, "0", "-1", "", ""}, {"axis", id, "0", "1", "", ""},
            {"button", id, "9", "1", "", ""}}) {
        send(record);
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        auto release = record;
        release[3] = "0";
        send(release);
    }
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary,
        "USB raw buttons and axes complete all seven navigation prompts with no keyboard or second gamepad");
    ProfileStore store(StorageLayout::fromSingleRoot(root));
    const auto saved = store.loadNavigationProfiles();
    RB_REQUIRE(saved.size() == 1 && saved[0].individualDeviceKey == "rawjoy:usb-hid:081f:e401:unit-0" &&
        saved[0].dpad[0] == PhysicalControl::fromAxis(PhysicalAxis::LeftY, false),
        "Exclusive USB navigation uses a persistent controller identity and retains D-pad axes");
    send({"disconnect", id, "", "", "", ""});
    send({"connect", id, "USB gamepad", "rawjoy:usb-hid:081f:e401:unit-0", "2079", "58369"});
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary,
        "USB reacquisition after pause reuses navigation instead of demanding a second setup");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testHomeGlobalSettings() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_home_global_settings";
    std::filesystem::remove_all(root);
    LaunchOptions options;
    options.hidden = true;
    options.dataDirOverride = root;
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Initialize home settings: " + error);
        auto send = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
        send(UiCommand::Down);
        send(UiCommand::Right);
        app.renderSingleFrame();
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::GlobalSettings, "Right then OK opens home Settings");
        RB_REQUIRE(app.emulationHost().state() == retroblast::host::HostState::Idle,
            "Global settings do not load a console core");
        send(UiCommand::Select);
        RB_REQUIRE(!app.emulatorSettings().hideVirtualControllers(), "First setting changes global visibility");
        send(UiCommand::Down);
        app.renderSingleFrame();
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::GlobalSettings && app.emulatorSettings().hideVirtualControllers(),
            "Settings only contains global visibility, not navigation configuration");
        send(UiCommand::Select);
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Back returns to home Actions");
        send(UiCommand::Down);
        app.renderSingleFrame();
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::NavigationSetup, "Second home action configures navigation below Settings");
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary, "Cancelling navigation returns directly to home Actions");
        send(UiCommand::Back);
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Snes,
            "Back leaves Actions and preserves the highlighted console");
        for (int i = 0; i < 3; ++i) send(UiCommand::Down);
        send(UiCommand::Select);
        send(UiCommand::Down);
        send(UiCommand::Right);
        RB_REQUIRE(app.currentScreen() == TvScreen::EmulatorSettings &&
            app.emulatorSettings().saveLimit(ConsoleId::Snes) == EmulatorSettings::kDefaultSaveLimit + 1 &&
            !app.emulatorSettings().hideVirtualControllers(),
            "Per-core settings wrap within save history without changing global visibility");
        app.renderSingleFrame();
        send(UiCommand::Back);
        send(UiCommand::Back);
        send(UiCommand::Menu);
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::GlobalSettings, "Menu also opens the home Actions panel");
        app.shutdown();
    }
    {
        TvFrontendApp restarted;
        std::string error;
        RB_REQUIRE(restarted.initialize(options, &error), "Restart home settings: " + error);
        RB_REQUIRE(!restarted.emulatorSettings().hideVirtualControllers(), "Global visibility persists after restart");
        restarted.dispatchUiEvent({UiCommand::Right, 0, true});
        restarted.dispatchUiEvent({UiCommand::Select, 0, true});
        restarted.dispatchUiEvent({UiCommand::Menu, 0, true});
        RB_REQUIRE(restarted.emulatorSettings().hideVirtualControllers(), "Menu resets visibility to On");
        restarted.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testKitfsSourceDirectoryAndLaunchRomEndToEnd() {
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

    // Home -> NES -> ROMs preselects Change Source Directory without a configured source.
    for (int i = 0; i < 2; ++i) app.dispatchUiEvent({ UiCommand::Select, 0, true });
    app.renderSingleFrame();
    app.dispatchUiEvent({ UiCommand::Select, 0, true });
    RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "OK opens the preselected source directory action");
    RB_REQUIRE(app.browserController() != nullptr, "BrowserController available");
    RB_REQUIRE(app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
        "ROMS offers directory selection instead of single-ROM browsing");

    RB_REQUIRE(app.browserController()->openPath(externalDir.string()), "Opened externalDir in KitFS");
    app.renderSingleFrame();
    app.dispatchUiEvent({ UiCommand::Start, 0, true });
    RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleGames, "Choosing a source returns to ROMS");
    const auto games = app.libraryIndex().gamesForConsole(ConsoleId::Nes);
    RB_REQUIRE(games.size() == 1 && games[0].title() == "Adventure", "Source scan indexes ROMs, not unrelated files");
    app.dispatchUiEvent({ UiCommand::Back, 0, true });
    app.dispatchUiEvent({ UiCommand::Select, 0, true });
    app.dispatchUiEvent({ UiCommand::Select, 0, true });
    RB_REQUIRE(
        settledScreen(app) == TvScreen::AssignControllers,
        "Reopening ROMS with a configured source focuses the first game, which launches normally"
    );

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
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleMenu, "Entered NES menu");
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleGames, "Entered NES ConsoleGames");

        // The only action stays selected even after repeated Right.
        app.dispatchUiEvent({ UiCommand::Right, 0, true });
        app.dispatchUiEvent({ UiCommand::Right, 0, true });
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Entered KitFS folder picker for FCEUmm");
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

        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleGames, "Returned to ConsoleGames after setting folder");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::CoreSettings, "Entered CoreSettings");
        app.renderSingleFrame();
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Entered folder picker from CoreSettings");
        RB_REQUIRE(app.browserController()->openPath(dirB.string()), "Opened dirB");
        app.dispatchUiEvent({ UiCommand::Start, 0, true }); // Test Start shortcut to confirm folder!

        RB_REQUIRE(settledScreen(app) == TvScreen::CoreSettings, "Returned to CoreSettings");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Opened global KitFS FileBrowser");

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
            settledScreen(app) == TvScreen::AssignControllers,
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

        // Home -> NES -> ROMs -> Change Source Directory.
        for (int i = 0; i < 2; ++i) app.dispatchUiEvent({ UiCommand::Select, 0, true });
        app.dispatchUiEvent({ UiCommand::Right, 0, true });
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Entered FileBrowser through ROMs");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Stayed in FileBrowser to browse SMB share");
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

        app.dispatchUiEvent({ UiCommand::Start, 0, true });
        const auto games = app.libraryIndex().gamesForCore(ConsoleId::Nes, "fceumm");
        RB_REQUIRE(games.size() == 1 && games[0].title() == "Contra", "Selected SMB source scans Contra.nes");
        app.dispatchUiEvent({ UiCommand::Select, 0, true });
        RB_REQUIRE(
            settledScreen(app) == TvScreen::AssignControllers,
            "Opening Contra.nes from SMB transitions cleanly to AssignControllers"
        );

        // Also verify setting FCEUmm's ROMs folder from a bare SMB host (share enumeration!)
        app.openCoreRomsFolderPicker("fceumm");
        RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser, "Opened FCEUmm folder picker");
        RB_REQUIRE(
            app.browserController()->currentDirectory().toString(false) == "smb://192.168.1.50/Games",
            "Folder picker reopens the configured source directory"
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
        for (const auto console : app.coreRegistry().registeredConsoles()) {
            const auto count = app.coreRegistry().coresForConsole(console).size();
            for (std::size_t i = 0; i < count; ++i)
                app.dispatchUiEvent({ UiCommand::Down, 0, true });
        }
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
            settledScreen(app) == TvScreen::AssignControllers,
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
    for (int i = 0; i < 128; ++i) {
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
    kit2d::testing::resizeWindow(1280, 720);
    auto send = [&](UiCommand cmd) { app.dispatchUiEvent({cmd, 0, true}); };
    send(UiCommand::Right);
    send(UiCommand::Left);
    send(UiCommand::Menu);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary, "Menu focuses home Actions without opening settings");
    send(UiCommand::Left);
    send(UiCommand::Down);
    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Snes,
        "Down from NES opens SNES");
    send(UiCommand::Back);
    send(UiCommand::Down);
    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Genesis,
        "SEGA follows SNES in the vertical list");
    send(UiCommand::Back);
    for (int i = 0; i < 4; ++i) send(UiCommand::Down);
    RB_REQUIRE(app.setCoreRomsFolderAndScan("fceumm", romDir.string(), &err), "Set source: " + err);
    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleMenu, "Console opens submenu");
    RB_REQUIRE(app.emulationHost().state() == retroblast::host::HostState::CoreLoaded, "Console automatically loads core");
    app.renderSingleFrame();
    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleGames, "ROMS opens full list");
    send(UiCommand::Right);
    RB_REQUIRE(app.focusedGameIndex() == 0, "Right enters actions without paging games");
    send(UiCommand::Right);
    RB_REQUIRE(app.focusedGameIndex() == 0, "Repeated Right moves through actions without changing the game");
    send(UiCommand::Left);
    send(UiCommand::Left);
    RB_REQUIRE(app.focusedGameIndex() == 0, "Left returns to games without paging");
    const int pageRows = MenuListLayout::forHeight(kit2d::Graphics().getOutputSize().y).visibleRows;
    for (int i = 0; i < pageRows + 1; ++i) send(UiCommand::Down);
    RB_REQUIRE(app.focusedGameIndex() == pageRows + 1, "Down scrolls naturally beyond the first visible page");
    for (int i = 0; i < pageRows + 1; ++i) send(UiCommand::Up);
    RB_REQUIRE(app.focusedGameIndex() == 0, "Up returns through the ROM list");
    app.renderSingleFrame();
    // Repeated directions cannot select the removed single-ROM browser.
    send(UiCommand::Right);
    send(UiCommand::Right);
    send(UiCommand::Right);
    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser && app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
        "Actions only offers the source directory picker");
    send(UiCommand::Menu); // Leave the browser and return to the actions panel.
    send(UiCommand::Down);

    send(UiCommand::Select);
    RB_REQUIRE(settledScreen(app) == TvScreen::FileBrowser && app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
        "Right actions opens the source directory picker");
    send(UiCommand::Back);
    // Browser Back may navigate to its parent; return through the selected directory action instead.
    RB_REQUIRE(app.browserController()->openPath(romDir.string()), "Open source");
    send(UiCommand::Start);
    RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleGames, "Source picker returns to ROMs");
    send(UiCommand::Left);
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
    RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup, "Controller opens the two-section configuration page");
    app.renderSingleFrame();
    app.dispatchUiEvent({UiCommand::Right, 202, false}); // Yes
    app.dispatchUiEvent({UiCommand::Select, 101, false});
    RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup, "Other pad cannot start target mapping");
    app.dispatchUiEvent({UiCommand::Select, 202, false});
    RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().totalSteps() == 4 && app.mappingWizard().section() == retroblast::input::MappingSection::Analog,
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
    RB_REQUIRE(settledScreen(app) == TvScreen::VideoSettings, "Video opens core options");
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
    RB_REQUIRE(settledScreen(restarted) == TvScreen::VideoSettings, "Reopen saved video settings");
    restarted.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(readFileText(layout.profilesDir() / "video_fceumm.rbcfg", saved), "Read video after restart");
    RB_REQUIRE(saved.find("\"_frontend.aspect\" \"2\"") != std::string::npos &&
        saved.find("\"_frontend.linear\" \"1\"") != std::string::npos,
        "Saved aspect and filtering restored before editing after restart");
    restarted.shutdown();
    std::filesystem::remove_all(root);
}

void testStickClicksForRawAndPartiallyMappedControllers() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    retroblast::platform::TvPlatform platform;
    retroblast::platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize controller platform: " + error);
    auto exercise = [&](const char* name, bool mapped, bool includeClicks) {
        std::string mapping;
        if (mapped) {
            mapping = "a:b1,b:b2,x:b0,y:b3,back:b6,start:b7,leftx:a0,lefty:a1,rightx:a2,righty:a3,";
            if (includeClicks) mapping += "leftstick:b8,rightstick:b9,";
        }
        kit2d::testing::VirtualController joystick(name, 16, 4, 1, mapping);
        const auto id = joystick.id();
        platform.pollEvents(devices);
        RB_REQUIRE(devices.isConnected(id), "Virtual controller discovered");
        NesAdapter nes;
        MappingWizard wizard;
        wizard.begin(nes, *devices.findIdentity(id), MappingProfile::createDefaultForConsole(ConsoleId::Nes));
        auto feed = [&]() {
            const auto frame = platform.pollEvents(devices);
            for (const auto& event : frame.wizardEvents) wizard.handleEvent(event);
            if (wizard.state() == WizardState::HoldingInput) wizard.tick(MappingWizard::Clock::now() + std::chrono::seconds(2));
            return frame;
        };
        wizard.retestAction(ActionId::Select);
        joystick.axis(0, 25000);
        feed();
        RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Stick motion does not steal Select capture");
        joystick.button(8, true);
        const auto pressed = feed();
        RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "L3 click reaches wizard: " + std::string(name));
        const auto expectedL3 = mapped && includeClicks ? PhysicalControl::fromButton(PhysicalButton::LeftStick) : PhysicalControl::fromRawButton(8);
        RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::Select) == expectedL3, "Distinct L3 identity is captured");
        const auto eventsForClick = std::count_if(pressed.wizardEvents.begin(), pressed.wizardEvents.end(),
            [&](const auto& event) { return event.pressed && event.control == expectedL3; });
        RB_REQUIRE(eventsForClick == 1, "Mapped click is delivered once, without raw duplication");
        joystick.button(8, false);
        feed();
        RB_REQUIRE(wizard.currentAction()->id == ActionId::Start, "L3 release advances to Start");
        joystick.button(9, true);
        feed();
        joystick.button(9, false);
        feed();
        const auto expectedR3 = mapped && includeClicks ? PhysicalControl::fromButton(PhysicalButton::RightStick) : PhysicalControl::fromRawButton(9);
        RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::Start) == expectedR3 &&
            wizard.workingProfile().bindingFor(ActionId::Select) == expectedL3,
            "R3 Start and L3 Select coexist without raw button alias conflicts");
        // Arbitrary extra HID buttons must be capturable too, including buttons past the old 12-button limit.
        wizard.retestAction(ActionId::B);
        joystick.button(15, true);
        feed();
        joystick.button(15, false);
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
        joystick.button(8, true);
        auto navigation = feed();
        RB_REQUIRE(std::any_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Select; }),
            "Configured L3/raw button routes frontend OK");
        joystick.button(8, false);
        feed();
        joystick.button(9, true);
        navigation = feed();
        RB_REQUIRE(std::any_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Back; }),
            "Configured R3/raw button routes frontend Back");
        joystick.button(9, false);
        feed();
        joystick.button(1, true);
        navigation = feed();
        RB_REQUIRE(std::none_of(navigation.uiEvents.begin(), navigation.uiEvents.end(), [](const auto& event) { return event.command == UiCommand::Select; }),
            "Old default OK button stops navigating after reconfiguration");
        joystick.button(1, false);
        feed();
        joystick.disconnect();
        platform.pollEvents(devices);
    };
    exercise("RetroBlast Raw Click Pad", false, false);
    exercise("RetroBlast Partial Click Pad", true, false);
    exercise("RetroBlast Full Click Pad", true, true);
    platform.shutdown();
}

void testHiddenExitResumeLifecycle() {
    using retroblast::host::MockNesCore;
    const auto root = std::filesystem::current_path() / "build" / "resume-frontend-test";
    std::filesystem::remove_all(root);
    const auto rom = makeSyntheticNesRom(0x73);
    const auto romPath = root / "Resume.nes";
    RB_REQUIRE(writeFileAtomic(romPath, rom.data(), rom.size()), "Write synthetic resume fixture");
    LaunchOptions options;
    options.dataDirOverride = root / "data";
    options.initialRomPath = romPath;
    options.corePathOverride = root / "not-a-core";
    RB_REQUIRE(writeTextAtomic(options.corePathOverride, "not a dynamic library"), "Force deterministic headless mock backend");
    options.hidden = true;
    options.headlessFrames = 1;
    SaveManager saves(StorageLayout::fromSingleRoot(options.dataDirOverride));
    std::string gameId;
    SaveStateRecord resume;
    std::vector<std::uint8_t> manualBytes;
    const auto pause = [](TvFrontendApp& app) { app.dispatchUiEvent({UiCommand::Menu, 0, true}); };
    const auto close = [](TvFrontendApp& app) {
        app.dispatchUiEvent({UiCommand::Up, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true});
    };
    {
        MockNesCore::resetState();
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error) && settledScreen(app) == TvScreen::Playing, "Start resume lifecycle fixture: " + error);
        gameId = app.libraryIndex().gamesForConsole(ConsoleId::Nes).front().identity.gameId;
        pause(app);
        RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, gameId).empty(), "Pausing does not create visible saves");
        app.dispatchUiEvent({UiCommand::Down, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(readFileBytes(saves.saveStatePath(ConsoleId::Nes, gameId, 0), manualBytes), "Create explicit manual save");
        RB_REQUIRE(saves.archiveSaveState(ConsoleId::Nes, gameId, 0, "Manual"), "Protect manual state in archive");
        MockNesCore::state().frameCounter = 100000;
        MockNesCore::state().batteryRam[0] = 0x9a;
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        pause(app);
        close(app);
        RB_REQUIRE(app.currentScreen() == TvScreen::ConsoleLibrary &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).empty() && saves.listArchivedSaveStates(ConsoleId::Nes, gameId).size() == 1,
            "Close stores no visible Recent entry and retains the manual archive");
        const auto saved = saves.readResumeState(ConsoleId::Nes, gameId, "fceumm",
            app.libraryIndex().gamesForConsole(ConsoleId::Nes).front().identity.contentSha256, "0.1-test", &error);
        RB_REQUIRE(saved.has_value(), "Close stores a hidden compatible resume: " + error);
        resume = *saved;
        app.shutdown();
    }
    const auto path = saves.resumeStatePath(ConsoleId::Nes, gameId, "fceumm");
    {
        MockNesCore::resetState();
        auto browseOptions = options;
        browseOptions.initialRomPath.clear();
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(browseOptions, &error), "Initialize prepare/cancel resume test: " + error);
        app.openFileBrowser(ConsoleId::Nes, "fceumm");
        RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(romPath)) &&
            settledScreen(app) == TvScreen::AssignControllers && std::filesystem::exists(path),
            "Preparing ROM and reaching assignment does not consume resume");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(std::filesystem::exists(path), "Backing out of assignment retains resume");
        app.deviceRegistry().registerDevice(retroblast::input::keyboardController(0));
        app.openFileBrowser(ConsoleId::Nes, "fceumm");
        RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(romPath)) &&
            settledScreen(app) == TvScreen::AssignControllers, "Prepare again for late start cancellation");
        app.dispatchUiEvent({UiCommand::Left, retroblast::input::kKeyboardControllers[0], false});
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(app.currentScreen() == TvScreen::Loading, "Starting session remains asynchronous");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (app.emulationHost().state() != retroblast::host::HostState::GameLoadedPaused &&
            std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        RB_REQUIRE(app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "Worker loads the game before the UI commits the start");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        waitForLoading(app);
        RB_REQUIRE(std::filesystem::exists(path), "Cancelling a loaded-but-not-started game does not consume resume");
        app.shutdown();
        RB_REQUIRE(std::filesystem::exists(path), "Assignment cancellation and shutdown retain the unconsumed resume");
    }
    {
        MockNesCore::resetState();
        const auto otherRom = makeSyntheticNesRom(0x74);
        auto otherOptions = options;
        otherOptions.initialRomPath = root / "Other.nes";
        RB_REQUIRE(writeFileAtomic(otherOptions.initialRomPath, otherRom.data(), otherRom.size()), "Write another game fixture");
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(otherOptions, &error) && settledScreen(app) == TvScreen::Playing &&
            std::filesystem::exists(path), "Starting another game leaves the original game's resume intact");
        app.shutdown();
    }
    {
        MockNesCore::resetState();
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error) && settledScreen(app) == TvScreen::Playing, "Restart hidden resume: " + error);
        pause(app);
        RB_REQUIRE(MockNesCore::state().frameCounter >= 100000 && MockNesCore::state().batteryRam[0] == 0x9a &&
            !std::filesystem::exists(path) && saves.listSaveStateSlots(ConsoleId::Nes, gameId).empty(),
            "Next successful start restores and consumes hidden resume without a load-history checkpoint");
        app.shutdown();
        RB_REQUIRE(std::filesystem::exists(path), "Normal shutdown creates the next hidden resume");
    }
    for (int failure = 0; failure < 3; ++failure) {
        auto bad = resume;
        std::string error;
        if (failure == 0) RB_REQUIRE(writeTextAtomic(path, "corrupt"), "Seed corrupt hidden resume");
        else {
            if (failure == 1) bad.metadata.coreVersion = "incompatible";
            else bad.coreState = {1};
            RB_REQUIRE(saves.writeResumeState(ConsoleId::Nes, bad, &error), "Seed rejected hidden resume: " + error);
        }
        MockNesCore::resetState();
        TvFrontendApp app;
        RB_REQUIRE(app.initialize(options, &error) && settledScreen(app) == TvScreen::Playing, "Failed resume starts fresh without prompting: " + error);
        pause(app);
        RB_REQUIRE(app.statusBanner().find("STARTED FRESH") != std::string::npos && !std::filesystem::exists(path) &&
            MockNesCore::state().frameCounter < 100000 && MockNesCore::state().batteryRam[0] == 0x9a,
            "Fresh fallback warns, consumes resume only after start and preserves battery progress");
        RB_REQUIRE(MockNesCore::state().initCount == (failure == 2 ? 2 : 1) &&
            MockNesCore::state().loadCount == (failure == 2 ? 2 : 1),
            "Unserialize failure fully recreates the core and reloads ROM instead of continuing mutated state");
        std::vector<std::uint8_t> after;
        RB_REQUIRE(readFileBytes(saves.saveStatePath(ConsoleId::Nes, gameId, 0), after) && after == manualBytes &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).empty(), "Fallback preserves manual archive bytes and creates no history");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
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
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Start game directly");
        gameId = app.libraryIndex().gamesForConsole(ConsoleId::Nes)[0].identity.gameId;
        retroblast::input::DeviceIdentity pad;
        pad.runtimeId = 601;
        pad.controllerTypeKey = "hotplug_pad";
        pad.individualDeviceKey = "hotplug_unique";
        pad.baseName = "New Gamepad";
        app.dispatchDeviceConnected(pad);
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup &&
            app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "New controller immediately pauses game for navigation setup");
        auto secondPad = pad;
        secondPad.runtimeId = 602;
        secondPad.individualDeviceKey = "second_hotplug_unique";
        app.dispatchDeviceConnected(secondPad);
        const auto pausedAt = app.emulationHost().emulatedFrameCount();
        for (auto button : {retroblast::input::PhysicalButton::LeftStick, retroblast::input::PhysicalButton::RightStick,
            retroblast::input::PhysicalButton::DPadUp, retroblast::input::PhysicalButton::DPadDown,
            retroblast::input::PhysicalButton::DPadLeft, retroblast::input::PhysicalButton::DPadRight, retroblast::input::PhysicalButton::Touchpad}) {
            app.dispatchControllerEvent({601, retroblast::input::PhysicalControl::fromButton(button), true, 1});
            app.updateControllerMapping(retroblast::input::MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({601, retroblast::input::PhysicalControl::fromButton(button), false, 0});
        }
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup && app.emulationHost().emulatedFrameCount() == pausedAt,
            "Queued controllers each complete navigation while the game stays paused");
        for (auto button : {retroblast::input::PhysicalButton::South, retroblast::input::PhysicalButton::East,
            retroblast::input::PhysicalButton::DPadUp, retroblast::input::PhysicalButton::DPadDown,
            retroblast::input::PhysicalButton::DPadLeft, retroblast::input::PhysicalButton::DPadRight, retroblast::input::PhysicalButton::Guide}) {
            app.dispatchControllerEvent({602, retroblast::input::PhysicalControl::fromButton(button), true, 1});
            app.updateControllerMapping(retroblast::input::MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerEvent({602, retroblast::input::PhysicalControl::fromButton(button), false, 0});
        }
        RB_REQUIRE(settledScreen(app) == TvScreen::AssignControllers &&
            app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "Finishing navigation opens player-side selection with gameplay paused");
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Left, 601, false}); // First pad chooses Player 1.
        app.dispatchUiEvent({UiCommand::Right, 602, false}); // Second pad chooses Player 2.
        app.dispatchUiEvent({UiCommand::Select, 601, false});
        RB_REQUIRE(settledScreen(app) == TvScreen::PauseMenu && app.emulationHost().state() == retroblast::host::HostState::GameLoadedPaused,
            "Player selection returns to pause dialog and does not auto-resume");
        RB_REQUIRE(app.emulationHost().emulatedFrameCount() == pausedAt &&
            retroblast::storage::ProfileStore(layout).loadPortPreferences(ConsoleId::Nes, gameId).size() == 2,
            "Player sides persist without running any frames during the setup sequence");
        send(UiCommand::Select); // Explicit Resume.
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Resume starts gameplay after controller setup");
        for (int i = 0; i < 25; ++i) {
            send(UiCommand::Menu);
            send(UiCommand::Down); // Save.
            send(UiCommand::Select);
            RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Successful save closes pause menu and resumes gameplay");
        }
        auto history = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        RB_REQUIRE(history.size() == 20 && history.front().slotIndex == 24 && history.back().slotIndex == 5,
            "Save action always appends and rotates at default twenty");
        send(UiCommand::Menu);
        app.renderSingleFrame();
        send(UiCommand::Down);
        send(UiCommand::Down); // Load.
        send(UiCommand::Select);
        RB_REQUIRE(settledScreen(app) == TvScreen::LoadHistory, "Load opens a history list");
        app.renderSingleFrame();
        send(UiCommand::Down); // Previous save, not latest.
        send(UiCommand::Select);
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Load a previous save and return directly to game");
        history = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        RB_REQUIRE(history.size() == 20 && history.front().slotIndex == 25,
            "Loading appends a checkpoint of current progress and rotates history");
        send(UiCommand::Menu);
        send(UiCommand::Back);
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Pause Back always resumes directly, independent of parent menus");
        send(UiCommand::Menu);
        for (int i = 0; i < 3; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Reset immediately after Load.
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && app.statusBanner() == "GAME RESET" &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 20,
            "Fourth entry resets and resumes while preserving save history");
        send(UiCommand::Menu);
        for (int i = 0; i < 5; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Close.
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary && app.emulationHost().state() == retroblast::host::HostState::Idle,
            "Sixth in-game entry closes the emulator session");
        RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 20 &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).front().slotIndex == 25,
            "Close neither appends nor deletes any old visible history");
        send(UiCommand::Select); // NES.
        for (int i = 0; i < 3; ++i) send(UiCommand::Down);
        send(UiCommand::Select); // Settings.
        RB_REQUIRE(settledScreen(app) == TvScreen::EmulatorSettings, "Per-emulator settings available outside game");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 1 &&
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
        RB_REQUIRE(settledScreen(app) == TvScreen::LoadHistory && app.statusBanner().find("incompatible") != std::string::npos &&
            saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 2,
            "Incompatible states are rejected before creating a checkpoint or deleting history");
        send(UiCommand::Back); // Pause menu.
        send(UiCommand::Back); // Game.
        send(UiCommand::Menu);
        for (int i = 0; i < 4; ++i) send(UiCommand::Down);
        send(UiCommand::Select);
        RB_REQUIRE(settledScreen(app) == TvScreen::Cheats, "Fifth in-game entry opens cheats for active game");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::PauseMenu, "Cheats returns to in-game menu");
        send(UiCommand::Back);
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Back resumes after nested Cheats screen");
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
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup, "Unknown controller immediately opens navigation configuration");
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
        captureNavigationDirections(app,501);
        RB_REQUIRE(store.loadNavigationProfiles().empty(), "Navigation waits for menu hotkey after OK and Back");
        tap(501, PhysicalButton::Touchpad);
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup && store.loadNavigationProfiles().size() == 1,
            "Second new controller is configured next without overwriting first");
        tap(502, PhysicalButton::South);
        tap(502, PhysicalButton::East);
        captureNavigationDirections(app,502);
        tap(502, PhysicalButton::Guide);
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary && store.loadNavigationProfiles().size() == 2 && store.loadProfiles().empty(),
            "Navigation setup finishes independently of emulator/game mappings");
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Right, 501, false});
        app.dispatchUiEvent({UiCommand::Down, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup, "Home Actions exposes Reconfigure Navigation below Settings");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(store.loadNavigationProfiles()[0].ok == PhysicalButton::LeftStick, "Cancel preserves previous navigation");
        app.dispatchUiEvent({UiCommand::Select, 501, false}); // Reconfigure again.
        tap(501, PhysicalButton::LeftStick);
        tap(501, PhysicalButton::RightStick);
        captureNavigationDirections(app,501);
        app.dispatchControllerInputBatch({{501, PhysicalControl::fromButton(PhysicalButton::Back), true, 1},
            {501, PhysicalControl::fromButton(PhysicalButton::Start), true, 1}}, {{UiCommand::Back, 501, false}, {UiCommand::Start, 501, false}});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.renderSingleFrame();
        app.dispatchControllerEvent({501, PhysicalControl::fromButton(PhysicalButton::Back), false, 0});
        RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup && store.loadNavigationProfiles()[0].menuShortcut ==
            std::vector<PhysicalButton>({PhysicalButton::Touchpad}), "Hotkey capture waits for every button to release and consumes menu actions");
        app.dispatchControllerEvent({501, PhysicalControl::fromButton(PhysicalButton::Start), false, 0});
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary && store.loadNavigationProfiles()[0].menuShortcut ==
            std::vector<PhysicalButton>({PhysicalButton::Back, PhysicalButton::Start}), "Record combination directly in navigation without a type selector");

        app.dispatchUiEvent({UiCommand::Left, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        app.dispatchUiEvent({UiCommand::Down, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false});
        app.dispatchUiEvent({UiCommand::Select, 501, false}); // No optional stick.
        RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard, "Configure gameplay after setting a navigation hotkey combination");
        tap(501, PhysicalButton::LeftStick);
        tap(501, PhysicalButton::RightStick);
        captureNavigationDirections(app,501);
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
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary, "Known controller reconnects with saved navigation");
        app.shutdown();
    }
    {
        TvFrontendApp app;
        std::string err;
        RB_REQUIRE(app.initialize(options, &err), "Restart navigation app: " + err);
        app.dispatchDeviceConnected(first);
        RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary, "Navigation configuration survives app restart");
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
    kit2d::testing::VirtualController joystick("RetroBlast PS4 Touchpad Test", 16, 0, 0,
        "a:b0,b:b1,start:b7,touchpad:b14,");
    const auto id = joystick.id();
    platform.pollEvents(devices);
    RB_REQUIRE(devices.isConnected(id), "Discover touchpad-capable controller");
    MenuShortcutCapture capture;
    capture.begin(id, false, devices.stateOf(id));
    auto poll = [&]() {
        const auto frame = platform.pollEvents(devices);
        for (const auto& event : frame.wizardEvents) capture.handleEvent(event);
        return frame;
    };
    joystick.touchpadContact();
    poll();
    RB_REQUIRE(capture.active() && capture.buttons().empty(), "Finger contact alone does not trigger a button shortcut");
    joystick.button(14, true);
    const auto press = poll();
    const auto touchpad = PhysicalControl::fromButton(PhysicalButton::Touchpad);
    RB_REQUIRE(std::count_if(press.wizardEvents.begin(), press.wizardEvents.end(), [&](const auto& event) {
        return event.pressed && event.control == touchpad;
    }) == 1, "Touchpad click is delivered once under its dedicated identity");
    RB_REQUIRE(capture.active() && !capture.completed(), "Wait for touchpad release before saving shortcut");
    joystick.button(14, false);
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
    joystick.button(14, true);
    poll();
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Persisted touchpad shortcut opens in-game menu");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Holding touchpad does not repeatedly trigger menu");
    joystick.button(14, false);
    poll();
    joystick.disconnect();
    platform.pollEvents(devices);
    platform.shutdown();
    std::filesystem::remove_all(root);
}

void testAnalogStickCenterRelease() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    retroblast::platform::TvPlatform platform;
    retroblast::platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize analog release test: " + error);
    for (bool mapped : {false, true}) {
        kit2d::testing::VirtualController joystick(
            mapped ? "RetroBlast Mapped Analog Release" : "RetroBlast Raw Analog Release", 2, 4, 0,
            mapped ? "a:b0,b:b1,leftx:a0,lefty:a1,rightx:a2,righty:a3," : "");
        const auto id = joystick.id();
        platform.pollEvents(devices);
        RB_REQUIRE(devices.isConnected(id), "Discover analog controller");
        NesAdapter nes;
        MappingWizard wizard;
        wizard.begin(nes, *devices.findIdentity(id), MappingProfile::createDefaultForConsole(ConsoleId::Nes), false, true);
        for (int step = 0; step < 8; ++step) RB_REQUIRE(wizard.skipCurrent(), "Keep digital buttons before analog steps");
        auto move = [&](int axis, std::int16_t value) {
            joystick.axis(axis, value);
            const auto frame = platform.pollEvents(devices);
            for (const auto& event : frame.wizardEvents) wizard.handleEvent(event);
        };
        const ActionId actions[] = {ActionId::AnalogUp, ActionId::AnalogDown, ActionId::AnalogLeft, ActionId::AnalogRight};
        for (int direction = 0; direction < 4; ++direction) {
            RB_REQUIRE(wizard.currentAction()->id == actions[direction], "Analog prompts remain in sequence");
            const int axis = direction < 2 ? 1 : 0;
            const std::int16_t sign = direction % 2 == 0 ? -1 : 1;
            move(axis, static_cast<std::int16_t>(sign * 30000));
            RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Full movement begins hold");
            wizard.tick(MappingWizard::Clock::now() + std::chrono::seconds(2));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "Completed movement hold waits for neutral");
            move(axis, static_cast<std::int16_t>(sign * 15000));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease && wizard.currentStepIndex() == static_cast<std::size_t>(9 + direction),
                "Partial return cannot advance to the next direction");
            move(axis, static_cast<std::int16_t>(-sign * 1000));
            RB_REQUIRE(wizard.state() == WizardState::WaitingForInput && wizard.currentStepIndex() == static_cast<std::size_t>(9 + direction),
                "Opposite-sign center event releases exactly one captured direction");
        }
        RB_REQUIRE(wizard.currentAction()->id == ActionId::Select, "All four stick directions finish before Select");
        wizard.skipCurrent();
        wizard.skipCurrent();
        RB_REQUIRE(wizard.confirm(), "Analog configuration can finish after actual center events");
        joystick.disconnect();
        platform.pollEvents(devices);
    }
    platform.shutdown();
}

void testControllerMappingAutoSave() {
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
            RB_REQUIRE(settledScreen(app) == TvScreen::NavigationSetup, "New controller interrupts a completed hold awaiting release");
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(key), false, 0}}, {});
            app.dispatchUiEvent({UiCommand::Back, 0, true});
            RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && !app.mappingWizard().awaitingRelease(),
                "Release during navigation setup unlocks the interrupted mapping step");
        }
        const bool finishing = app.mappingWizard().state() == WizardState::Review;
        if (finishing) RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().awaitingRelease(),
            "Completed hold waits for release before saving");
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(key), false, 0}},
            finishing ? std::vector<PlatformUiEvent>{{UiCommand::Back, 701, false}, {UiCommand::Select, 701, false}} : std::vector<PlatformUiEvent>{});
    };
    auto move = [&](PhysicalAxis axis, bool positive) {
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromAxis(axis, positive), true, 1}}, {});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerInputBatch({{701, PhysicalControl::fromAxis(axis, !positive), false, 0.04f}}, {});
    };
    for (int confirmation = 0; confirmation < 4; ++confirmation) {
        ui(UiCommand::Select); // Controller setup page (or start the selected buttons section).
        if (settledScreen(app) == TvScreen::ControllerSetup) {
            ui(UiCommand::Left);
            ui(UiCommand::Select);
        }
        RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard, "Begin full mapping sequence");
        for (auto reserved : {PhysicalButton::Guide}) {
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(reserved), true, 1}}, {{UiCommand::Menu, 701, false}});
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            app.dispatchControllerInputBatch({{701, PhysicalControl::fromButton(reserved), false, 0}}, {});
            RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().currentStepIndex() == 0 &&
                app.mappingWizard().lastStatusMessage().find("Reserved") != std::string::npos,
                "The single-button hotkey cannot be mapped or cancel the wizard");
        }

        for (auto key : {PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight,
            PhysicalButton::West, PhysicalButton::South, PhysicalButton::North, PhysicalButton::East}) button(key);
        RB_REQUIRE(app.mappingWizard().currentAction()->id == ActionId::Select, "Select follows buttons without analog steps");
        button(confirmation == 3 ? PhysicalButton::West : PhysicalButton::LeftStick, UiCommand::Back);
        button(PhysicalButton::RightStick);
        if (confirmation == 3) {
            RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().currentAction()->id == ActionId::B,
                "A missing required binding opens a repair step automatically");
            button(PhysicalButton::RightShoulder);
        }
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && app.mappingWizard().state() == WizardState::Confirmed,
            "Final release saves buttons and exits automatically without an approval press");
        app.renderSingleFrame();
        const auto buttonsSaved = store.loadProfiles();
        ui(UiCommand::Right); // Analog section.
        ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().totalSteps() == 4, "Independent NES stick wizard has four directions");
        move(PhysicalAxis::LeftY, false);
        move(PhysicalAxis::LeftY, true);
        move(PhysicalAxis::LeftX, false);
        move(PhysicalAxis::LeftX, true);
        RB_REQUIRE(app.mappingWizard().state() == WizardState::Confirmed, "Final stick release saves automatically");
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && store.loadProfiles()[0].bindingFor(ActionId::Select) ==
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
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && runningCore(app),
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
        RB_REQUIRE(settledScreen(app) == TvScreen::ArchiveGames, "ZIP with multiple games opens highlighted game picker");
        retroblast::input::DeviceIdentity pad;
        pad.runtimeId = 991;
        pad.controllerTypeKey = "zip_pad";
        pad.individualDeviceKey = "zip_unique";
        app.deviceRegistry().registerDevice(pad);
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Down, 0, true}); // B.nes.
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::AssignControllers, "Selected ZIP game reaches controller assignment");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && runningCore(app),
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
        RB_REQUIRE(settledScreen(app) == TvScreen::AssignControllers && backend->readCount == 1,
            "Selecting remote ROM reads it exactly once");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && runningCore(app) && backend->readCount == 1,
            "Core launches from already-read bytes without materialization or a second download");
        app.dispatchUiEvent({UiCommand::Menu, 0, true});
        for (int i = 0; i < 5; ++i) app.dispatchUiEvent({UiCommand::Down, 0, true});
        app.dispatchUiEvent({UiCommand::Select, 0, true}); // Close.
        app.openFileBrowser(ConsoleId::Nes, "fceumm");
        app.browserController()->openUri(uri);
        open("Collection.zip");
        RB_REQUIRE(settledScreen(app) == TvScreen::ArchiveGames && backend->readCount == 2, "Remote ZIP downloaded once for selection");
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        waitForLoading(app);
        app.dispatchUiEvent({UiCommand::Select, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing && runningCore(app) && backend->readCount == 2,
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
    RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard, "Open controller mapping with shared face buttons");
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
    RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().currentAction()->id == ActionId::A,
        "The navigation OK button can be captured without confirming or leaving the wizard");
    hold(PhysicalButton::South, UiCommand::Back);
    RB_REQUIRE(settledScreen(app) == TvScreen::ControlsWizard && app.mappingWizard().currentStepIndex() == 6,
        "The navigation Back button can be captured without canceling the wizard");
    for (int i = 0; i < 4; ++i) app.dispatchUiEvent({UiCommand::Right, 0, true});
    RB_REQUIRE(app.mappingWizard().state() == WizardState::Confirmed, "Skipping valid existing mappings saves automatically");
    const auto saved = store.loadProfiles();
    RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && saved.size() == 1 &&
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
            for (const auto button : {PhysicalButton::South, PhysicalButton::East, PhysicalButton::DPadUp, PhysicalButton::DPadDown,
                PhysicalButton::DPadLeft, PhysicalButton::DPadRight, PhysicalButton::Guide}) {
                app.dispatchControllerEvent({device.runtimeId, PhysicalControl::fromButton(button), true, 1});
                app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
                app.dispatchControllerEvent({device.runtimeId, PhysicalControl::fromButton(button), false, 0});
            }
        }
        RB_REQUIRE(settledScreen(app) == TvScreen::AssignControllers, "Navigation setup opens player assignment");
        app.dispatchUiEvent({UiCommand::Left, first.runtimeId, false});
        if (scenario != 2) app.dispatchUiEvent({UiCommand::Right, second.runtimeId, false});
        app.dispatchUiEvent({UiCommand::Select, first.runtimeId, false});
        RB_REQUIRE(settledScreen(app) == TvScreen::PauseMenu, "Player assignment returns to paused game");
        auto send = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
        app.renderSingleFrame();
        for (int i = 0; i < 5; ++i) send(UiCommand::Down);
        if (scenario != 0) {
            send(UiCommand::Select);
            RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary,
                "Incomplete or unassigned stick mappings add no pause option; Close remains sixth");
            RB_REQUIRE(store.loadProfiles().size() == 1, "Hidden option cannot create an accidental controller override");
        } else {
            const auto frame = app.emulationHost().emulatedFrameCount();
            auto reload = [&]() { ProfileStoreMemory profiles; profiles.replaceAll(store.loadProfiles()); return profiles; };
            send(UiCommand::Left);
            auto profiles = reload();
            RB_REQUIRE(!profiles.resolve(ConsoleId::Nes, first).analogDpadEnabled && !profiles.resolve(ConsoleId::Nes, first).analogEnabled &&
                profiles.resolve(ConsoleId::Nes, second).analogDpadEnabled && profiles.resolve(ConsoleId::Nes, second).analogEnabled,
                "Player 1 opt-out persists without changing an identical Player 2 controller");
            RB_REQUIRE(profiles.resolve(ConsoleId::Nes, first).bindings == saved.bindings,
                "Switching off keeps all saved stick and gameplay bindings");
            send(UiCommand::Right);
            RB_REQUIRE(reload().resolve(ConsoleId::Nes, first).analogDpadEnabled && reload().resolve(ConsoleId::Nes, first).analogEnabled,
                "Right explicitly enables analog gameplay");
            send(UiCommand::Select);
            RB_REQUIRE(!reload().resolve(ConsoleId::Nes, first).analogDpadEnabled && !reload().resolve(ConsoleId::Nes, first).analogEnabled,
                "OK disables analog gameplay");
            send(UiCommand::Down);
            send(UiCommand::Select);
            profiles = reload();
            RB_REQUIRE(!profiles.resolve(ConsoleId::Nes, first).analogDpadEnabled && !profiles.resolve(ConsoleId::Nes, second).analogDpadEnabled,
                "Second player's row controls only their own saved preference");
            RB_REQUIRE(settledScreen(app) == TvScreen::PauseMenu && app.emulationHost().emulatedFrameCount() == frame,
                "Changing preferences keeps gameplay paused");
            app.renderSingleFrame();
            send(UiCommand::Back);
            RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Back still resumes directly after changing analog navigation");
            send(UiCommand::Menu); send(UiCommand::Up); send(UiCommand::Select);
            RB_REQUIRE(settledScreen(app) == TvScreen::ConsoleLibrary, "Close remains last with analog rows present");
        }
        app.shutdown();
        std::filesystem::remove_all(root);
    }
}

void testTwoSectionControllerPageAndIndependentWizards() {
    using namespace retroblast::input;
    const float partial = ControllerDiagram::advanceTilt(0, 0.1f, ConsoleId::Snes, ActionId::L);
    RB_REQUIRE(partial > 0 && partial < 1, "Shoulder view animates instead of snapping");
    RB_REQUIRE(ControllerDiagram::advanceTilt(partial, 0.2f, ConsoleId::PlayStation, ActionId::R2) == 1,
               "Consecutive shoulder prompts continue the rotation");
    RB_REQUIRE(ControllerDiagram::advanceTilt(1, 0.25f, ConsoleId::Gba, ActionId::Start) == 0 &&
               ControllerDiagram::advanceTilt(0, 0.25f, ConsoleId::Genesis, ActionId::R) == 0,
               "Face buttons return to front; Genesis C is not a shoulder");
    for (const auto [console, index] : {std::pair{ConsoleId::Nes, 0}, std::pair{ConsoleId::Snes, 1},
        std::pair{ConsoleId::Genesis, 2}, std::pair{ConsoleId::PlayStation, 4}, std::pair{ConsoleId::N64, 3}, std::pair{ConsoleId::Gba, 5}}) {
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
            captureControllerUi(app, std::string(consoleKey(console)) + "_" + name);
        };
        for (int i = 0; i < index; ++i) ui(UiCommand::Down);
        ui(UiCommand::Select); ui(UiCommand::Down); ui(UiCommand::Select);
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup, "Open the shared two-section page");
        capture("overview");
        ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().section() == MappingSection::Buttons && std::none_of(app.mappingWizard().actions().begin(), app.mappingWizard().actions().end(),
            [](const auto& action) { return action.isAnalog || action.id == ActionId::L3 || action.id == ActionId::R3; }),
            "Upper wizard contains no stick movement or stick clicks");
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup, "Cancel buttons returns to the shared page");
        ui(UiCommand::Down); ui(UiCommand::Select);
        RB_REQUIRE(app.mappingWizard().section() == MappingSection::Analog && app.mappingWizard().currentAction()->id == ActionId::AnalogUp,
            "Lower wizard starts separately at stick Up");
        RB_REQUIRE(app.mappingWizard().totalSteps() == (console == ConsoleId::PlayStation ? 8 : 4) &&
            std::all_of(app.mappingWizard().actions().begin(), app.mappingWizard().actions().end(), [](const auto& action) { return action.isAnalog; }),
            "Analog setup finishes after directions without L3/R3 prompts");
        app.dispatchControllerEvent({pad.runtimeId, PhysicalControl::fromAxis(PhysicalAxis::LeftY, false), true, 1});
        app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
        app.dispatchControllerEvent({pad.runtimeId, PhysicalControl::fromAxis(PhysicalAxis::LeftY, false), false, 0});
        app.dispatchUiEvent({UiCommand::Back, 0, true});
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && store.loadProfiles().empty(),
            "Cancelling a partially completed analog wizard keeps the saved controller unchanged");
        ui(UiCommand::Select);
        capture("analog");
        const auto originalButtons = app.mappingWizard().originalProfile();
        while (settledScreen(app) == TvScreen::ControlsWizard) {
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
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && app.mappingWizard().state() == WizardState::Confirmed,
            "Saving sticks returns automatically to the same page");
        const auto analogSaved = store.loadProfiles().front();
        RB_REQUIRE(analogSaved.bindingFor(ActionId::A) == originalButtons.bindingFor(ActionId::A) && analogSaved.hasAnalogDpadBindings(),
            "Analog-only save preserves button inputs and persists the stick");
        if (isGameBoyFamily(console)) {
            for (const auto model : kGameBoyConsoles) {
                const auto saved = store.loadProfiles();
                const auto found = std::find_if(saved.begin(), saved.end(), [&](const auto& profile) { return profile.console == model; });
                RB_REQUIRE(found != saved.end() && found->bindingFor(ActionId::AnalogUp) == analogSaved.bindingFor(ActionId::AnalogUp),
                    "Shared stick setup applies to GB, GBC and GBA");
            }
        }
        ui(UiCommand::Up); ui(UiCommand::Select);
        capture("buttons");
        while (settledScreen(app) == TvScreen::ControlsWizard) {
            const auto action = app.mappingWizard().currentAction();
            if (action && (action->id == ActionId::R || action->id == ActionId::L2)) {
                app.updateControllerMapping(MappingWizard::Clock::now(), 0.25f);
                capture(action->displayName);
            }
            app.dispatchUiEvent({UiCommand::Right, 0, true});
        }
        const auto buttonsSaved = store.loadProfiles().front();
        RB_REQUIRE(settledScreen(app) == TvScreen::ControllerSetup && buttonsSaved.bindingFor(ActionId::AnalogUp) == analogSaved.bindingFor(ActionId::AnalogUp) &&
            buttonsSaved.bindingFor(ActionId::RightAnalogUp) == analogSaved.bindingFor(ActionId::RightAnalogUp), "Saving buttons preserves both analog sticks");
        if (console == ConsoleId::PlayStation) {
            app.updateControllerMapping(MappingWizard::Clock::now(), 0.25f);
            kit2d::testing::resizeWindow(1920, 1080);
            capture("1080p");
            kit2d::testing::resizeWindow(1280, 720);
        }
        app.shutdown();
        std::filesystem::remove_all(root);
    }
}

void testUnifiedGameBoyMenu() {
    using namespace retroblast::storage;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_gameboy_family_menu";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root / "data");
    RB_REQUIRE(layout.ensureDirectories(), "Prepare handheld storage");
    CoreStorageConfig config(layout);
    const std::vector<std::uint8_t> gb(16384, 11), gbc(16384, 12), gba(32768, 13);
    struct Model { ConsoleId console; const char* core; const char* file; const std::vector<std::uint8_t>* bytes; };
    const Model models[] {{ConsoleId::GameBoy,"mgba-gb","A.gb",&gb},
        {ConsoleId::GameBoyColor,"mgba-gbc","B.GBC",&gbc}, {ConsoleId::Gba,"mgba","C.gba",&gba}};
    for (const auto& model : models) {
        const auto dir = root / model.core;
        std::filesystem::create_directories(dir);
        RB_REQUIRE(writeFileAtomic(dir / model.file, model.bytes->data(), model.bytes->size()), "Write original handheld fixture");
        config.setCoreRomsFolder(model.core, dir.string());
    }
    RB_REQUIRE(config.save(), "Persist separate existing handheld folders");
    const auto gbId = sha256Hex(gb).substr(0,16);
    SaveManager saves(layout);
    RB_REQUIRE(saves.writeBatterySave(ConsoleId::GameBoy, gbId, {7,8,9}), "Preserve a previous GB save");
    LaunchOptions options;
    options.dataDirOverride = layout.persistentRoot; options.hidden = true; options.headlessFrames = 1;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize combined handheld menu: " + error);
    auto ui = [&](UiCommand command) { app.dispatchUiEvent({command,0,true}); };
    for (int i=0;i<6;++i) ui(UiCommand::Down);
    ui(UiCommand::Select);
    RB_REQUIRE(settledScreen(app)==TvScreen::ConsoleMenu && app.selectedConsole() == ConsoleId::Nes,
        "Six console entries wrap directly to NES without a bottom navigation entry");
    ui(UiCommand::Back); ui(UiCommand::Up);
    ui(UiCommand::Select);
    RB_REQUIRE(app.selectedConsole()==ConsoleId::Gba && settledScreen(app)==TvScreen::ConsoleMenu, "One Game Boy menu uses the full GBA control layout");
    for (int i=0;i<3;++i) ui(UiCommand::Down);
    ui(UiCommand::Select); ui(UiCommand::Right);
    for (const auto console : kGameBoyConsoles)
        RB_REQUIRE(app.emulatorSettings().saveLimit(console)==21, "New save-history settings apply to the whole handheld family");
    ui(UiCommand::Back); ui(UiCommand::Up); ui(UiCommand::Select); ui(UiCommand::Right);
    std::string sharedVideo;
    RB_REQUIRE(readFileText(layout.profilesDir()/"video_mgba.rbcfg",sharedVideo), "Save common handheld video options");
    for (const auto* core : {"mgba-gb","mgba-gbc"}) {
        std::string video;
        RB_REQUIRE(readFileText(layout.profilesDir()/(std::string("video_")+core+".rbcfg"),video) && video==sharedVideo,
            "Video options apply to all handheld core aliases");
    }
    ui(UiCommand::Back); ui(UiCommand::Up); ui(UiCommand::Up);
    ui(UiCommand::Select);
    RB_REQUIRE(settledScreen(app)==TvScreen::ConsoleGames, "Open the combined game list");
    for (const auto& model : models) {
        RB_REQUIRE(app.libraryIndex().gamesForConsole(model.console).size()==1, "Existing model library remains indexed");
        RB_REQUIRE(app.coreStorageConfig().coreRomsFolder(model.core)==config.coreRomsFolder(model.core), "Existing source folders are retained");
    }
    for (int i=0;i<3;++i) ui(UiCommand::Down);
    RB_REQUIRE(app.focusedGameIndex() == 0, "Combined game list wraps through games without trailing source actions");
    ui(UiCommand::Right);
    ui(UiCommand::Select);
    RB_REQUIRE(settledScreen(app)==TvScreen::FileBrowser &&
        app.browserController()->mode() == kitfs::ui::BrowserMode::SelectDirectory,
        "Combined game list Actions offers the source directory picker");
    ui(UiCommand::Menu);
    for (const auto& model : models) {
        app.openFileBrowser(ConsoleId::Gba,"mgba");
        RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(root/model.core/model.file)), "Select handheld ROM");
        RB_REQUIRE(settledScreen(app)==TvScreen::AssignControllers && app.selectedConsole()==model.console,
            "Launch resolves the original model and its save location");
        ui(UiCommand::Back);
    }
    RB_REQUIRE(saves.readBatterySave(ConsoleId::GameBoy,gbId)==std::vector<std::uint8_t>({7,8,9}), "Merged menu preserves old GB save data");
    const auto mixed=root/"common";
    std::filesystem::create_directories(mixed);
    for (const auto& model : models)
        RB_REQUIRE(writeFileAtomic(mixed/model.file,model.bytes->data(),model.bytes->size()), "Write mixed source directory");
    const auto zip=retroblast::test::makeZip({{"First.gb",gb,false},{"Second.gbc",gbc,true},{"Third.gba",gba,true}});
    RB_REQUIRE(writeFileAtomic(mixed/"Collection.zip",zip.data(),zip.size()), "Write mixed-model ZIP");
    RB_REQUIRE(app.setCoreRomsFolderAndScan("mgba",mixed.string(),&error), "Select common GB/GBC/GBA source: "+error);
    for (const auto& model : models)
        RB_REQUIRE(app.coreStorageConfig().coreRomsFolder(model.core)==kitfs::Uri::fromLocalPath(mixed).toString(), "New source applies to all handheld filters");
    app.openFileBrowser(ConsoleId::Gba,"mgba");
    RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(mixed/"Collection.zip")), "Open handheld ZIP");
    RB_REQUIRE(settledScreen(app)==TvScreen::ArchiveGames, "Mixed-model ZIP opens one game picker");
    for (const auto& model : models) {
        const auto games=app.libraryIndex().gamesForConsole(model.console);
        RB_REQUIRE(std::count_if(games.begin(),games.end(),[](const auto& game) { return !game.identity.archiveMember.empty(); })==1,
            "ZIP members retain their own console identity");
    }
    ui(UiCommand::Down); ui(UiCommand::Select);
    RB_REQUIRE(settledScreen(app)==TvScreen::AssignControllers && app.selectedConsole()==ConsoleId::GameBoyColor,
        "A GBC member launched from the merged ZIP keeps GBC controller/save settings");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testAcceleratedN64LaunchAndPresentation() {
    const auto root = std::filesystem::temp_directory_path() /
        ("retroblast_n64_gpu_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto rom = retroblast::test::makeN64FramebufferRom();
    RB_REQUIRE(writeFileAtomic(root / "Homebrew.z64", rom.data(), rom.size()), "Write original N64 fixture");
    LaunchOptions options;
    options.dataDirOverride = root / "data";
    options.initialRomPath = root / "Homebrew.z64";
    options.hidden = true;
    options.headlessFrames = 1;
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Initialize N64 GPU launch: " + error);
        RB_REQUIRE(settledScreen(app) == TvScreen::Playing, "Next launches from the original ROM location");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (app.emulationHost().emulatedFrameCount() < 3 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        RB_REQUIRE(app.emulationHost().emulatedFrameCount() >= 3 && !app.emulationHost().isShutdownRequested(),
                   "N64 runs on the background gameplay thread");
        app.renderSingleFrame();
        if (const auto* capture = std::getenv("RETROBLAST_CAPTURE_N64_UI"))
            kit2d::testing::saveFrame(capture);
        app.dispatchUiEvent({UiCommand::Menu,0,true});
        RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu, "Pause after a hardware frame");
        app.renderSingleFrame();
        app.dispatchUiEvent({UiCommand::Back,0,true});
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Resume hardware rendering after the UI overlay");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testResponsiveRomLoading() {
    using namespace retroblast::input;
    for (int mode=0;mode<3;++mode) {
        const auto root=std::filesystem::temp_directory_path()/("retroblast_loading_"+std::to_string(mode));
        std::filesystem::remove_all(root);
        LaunchOptions options; options.dataDirOverride=root; options.hidden=true; options.headlessFrames=1;
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options,&error),"Initialize loading test: "+error);
        auto backend=std::make_shared<ProtectedMockRemoteFtp>();
        std::promise<void> release;
        const auto gate=release.get_future().share();
        std::atomic<bool> entered {false};
        backend->beforeRead=[&,gate]() {
            entered.store(true);
            gate.wait_for(std::chrono::seconds(5));
            if(mode==1) throw std::runtime_error("SIMULATED ROM READ FAILURE");
        };
        app.fileSystem().registerBackend("ftp",backend);
        const auto endpoint=*kitfs::Uri::parse("ftp://nas.test/");
        kitfs::Credentials creds; creds.username="retro"; creds.password="blast";
        app.fileSystem().credentials().setForUri(endpoint,creds);
        app.openFileBrowser(ConsoleId::Nes,"fceumm");
        DeviceIdentity pad; pad.runtimeId=730; pad.controllerTypeKey="loading_pad"; pad.individualDeviceKey="loading_test";
        app.deviceRegistry().registerDevice(pad);
        const auto before=std::chrono::steady_clock::now();
        RB_REQUIRE(app.browserController()->requestOpenFile(*kitfs::Uri::parse("ftp://nas.test/RemoteQuest.nes")),"Request slow ROM");
        RB_REQUIRE(app.currentScreen()==TvScreen::Loading && app.isLoading() &&
            std::chrono::steady_clock::now()-before<std::chrono::milliseconds(300),"Selecting a slow ROM returns immediately to a loading screen");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(!entered.load() && std::chrono::steady_clock::now()<deadline) std::this_thread::yield();
        RB_REQUIRE(entered.load(),"ROM read runs on background worker");
        const auto renderAt=std::chrono::steady_clock::now();
        for(int i=0;i<4;++i) { app.updateLoading(); app.renderSingleFrame(); }
        RB_REQUIRE(app.currentScreen()==TvScreen::Loading &&
            std::chrono::steady_clock::now()-renderAt<std::chrono::milliseconds(300),"Loading screen keeps rendering while I/O is blocked");
        if(mode==0) {
            app.dispatchUiEvent({UiCommand::Back,0,true});
            RB_REQUIRE(app.isLoading(),"Back accepts cancellation without blocking on the current read");
        }
        release.set_value();
        waitForLoading(app);
        if(mode<2) {
            RB_REQUIRE(app.currentScreen()==TvScreen::ConsoleLibrary && app.libraryIndex().gamesForConsole(ConsoleId::Nes).empty(),
                "Cancellation/read failure returns safely without committing a half-loaded game");
            RB_REQUIRE(app.statusBanner().find(mode==0?"CANCELLED":"SIMULATED")!=std::string::npos,"Loading errors and cancellation are visible");
        } else {
            RB_REQUIRE(app.currentScreen()==TvScreen::AssignControllers,"Completed read proceeds to player assignment");
            app.dispatchUiEvent({UiCommand::Left,pad.runtimeId,false});
            app.dispatchUiEvent({UiCommand::Select,0,true});
            RB_REQUIRE(app.currentScreen()==TvScreen::Loading,"Core initialization also uses the loading screen");
            waitForLoading(app);
            RB_REQUIRE(app.currentScreen()==TvScreen::Playing && backend->readCount==1,"Core starts from the prepared data without downloading it again");
        }
        app.shutdown(); std::filesystem::remove_all(root);
    }
}

void testHeldMenuNavigation() {
    MenuNavigationRepeat repeat;
    const auto start = MenuNavigationRepeat::TimePoint{};
    const PlatformUiEvent down {UiCommand::Down, 42, false};
    const PlatformUiEvent up {UiCommand::Up, 42, false};
    auto tick = [&](int milliseconds, const std::vector<PlatformUiEvent>& held,
                    const std::vector<PlatformUiEvent>& presses = {}, bool enabled = true) {
        return repeat.update(held, presses, start + std::chrono::milliseconds(milliseconds), enabled);
    };
    RB_REQUIRE(tick(0, {down}, {down}).empty(), "Initial press is handled once without a duplicate repeat");
    RB_REQUIRE(tick(349, {down}).empty(), "Brief presses do not repeat");
    auto events = tick(350, {down});
    RB_REQUIRE(events.size() == 1 && events[0].command == UiCommand::Down && events[0].sourceDeviceId == 42,
        "Held direction repeats after the initial delay with the original controller identity");
    RB_REQUIRE(tick(434, {down}).empty() && tick(435, {down}).size() == 1, "Held movement repeats every 85 ms");
    RB_REQUIRE(tick(5000, {down}).size() == 1 && tick(5000, {down}).empty(), "Slow frames do not build up a backlog");
    RB_REQUIRE(tick(5085, {}).empty() && tick(9000, {}).empty(), "Releasing stops movement immediately");
    RB_REQUIRE(tick(9100, {down}, {down}).empty() && tick(9449, {down}).empty(), "A new hold gets a fresh delay");
    RB_REQUIRE(tick(9450, {down}).size() == 1, "A second hold repeats normally");
    RB_REQUIRE(tick(9460, {up}, {up}).empty(), "Reversing direction does not inherit the previous timer");
    events = tick(9810, {up});
    RB_REQUIRE(events.size() == 1 && events[0].command == UiCommand::Up, "Reverse hold moves in the new direction");
    RB_REQUIRE(tick(9900, {up, down}).empty() && tick(11000, {up, down}).empty(), "Opposite directions cancel");
    const PlatformUiEvent right {UiCommand::Right, 0, true};
    tick(12000, {right}, {right});
    events = tick(12350, {right});
    RB_REQUIRE(events.size() == 1 && events[0].fromRemoteOrKeyboard && events[0].command == UiCommand::Right,
        "Keyboard/remote horizontal navigation repeats too");
    RB_REQUIRE(tick(12500, {right}, {}, false).empty() && tick(13000, {right}, {}, false).empty(),
        "Gameplay and configuration capture can disable menu repetition");
    RB_REQUIRE(tick(13100, {right}).empty() && tick(13449, {right}).empty(), "Leaving capture restarts the delay");
    RB_REQUIRE(tick(13450, {right}).size() == 1, "Repetition resumes after capture");
    repeat.reset();
    RB_REQUIRE(tick(14000, {right}).empty(), "Changing screens clears repeat timing");
    RB_REQUIRE(tick(15000, {{UiCommand::Select, 42, false}, {UiCommand::Back, 42, false}}).empty(),
        "Confirm and Back never repeat");
    tick(16000, {down}, {down});
    RB_REQUIRE(tick(16340, {down}, {down}).empty() && tick(16350, {down}).empty(),
        "Releasing and pressing again between frames restarts the hold delay");
    RB_REQUIRE(tick(16690, {down}).size() == 1, "A rapid repress still supports continuous movement");
}

void testKeyboardGameplayAndCapture() {
    using namespace retroblast::input;
    DeviceRegistry devices;
    TvPlatform platform;
    TvPlatformConfig config; config.hidden = true;
    std::string error;
    RB_REQUIRE(platform.initialize(config, devices, &error), "Initialize keyboard input: " + error);
    platform.pollEvents(devices);
    for (unsigned side = 0; side < 2; ++side) devices.registerDevice(keyboardController(side));
    auto key = [&](kit2d::Key scan, bool down, KeyboardInputMode mode, bool repeat = false) {
        kit2d::testing::pushKey(scan, down, repeat);
        return platform.pollEvents(devices, false, mode);
    };
    for (const auto scan : {kit2d::Key::Left, kit2d::Key::Enter, kit2d::Key::Space, kit2d::Key::Backspace, kit2d::Key::M}) {
        auto frame = key(scan, true, KeyboardInputMode::Capture);
        RB_REQUIRE(frame.uiEvents.empty() && frame.wizardEvents.size() == 2, "Assignable keys reach both keyboard profiles without triggering menu commands");
        for (const auto id : kKeyboardControllers)
            RB_REQUIRE(devices.stateOf(id).isControlActive(PhysicalControl::fromScancode(kit2d::scanCode(scan)), {}), "Held keyboard state reaches gameplay routing");
        frame = key(scan, true, KeyboardInputMode::Capture, true);
        RB_REQUIRE(frame.wizardEvents.empty() && frame.uiEvents.empty(), "OS key repeats cannot restart capture or leak menu commands");
        frame = key(scan, false, KeyboardInputMode::Capture);
        RB_REQUIRE(frame.wizardEvents.size() == 2, "Key release reaches both logical controllers");
    }
    auto frame = key(kit2d::Key::Escape, true, KeyboardInputMode::Capture);
    RB_REQUIRE(frame.uiEvents.size() == 1 && frame.uiEvents[0].command == UiCommand::Back, "Escape remains available to cancel keyboard setup");
    key(kit2d::Key::Escape, false, KeyboardInputMode::Capture);
    frame = key(kit2d::Key::F2, true, KeyboardInputMode::Capture);
    RB_REQUIRE(frame.uiEvents.size() == 1 && frame.uiEvents[0].command == UiCommand::Right, "F2 skips a keyboard wizard step");
    key(kit2d::Key::F2, false, KeyboardInputMode::Capture);
    frame = key(kit2d::Key::M, true, KeyboardInputMode::Gameplay);
    RB_REQUIRE(frame.uiEvents.empty(), "A gameplay key named M does not open the menu");
    key(kit2d::Key::M, false, KeyboardInputMode::Gameplay);
    frame = key(kit2d::Key::Backspace, true, KeyboardInputMode::Gameplay);
    RB_REQUIRE(frame.uiEvents.empty(), "Backspace is available for gameplay without pausing");
    key(kit2d::Key::Backspace, false, KeyboardInputMode::Gameplay);
    frame = key(kit2d::Key::Back, true, KeyboardInputMode::Gameplay);
    RB_REQUIRE(frame.uiEvents.size() == 1 && frame.uiEvents[0].command == UiCommand::Back, "Android TV remote Back still pauses gameplay");
    key(kit2d::Key::Back, false, KeyboardInputMode::Gameplay);
    frame = key(kit2d::Key::Menu, true, KeyboardInputMode::Gameplay);
    RB_REQUIRE(frame.uiEvents.size() == 1 && frame.uiEvents[0].command == UiCommand::Menu, "TV remote Menu still pauses gameplay");
    key(kit2d::Key::Menu, false, KeyboardInputMode::Gameplay);
    platform.setNavigationControlResolver([](DeviceRuntimeId id, const PhysicalControl& control) -> std::optional<UiCommand> {
        return id == kKeyboardControllers[1] && control == PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::Left))
            ? UiCommand::Left : UiCommand::None;
    });
    frame = key(kit2d::Key::Left, true, KeyboardInputMode::Menus);
    RB_REQUIRE(frame.uiEvents.size() == 1 && frame.uiEvents[0].sourceDeviceId == kKeyboardControllers[1] &&
        !frame.uiEvents[0].fromRemoteOrKeyboard, "Configured keyboard directions self-assign the correct half without duplicate arrow navigation");
    kit2d::testing::loseFocus();
    platform.pollEvents(devices);
    for (const auto id : kKeyboardControllers)
        RB_REQUIRE(!devices.stateOf(id).isControlActive(PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::Left)), {}), "Losing focus cannot leave keyboard movement stuck");
    platform.shutdown();
}

void testKeyboardSectionsAndPlayerSelection() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_split_keyboard";
    std::filesystem::remove_all(root);
    LaunchOptions options; options.dataDirOverride = root; options.hidden = true; options.headlessFrames = 1;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize keyboard setup: " + error);
    for (unsigned side = 0; side < 2; ++side) app.dispatchDeviceConnected(keyboardController(side));
    auto ui = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
    ui(UiCommand::Select); ui(UiCommand::Down); ui(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Keyboard can open controller setup");
    for (unsigned side = 0; side < 2; ++side) {
        if (side == 1) ui(UiCommand::Down);
        ui(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard && app.mappingWizard().targetDevice().runtimeId == kKeyboardControllers[side],
            "Two keyboard sections select independent logical controllers");
        auto capture = [&](PhysicalControl control, bool pressed) {
            std::vector<WizardCaptureEvent> events;
            for (const auto id : kKeyboardControllers) events.push_back({id, control, pressed, pressed ? 1.0f : 0.0f});
            app.dispatchControllerInputBatch(events, {});
        };
        if (side == 0) {
            capture(PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::Up)), true);
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            RB_REQUIRE(app.mappingWizard().currentStepIndex() == 0 && app.mappingWizard().lastStatusMessage().find("other keyboard") != std::string::npos,
                "A key belonging to the other keyboard side cannot silently control both players");
            capture(PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::Up)), false);
        }
        const auto defaults = MappingProfile::createDefaultForConsole(ConsoleId::Nes, keyboardController(side).controllerTypeKey);
        for (unsigned step = 0; step < 10; ++step) {
            RB_REQUIRE(app.currentScreen() == TvScreen::ControlsWizard, "Keyboard wizard remains open through all controls");
            const auto action = app.mappingWizard().currentAction();
            RB_REQUIRE(action.has_value(), "Keyboard wizard has the next gameplay action");
            const auto control = side == 0 && action->id == ActionId::DPadUp ? PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::E)) : *defaults.bindingFor(action->id);
            capture(control, true);
            app.updateControllerMapping(MappingWizard::Clock::now() + std::chrono::seconds(2));
            capture(control, false);
        }
        RB_REQUIRE(app.currentScreen() == TvScreen::ControllerSetup, "Final key release automatically saves its keyboard section");
        app.renderSingleFrame();
    }
    const auto layout = StorageLayout::fromSingleRoot(root);
    ProfileStore store(layout);
    ProfileStoreMemory profiles; profiles.replaceAll(store.loadProfiles());
    RB_REQUIRE(profiles.allProfiles().size() == 2 &&
        profiles.resolve(ConsoleId::Nes, keyboardController(0)).bindingFor(ActionId::DPadUp) == PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::E)) &&
        profiles.resolve(ConsoleId::Nes, keyboardController(1)).bindingFor(ActionId::Start) == PhysicalControl::fromScancode(kit2d::scanCode(kit2d::Key::Enter)),
        "Independent keyboard mappings, including Enter, persist to disk");
    const auto rom = makeSyntheticNesRom(0x55);
    const auto path = root / "TwoPlayers.nes";
    RB_REQUIRE(writeFileAtomic(path, rom.data(), rom.size()), "Create keyboard co-op ROM fixture");
    app.openFileBrowser(ConsoleId::Nes, "fceumm");
    RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(path)), "Open keyboard co-op ROM");
    waitForLoading(app);
    RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers, "Keyboard-only game launch reaches player selection");
    ui(UiCommand::Select);
    RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers, "Keyboard-only launch waits for manual P1 assignment");
    app.dispatchUiEvent({UiCommand::Left, kKeyboardControllers[1], false}); // Right half -> P1.
    app.dispatchUiEvent({UiCommand::Right, kKeyboardControllers[0], false}); // Left half -> P2.
    app.renderSingleFrame();
    if (const auto* capture = std::getenv("RETROBLAST_CAPTURE_ASSIGNMENT_TWO")) kit2d::testing::saveFrame(capture);
    ui(UiCommand::Select);
    waitForLoading(app);
    RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Both keyboard controllers can start a game");
    const auto games = app.libraryIndex().gamesForConsole(ConsoleId::Nes);
    RB_REQUIRE(games.size() == 1, "Keyboard game was indexed");
    const auto preferences = store.loadPortPreferences(ConsoleId::Nes, games[0].identity.gameId);
    RB_REQUIRE(preferences.size() == 2 && preferences[0].individualDeviceKey == keyboardController(1).individualDeviceKey &&
        preferences[1].individualDeviceKey == keyboardController(0).individualDeviceKey, "Either keyboard half can be assigned to either player and saved independently");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void testNamedArchiveMenusAndPaneFocus() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_archive_ui";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root / "data");
    RB_REQUIRE(layout.ensureDirectories(), "Prepare archive UI storage");
    EmulatorSettings settings(layout); settings.setSaveLimit(ConsoleId::Nes, 2);
    RB_REQUIRE(settings.save(), "Use a short rotating pool for archive integration");
    const auto rom = makeSyntheticNesRom(0x67);
    RB_REQUIRE(writeFileAtomic(root / "Archive.nes", rom.data(), rom.size()), "Write archive UI ROM");
    LaunchOptions options; options.dataDirOverride = root / "data"; options.initialRomPath = root / "Archive.nes";
    options.hidden = true; options.headlessFrames = 1;
    SaveManager saves(layout);
    std::string gameId;
    int preserved = -1;
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Start archive UI: " + error);
        auto send = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
        auto name = [&](const std::string& value) {
            for (const char ch : value) app.dispatchTextChar(ch);
            send(UiCommand::Select); // The suggested-name SAVE button starts focused.
        };
        auto loadMenu = [&]() { send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Down); send(UiCommand::Select); };
        gameId = app.libraryIndex().gamesForConsole(ConsoleId::Nes)[0].identity.gameId;
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Select);
        auto recent = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && recent.size() == 1 && !recent[0].coreVersion.empty(),
            "Save immediately creates a versioned rotating entry and resumes gameplay");
        loadMenu(); // Load.
        send(UiCommand::Right); // Empty archive cannot steal focus.
        send(UiCommand::Menu); send(UiCommand::Select); // Add to Archive / Name.
        app.renderSingleFrame();
        send(UiCommand::Back);
        RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, gameId).size() == 1 && saves.listArchivedSaveStates(ConsoleId::Nes, gameId).empty(),
            "Canceling archive naming leaves the rotating save intact");
        send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Empty Archive leaves the latest Recent save ready for one-click load");
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Select); // Save again.
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Second save closes pause menu and resumes gameplay");
        const auto anchor = saves.listSaveStateSlots(ConsoleId::Nes, gameId).front().slotIndex;
        send(UiCommand::Menu); send(UiCommand::Down); // Reopen pause menu on Save for follow-up action.
        send(UiCommand::Menu); send(UiCommand::Select); // Follow-up action on Save.
        send(UiCommand::Back);
        RB_REQUIRE(app.currentScreen() == TvScreen::PauseMenu && saves.listArchivedSaveStates(ConsoleId::Nes, gameId).empty(),
            "Save remains complete when its follow-up archive dialog is canceled");
        send(UiCommand::Menu); send(UiCommand::Select);
        name("Before boss / Room: 4?");
        RB_REQUIRE(saves.listArchivedSaveStates(ConsoleId::Nes, gameId).size() == 1 &&
            saves.listArchivedSaveStates(ConsoleId::Nes, gameId)[0].slotIndex == anchor, "Post-save action archives the exact newly written entry with a custom name");
        std::vector<std::uint8_t> original;
        RB_REQUIRE(readFileBytes(saves.saveStatePath(ConsoleId::Nes, gameId, anchor), original), "Read immutable archived state");
        send(UiCommand::Select); // New rotating save (resumes gameplay).
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Select); // Second new rotating save (resumes gameplay).
        recent = saves.listSaveStateSlots(ConsoleId::Nes, gameId);
        const auto older = recent[1].slotIndex;
        loadMenu();
        send(UiCommand::Down); send(UiCommand::Right); send(UiCommand::Left);
        send(UiCommand::Menu); send(UiCommand::Select); name("Older anchor");
        auto archived = saves.listArchivedSaveStates(ConsoleId::Nes, gameId);
        const auto promoted = std::find_if(archived.begin(), archived.end(), [&](const auto& entry) { return entry.slotIndex == older; });
        RB_REQUIRE(promoted != archived.end() && promoted->archiveName == "Older anchor", "Returning from Archive restores the previously selected older Recent row");
        send(UiCommand::Right); send(UiCommand::Menu); send(UiCommand::Select); name("Zulu");
        send(UiCommand::Menu); send(UiCommand::Select); name("Before boss renamed");
        archived = saves.listArchivedSaveStates(ConsoleId::Nes, gameId);
        RB_REQUIRE(archived.front().slotIndex == anchor && archived.front().archiveName == "Before boss renamed",
            "Rename follows the same archived save even when alphabetical sorting moves it");
        app.renderSingleFrame();
        send(UiCommand::Right); // Stay in Archive.
        send(UiCommand::Select);
        std::vector<std::uint8_t> after;
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing && readFileBytes(saves.saveStatePath(ConsoleId::Nes, gameId, anchor), after) && after == original,
            "Loading a named archive checkpoints Recent and leaves the archive binary untouched");
        auto oldCore = *saves.readSaveState(ConsoleId::Nes, gameId, anchor, "", "");
        oldCore.metadata.coreVersion = "older-core-build";
        RB_REQUIRE(saves.writeSaveState(ConsoleId::Nes, oldCore), "Simulate an archived state from a previous core version");
        loadMenu(); send(UiCommand::Right); send(UiCommand::Select);
        app.renderSingleFrame();
        send(UiCommand::Select); // Version warning defaults to Cancel.
        RB_REQUIRE(app.currentScreen() == TvScreen::LoadHistory, "Different core version warns before loading a long-lived archive");
        send(UiCommand::Select); send(UiCommand::Right); send(UiCommand::Select);
        RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Version warning allows an explicit load attempt");
        loadMenu(); send(UiCommand::Right);
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Select); send(UiCommand::Select);
        RB_REQUIRE(saves.listArchivedSaveStates(ConsoleId::Nes, gameId).size() == 2, "Delete confirmation defaults to keeping the save");
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Select); send(UiCommand::Right); send(UiCommand::Select);
        RB_REQUIRE(!std::filesystem::exists(saves.saveStatePath(ConsoleId::Nes, gameId, anchor)) &&
            saves.listArchivedSaveStates(ConsoleId::Nes, gameId).size() == 1, "Explicit Delete removes only the chosen archive");
        send(UiCommand::Left); send(UiCommand::Menu); send(UiCommand::Select);
        send(UiCommand::Down); send(UiCommand::Left); send(UiCommand::Select); // Quick tag: Before Boss.
        send(UiCommand::Menu); // Save name without typing.
        archived = saves.listArchivedSaveStates(ConsoleId::Nes, gameId);
        RB_REQUIRE(std::any_of(archived.begin(), archived.end(), [](const auto& entry) { return entry.archiveName == "Before Boss"; }),
            "Remote-only naming can use a quick tag");
        preserved = saves.listSaveStateSlots(ConsoleId::Nes, gameId).front().slotIndex;
        app.shutdown();
    }
    {
        TvFrontendApp app;
        std::string error;
        RB_REQUIRE(app.initialize(options, &error), "Restart with named archives: " + error);
        auto send = [&](UiCommand command) { app.dispatchUiEvent({command, 0, true}); };
        send(UiCommand::Menu); send(UiCommand::Down); send(UiCommand::Down); send(UiCommand::Select);
        send(UiCommand::Menu); send(UiCommand::Select);
        for (const char ch : std::string("Reopened latest")) app.dispatchTextChar(ch);
        send(UiCommand::Select);
        const auto archive = saves.listArchivedSaveStates(ConsoleId::Nes, gameId);
        RB_REQUIRE(std::any_of(archive.begin(), archive.end(), [&](const auto& entry) { return entry.slotIndex == preserved && entry.archiveName == "Reopened latest"; }),
            "Opening Load after restart selects the newest Recent save rather than preserving the Archive pane");
        RB_REQUIRE(saves.pruneConsoleSaveStates(ConsoleId::Nes, 1) && saves.listArchivedSaveStates(ConsoleId::Nes, gameId).size() == 3,
            "Archives survive restart and later save-limit changes");
        app.shutdown();
    }
    std::filesystem::remove_all(root);
}

void testFourDirectionalPlayerSelection() {
    using namespace retroblast::input;
    const auto root = std::filesystem::temp_directory_path() / "retroblast_four_direction_assignment";
    std::filesystem::remove_all(root);
    const auto rom = retroblast::test::makeN64FramebufferRom();
    const auto path = root / "FourPlayers.z64";
    RB_REQUIRE(writeFileAtomic(path, rom.data(), rom.size()), "Write four-player fixture");
    LaunchOptions options; options.dataDirOverride = root / "data"; options.hidden = true; options.headlessFrames = 1;
    TvFrontendApp app;
    std::string error;
    RB_REQUIRE(app.initialize(options, &error), "Initialize four-player assignment: " + error);
    for (unsigned side = 0; side < 2; ++side) app.dispatchDeviceConnected(keyboardController(side));
    for (unsigned i = 0; i < 2; ++i) {
        DeviceIdentity pad;
        pad.runtimeId = 901 + i; pad.kind = ControllerKind::Gamepad;
        pad.baseName = "Gamepad"; pad.controllerTypeKey = "test_pad";
        pad.individualDeviceKey = "assignment_pad_" + std::to_string(i);
        app.deviceRegistry().registerDevice(pad);
    }
    app.openFileBrowser(ConsoleId::N64, "mupen64plus_next");
    RB_REQUIRE(app.browserController()->requestOpenFile(kitfs::Uri::fromLocalPath(path)), "Open four-player ROM");
    waitForLoading(app);
    auto send = [&](UiCommand direction, DeviceRuntimeId id) { app.dispatchUiEvent({direction, id, false}); };
    send(UiCommand::Select, 901);
    RB_REQUIRE(app.currentScreen() == TvScreen::AssignControllers, "Multiple gamepads remain unassigned until chosen");
    app.renderSingleFrame();
    if (const auto* capture = std::getenv("RETROBLAST_CAPTURE_ASSIGNMENT_FOUR"))
        kit2d::testing::saveFrame((std::string(capture) + "-unassigned.png").c_str());
    send(UiCommand::Left, 901);
    send(UiCommand::Right, 902);
    send(UiCommand::Up, kKeyboardControllers[0]);
    send(UiCommand::Down, kKeyboardControllers[0]); // Move inward, then back outward.
    send(UiCommand::Up, kKeyboardControllers[0]);
    send(UiCommand::Down, kKeyboardControllers[1]);
    app.renderSingleFrame();
    if (const auto* capture = std::getenv("RETROBLAST_CAPTURE_ASSIGNMENT_FOUR"))
        kit2d::testing::saveFrame((std::string(capture) + "-assigned.png").c_str());
    send(UiCommand::Select, 901);
    waitForLoading(app);
    RB_REQUIRE(app.currentScreen() == TvScreen::Playing, "Four devices can start after choosing their positions");
    const auto games = app.libraryIndex().gamesForConsole(ConsoleId::N64);
    RB_REQUIRE(games.size() == 1, "Four-player game indexed");
    ProfileStore store(StorageLayout::fromSingleRoot(options.dataDirOverride));
    const auto preferences = store.loadPortPreferences(ConsoleId::N64, games.front().identity.gameId);
    RB_REQUIRE(preferences.size() == 4 && preferences[0].individualDeviceKey == "assignment_pad_0" &&
        preferences[1].individualDeviceKey == "assignment_pad_1" &&
        preferences[2].individualDeviceKey == keyboardController(0).individualDeviceKey &&
        preferences[3].individualDeviceKey == keyboardController(1).individualDeviceKey,
        "Left/right pads control P1/P2 and up/down keyboards control P3/P4");
    app.shutdown();
    std::filesystem::remove_all(root);
}

void runAll() {
    testUsbControllerOnlyNavigationSetup();
    testModifierButtonsConfiguration();
    testMenuTextFitting();
    testHomeGlobalSettings();
    testKitfsSourceDirectoryAndLaunchRomEndToEnd();
    testHiddenExitResumeLifecycle();
    testFourDirectionalPlayerSelection();
    testNamedArchiveMenusAndPaneFocus();
    testKeyboardGameplayAndCapture();
    testKeyboardSectionsAndPlayerSelection();
    testHeldMenuNavigation();
    testResponsiveRomLoading();
    testUnifiedGameBoyMenu();
    testAcceleratedN64LaunchAndPresentation();
    testTwoSectionControllerPageAndIndependentWizards();
    testPauseAnalogDpadAvailabilityAndPerControllerPersistence();
    testNavigationFaceButtonsWithCaptureMenuHotkey();
    testZipLaunchAndSourceOnlyRomReads();
    testAnalogStickCenterRelease();
    testControllerMappingAutoSave();
    testPs4TouchpadClickMenuShortcut();
    testAutomaticAndManualNavigationSetup();
    testStandalonePauseMenuRollingHistoryAndInGameCheats();
    testStickClicksForRawAndPartiallyMappedControllers();
    testConsoleMenusPagingAndController();
    testFocusGraphNavigation();
    testGameGenieKeyboardInput();
    testHeadlessAppWithKit2d();
    testIrRemoteNavigationCapture();
    testPrivateGenesisSettingsAndSaveIsolation();
    testKitfsSetCoreRomsFolderAndRemoteAuthEndToEnd();
    testKitfsRegisterSmbServerDirectlyFromFileBrowser();
    testKitfsAutoListLanServersAndSaveCredentialsAutoReconnect();
    testKitfsCyrillicCp1251EncodingAndCoreSettingsPersistence();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("FrontendUiTests", &runAll);
}
