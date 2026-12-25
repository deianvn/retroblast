#include "TestHarness.hpp"
#include "ZipTestHelpers.hpp"
#include "retroblast/storage/RomContent.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include "retroblast/storage/CoreStorageConfig.hpp"
#include "retroblast/storage/LibraryIndex.hpp"
#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/RomIdentity.hpp"
#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/EmulatorSettings.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <kitfs/kitfs.hpp>

#include <filesystem>
#include <map>
#include <unordered_set>
#include <vector>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::input;
using namespace retroblast::storage;

std::vector<std::uint8_t> makeSyntheticInesRom(bool pal, bool battery, std::uint8_t markerByte = 0x00) {
    std::vector<std::uint8_t> rom(16 + 16384 + 8192, 0);
    rom[0] = 'N';
    rom[1] = 'E';
    rom[2] = 'S';
    rom[3] = 0x1A;
    rom[4] = 1; // 1x 16KB PRG
    rom[5] = 1; // 1x 8KB CHR
    rom[6] = battery ? 0x02 : 0x00;
    rom[9] = pal ? 0x01 : 0x00;
    // Place simple 6502 infinite loop (JMP $8000) at PRG offset 0 and reset vector at $FFFC.
    rom[16 + 0] = 0x4C;
    rom[16 + 1] = 0x00;
    rom[16 + 2] = 0x80;
    rom[16 + 3] = markerByte;
    rom[16 + 0x3FFC] = 0x00;
    rom[16 + 0x3FFD] = 0x80;
    return rom;
}

class MockRemoteRomBackend final : public kitfs::VfsBackend {
public:
    std::string name() const override { return "ftp"; }
    kitfs::BackendCapabilities capabilities() const noexcept override {
        kitfs::BackendCapabilities caps;
        caps.requiresConnection = true;
        return caps;
    }
    bool buffersWritesUntilClose() const noexcept override { return true; }

    kitfs::Result<void> connect(
        const kitfs::Uri& endpoint,
        const std::optional<kitfs::Credentials>&
    ) override {
        connected_.insert(endpoint.endpointKey());
        return kitfs::Result<void>::success();
    }
    void disconnect(const std::string& key) override { connected_.erase(key); }
    bool isConnected(const std::string& key) const override { return connected_.count(key) > 0; }

    int readCount {0};
    void addDir(std::string path) { dirs_.insert(std::move(path)); }
    void addFile(std::string path, std::vector<std::uint8_t> data) {
        files_[std::move(path)] = std::move(data);
    }

    kitfs::Result<std::vector<kitfs::Entry>> list(
        const kitfs::Uri& directory,
        const std::optional<kitfs::Credentials>&
    ) override {
        const std::string dirPath = directory.path();
        if (dirs_.count(dirPath) == 0) {
            return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Remote directory not found");
        }
        std::vector<kitfs::Entry> out;
        const std::string prefix = (dirPath == "/") ? "/" : (dirPath + "/");
        for (const auto& [path, bytes] : files_) {
            if (path.rfind(prefix, 0) != 0) continue;
            const std::string rest = path.substr(prefix.size());
            if (rest.find('/') != std::string::npos) continue;
            kitfs::Entry e;
            e.name = rest;
            e.uri = directory.withoutCredentials().withPath(path).toString(false);
            e.type = kitfs::EntryType::File;
            e.size = bytes.size();
            out.push_back(std::move(e));
        }
        return out;
    }

    kitfs::Result<kitfs::Entry> stat(
        const kitfs::Uri& target,
        const std::optional<kitfs::Credentials>&
    ) override {
        if (dirs_.count(target.path()) > 0) {
            kitfs::Entry e;
            e.name = target.filename().empty() ? "/" : target.filename();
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
        const std::optional<kitfs::Credentials>&
    ) override {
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
    std::unordered_set<std::string> dirs_;
    std::map<std::string, std::vector<std::uint8_t>> files_;
};

void testSha256AndRomIdentity() {
    RB_REQUIRE(
        sha256Hex(nullptr, 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "SHA-256 empty string NIST vector mismatch"
    );
    const std::uint8_t abc[3] = { 'a', 'b', 'c' };
    RB_REQUIRE(
        sha256Hex(abc, 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "SHA-256 'abc' NIST vector mismatch"
    );

    const auto ntscRom = makeSyntheticInesRom(false, true);
    const auto palRom = makeSyntheticInesRom(true, false);

    const auto ntscId = identifyNesRomBytes(ntscRom, "/roms/Demo (USA).nes");
    const auto palId = identifyNesRomBytes(palRom, "/roms/Demo (Europe).nes");

    RB_REQUIRE(ntscId.hasInesHeader && ntscId.hasBatteryRam, "iNES header & battery flag parsed");
    RB_REQUIRE(ntscId.detectedRegion == Region::Ntsc, "NTSC region detected");
    RB_REQUIRE(palId.detectedRegion == Region::Pal, "PAL region detected");
    // Same PRG/CHR payload with different iNES header produces identical content hash.
    RB_REQUIRE(ntscId.contentSha256 == palId.contentSha256, "Content hash excludes mutable header bytes");
}

void testSaveSeparationVisualStatesAndTvosEvictionRecovery() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_storage_test";
    std::filesystem::remove_all(root);

    // Simulate tvOS split layout: persistent Application Support vs evictable Caches.
    const auto persistent = root / "persistent";
    const auto cacheable = root / "caches";
    auto layout = StorageLayout::fromSplitRoots(persistent, cacheable);
    RB_REQUIRE(layout.ensureDirectories(), "Ensure split directories");

    const auto romPath = layout.romsDir(ConsoleId::Nes) / "HomebrewTest.nes";
    const auto romBytes = makeSyntheticInesRom(false, true);
    RB_REQUIRE(writeFileAtomic(romPath, romBytes.data(), romBytes.size()), "Write ROM atomically");

    NesAdapter nes;
    SaveManager saves(layout);
    LibraryIndex index(layout);
    RB_REQUIRE(index.scanConsole(ConsoleId::Nes, nes, saves) == 1, "Auto-scan discovers NES ROM without playlist");

    auto resolvedGame = index.gamesForConsole(ConsoleId::Nes)[0];
    RB_REQUIRE(identifyNesRomFile(romPath, resolvedGame.identity), "Identify selected ROM before saving");
    index.upsertGame(resolvedGame);
    const auto games = index.gamesForConsole(ConsoleId::Nes);
    RB_REQUIRE(games.size() == 1, "One NES game indexed");
    const auto& game = games[0];

    // Battery save stored and backed up separately from save states.
    const std::vector<std::uint8_t> sram { 0xDE, 0xAD, 0xBE, 0xEF, 0x42 };
    RB_REQUIRE(saves.writeBatterySave(ConsoleId::Nes, game.identity.gameId, sram), "Write battery save");
    const auto backupPath = layout.backupsDir() / "homebrew_sram_backup.srm";
    RB_REQUIRE(saves.exportBatteryBackup(ConsoleId::Nes, game.identity.gameId, backupPath), "Export battery backup");

    // Visual save state with thumbnail + core/ROM compatibility guard.
    SaveStateRecord stateRec;
    stateRec.metadata.slotIndex = 0;
    stateRec.metadata.coreId = "fceumm";
    stateRec.metadata.gameId = game.identity.gameId;
    stateRec.metadata.romSha256 = game.identity.contentSha256;
    stateRec.metadata.timestampUnix = 1766145600;
    stateRec.metadata.screenshotWidth = 2;
    stateRec.metadata.screenshotHeight = 2;
    stateRec.metadata.screenshotRgba.assign(16, 0xAA);
    stateRec.coreState = { 1, 2, 3, 4, 5, 6 };

    RB_REQUIRE(saves.writeSaveState(ConsoleId::Nes, stateRec), "Write visual save state");
    std::string mismatchErr;
    RB_REQUIRE(
        !saves.readSaveState(ConsoleId::Nes, game.identity.gameId, 0, "nestopia", game.identity.contentSha256, &mismatchErr).has_value(),
        "Core version mismatch must reject state with clear error"
    );
    RB_REQUIRE(!mismatchErr.empty(), "Incompatible core error message must be non-empty");

    const auto loadedState = saves.readSaveState(
        ConsoleId::Nes, game.identity.gameId, 0, "fceumm", game.identity.contentSha256
    );
    RB_REQUIRE(loadedState.has_value() && loadedState->coreState == stateRec.coreState, "Valid save state loads cleanly");
    RB_REQUIRE(loadedState->metadata.screenshotRgba.size() == 16, "Visual thumbnail preserved");

    // Favourite & rename persist across index save/reload.
    index.setFavourite(game.identity.gameId, true);
    index.renameGame(game.identity.gameId, "My Homebrew Classic");
    RB_REQUIRE(index.saveIndex(), "Save library index");

    // Simulate tvOS evicting Caches directory (deleting ROM file on disk).
    std::filesystem::remove_all(cacheable);

    LibraryIndex afterEviction(layout);
    RB_REQUIRE(afterEviction.loadIndex(), "Reload library index after cache eviction");
    RB_REQUIRE(afterEviction.verifyFilesAndFlagEvicted() == 1, "Evicted ROM detected cleanly");
    const auto evicted = afterEviction.evictedGames();
    RB_REQUIRE(evicted.size() == 1 && evicted[0].title() == "My Homebrew Classic" && evicted[0].favourite,
        "Eviction recovery preserves favourites and custom titles");

    // Persistent battery save survived eviction and can be restored from backup.
    RB_REQUIRE(saves.readBatterySave(ConsoleId::Nes, game.identity.gameId) == sram,
        "Battery save survives tvOS cache eviction");

    // Controller profile persistence round-trip.
    ProfileStore profStore(layout);
    auto prof = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    prof.individualDeviceKey = "dualshock4:SN-001";
    prof.turboSpeed = TurboSpeed::VeryFast;
    prof.analogDpadEnabled = true;
    prof.analogEnabled = false;
    prof.menuShortcut = {PhysicalButton::LeftStick, PhysicalButton::RightStick};
    prof.bindings[ActionId::Select] = PhysicalControl::fromRawButton(8);
    prof.bindings[ActionId::Start] = PhysicalControl::fromRawButton(9);
    prof.bindings[ActionId::AnalogLeft] = PhysicalControl::fromAxis(PhysicalAxis::RightX, false);
    prof.modifierButtons = {PhysicalButton::LeftShoulder, PhysicalButton::RightShoulder};
    prof.setBinding(ActionId::A, PhysicalControl::fromButton(PhysicalButton::South), 1);
    prof.setBinding(ActionId::B, PhysicalControl::fromButton(PhysicalButton::South), 2);
    prof.setBinding(ActionId::TurboA, PhysicalControl::fromButton(PhysicalButton::South), 3);
    RB_REQUIRE(profStore.saveProfiles({ prof }), "Save controller profiles");
    const auto reloadedProfs = profStore.loadProfiles();
    RB_REQUIRE(reloadedProfs.size() == 1 && reloadedProfs[0].turboSpeed == TurboSpeed::VeryFast,
        "Reloaded controller profiles match");
    RB_REQUIRE(reloadedProfs[0].menuShortcut == prof.menuShortcut &&
        reloadedProfs[0].bindingFor(ActionId::Select) == prof.bindingFor(ActionId::Select) &&
        reloadedProfs[0].bindingFor(ActionId::Start) == prof.bindingFor(ActionId::Start),
        "Menu combination and distinct raw stick-click mappings survive restart");
    RB_REQUIRE(!reloadedProfs[0].analogEnabled, "Disabled analog gameplay survives restart");
    RB_REQUIRE(reloadedProfs[0].modifierButtons == prof.modifierButtons &&
        reloadedProfs[0].bindingModifiers == prof.bindingModifiers,
        "Both dedicated modifiers and all three exact combination masks survive restart");
    auto invalid = prof;
    invalid.modifierButtons[1] = invalid.modifierButtons[0];
    std::string modifierError;
    RB_REQUIRE(!profStore.saveProfiles({invalid}, &modifierError) && !modifierError.empty(),
        "Duplicate modifier buttons report an explicit persistence error");
    RB_REQUIRE(reloadedProfs[0].analogDpadEnabled &&
        reloadedProfs[0].bindingFor(ActionId::AnalogLeft) == prof.bindingFor(ActionId::AnalogLeft),
        "Analog opt-in and chosen stick survive restart");
    RB_REQUIRE(writeTextAtomic(layout.profilesDir() / "controller_profiles.rbcfg",
        "RBPROFILES_V1\nnes|generic_gamepad|||0.2|1|0.5|1|dpad_up=button:dpad_up\n"), "Write legacy profile");
    const auto legacy = profStore.loadProfiles();
    RB_REQUIRE(legacy.size() == 1 && legacy[0].analogEnabled && !legacy[0].analogDpadEnabled && legacy[0].menuShortcut.empty(), "Legacy profiles default to opt-out");
    RB_REQUIRE(!legacy[0].modifierButtons[0] && !legacy[0].modifierButtons[1] && legacy[0].bindingModifiers.empty(),
        "Legacy controller profiles retain ordinary behavior with no modifiers enabled");

    std::filesystem::remove_all(root);
}

void testCoreStorageConfigAndPerCoreKitfsScanning() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_kitfs_storage_test";
    std::filesystem::remove_all(root);

    auto layout = StorageLayout::fromSingleRoot(root / "data");
    RB_REQUIRE(layout.ensureDirectories(), "Ensure data directories");

    const auto fceummDirA = root / "external_fceumm_a";
    const auto fceummDirB = root / "external_fceumm_b";
    std::filesystem::create_directories(fceummDirA / "sub");
    std::filesystem::create_directories(fceummDirB);

    const auto romA = makeSyntheticInesRom(false, false, 0x11);
    const auto romB = makeSyntheticInesRom(false, false, 0x22);
    const auto romRemote = makeSyntheticInesRom(true, true, 0x33);

    RB_REQUIRE(writeFileAtomic(fceummDirA / "sub" / "Alpha.nes", romA.data(), romA.size()), "Write Alpha.nes");
    RB_REQUIRE(writeFileAtomic(fceummDirB / "AlphaRenamed.nes", romA.data(), romA.size()), "Write AlphaRenamed.nes");
    RB_REQUIRE(writeFileAtomic(fceummDirB / "Beta.nes", romB.data(), romB.size()), "Write Beta.nes");

    kitfs::FileSystem fs;
    auto mockFtp = std::make_shared<MockRemoteRomBackend>();
    mockFtp->addDir("/");
    mockFtp->addDir("/nes_alt");
    mockFtp->addFile("/nes_alt/RemotePal (Europe).nes", romRemote);
    mockFtp->addFile("/nes_alt/readme.txt", { 'h', 'i' });
    fs.registerBackend("ftp", mockFtp);

    CoreStorageConfig cfg(layout);
    RB_REQUIRE(cfg.setCoreRomsFolder("fceumm", fceummDirA.string()), "Set fceumm folder to dirA");
    RB_REQUIRE(cfg.setCoreRomsFolder("nestopia", "ftp://user:secret@nas.test/nes_alt"), "Set nestopia remote folder");
    RB_REQUIRE(
        cfg.coreRomsFolder("nestopia").value() == "ftp://nas.test/nes_alt",
        "Credentials must be stripped from persisted core folder URI"
    );
    RB_REQUIRE(
        cfg.upsertMount({
            "nas", "Retro NAS", "ftp://nas.test/", true, std::nullopt, false, kitfs::TextEncoding::Cp1251
        }),
        "Upsert custom remote mount"
    );
    cfg.setCoreRomsFolder("swanstation", "smb://nas.test/share/PS1");
    cfg.setCoreRomsFolder("bsnes2014_performance", "smb://nas.test/share/SNES");
    cfg.setCoreRomsFolder("blastem", "smb://nas.test/share/Genesis");
    cfg.setCoreRomsFolder("parallel_n64", "smb://nas.test/share/N64");
    cfg.setDefaultFilenameEncoding("cp1251");
    RB_REQUIRE(cfg.save(), "Save CoreStorageConfig");

    CoreStorageConfig reloadedCfg(layout);
    RB_REQUIRE(reloadedCfg.load(), "Reload CoreStorageConfig");
    RB_REQUIRE(reloadedCfg.coreRomsFolder("mednafen_psx") == cfg.coreRomsFolder("swanstation") &&
        reloadedCfg.coreRomsFolder("pcsx_rearmed") == cfg.coreRomsFolder("swanstation"), "PS1 source migrates to both replacement cores");
    RB_REQUIRE(reloadedCfg.coreRomsFolder("supafaust") == cfg.coreRomsFolder("bsnes2014_performance"), "SNES source migrates");
    RB_REQUIRE(reloadedCfg.coreRomsFolder("ares_md") == cfg.coreRomsFolder("blastem"), "Genesis source migrates");
    RB_REQUIRE(reloadedCfg.coreRomsFolder("mupen64plus_next") == cfg.coreRomsFolder("parallel_n64"), "N64 source migrates");
    RB_REQUIRE(reloadedCfg.hasCustomCoreRomsFolder("fceumm"), "fceumm folder persisted");
    RB_REQUIRE(reloadedCfg.coreRomsFolder("nestopia").value() == "ftp://nas.test/nes_alt", "nestopia folder persisted");
    RB_REQUIRE(
        reloadedCfg.customMounts().size() == 1 &&
            reloadedCfg.customMounts()[0].id == "nas" &&
            reloadedCfg.customMounts()[0].filenameEncoding == kitfs::TextEncoding::Cp1251,
        "Mount and per-mount CP1251 filename encoding persisted"
    );
    RB_REQUIRE(reloadedCfg.defaultFilenameEncoding() == "cp1251", "Default CP1251 filename encoding persisted");

    NesAdapter nes;
    SaveManager saves(layout);
    LibraryIndex index(layout);

    // Scan distinct folders for two different cores on the same console.
    const auto scanFceumm = index.scanCoreFolder(
        fs, ConsoleId::Nes, "fceumm",
        reloadedCfg.effectiveCoreRomsFolderUri("fceumm", ConsoleId::Nes),
        nes, saves, true
    );
    RB_REQUIRE(scanFceumm.succeeded && scanFceumm.scannedCount == 1, "FCEUmm local folder scanned 1 game");

    const auto scanNestopia = index.scanCoreFolder(
        fs, ConsoleId::Nes, "nestopia",
        reloadedCfg.effectiveCoreRomsFolderUri("nestopia", ConsoleId::Nes),
        nes, saves, true
    );
    RB_REQUIRE(scanNestopia.succeeded && scanNestopia.scannedCount == 1, "Nestopia remote folder scanned 1 ROM");

    RB_REQUIRE(mockFtp->readCount == 0, "Directory scans never open or download ROM contents");
    auto fceGames = index.gamesForCore(ConsoleId::Nes, "fceumm", true);
    const auto nestGames = index.gamesForCore(ConsoleId::Nes, "nestopia", false);
    RB_REQUIRE(fceGames.size() == 1 && fceGames[0].title() == "Alpha", "FCEUmm game isolated");
    RB_REQUIRE(nestGames.size() == 1 && nestGames[0].identity.detectedRegion == Region::Pal, "Remote PAL ROM identified");
    const auto expectedRemoteUri = kitfs::Uri::parse("ftp://nas.test/nes_alt/RemotePal (Europe).nes");
    RB_REQUIRE(expectedRemoteUri.ok(), "Expected remote URI parses");
    RB_REQUIRE(
        nestGames[0].identity.resourceUri == expectedRemoteUri->toString(false) &&
            nestGames[0].identity.filePath.empty(),
        "Remote ROM keeps canonical KitFS URI and empty local filePath"
    );

    RB_REQUIRE(fceGames[0].identity.contentSha256.empty() && nestGames[0].identity.contentSha256.empty(),
        "Listing defers ROM identification until launch");
    auto openedAlpha = fceGames[0];
    RB_REQUIRE(identifyNesRomFile(fceummDirA / "sub" / "Alpha.nes", openedAlpha.identity), "Identify selected Alpha");
    index.upsertGame(openedAlpha);
    fceGames = index.gamesForCore(ConsoleId::Nes, "fceumm", true);

    // Mark Alpha as favourite & custom title, then switch fceumm to dirB (contains same SHA-256 ROM + Beta).
    index.setFavourite(fceGames[0].identity.gameId, true);
    index.renameGame(fceGames[0].identity.gameId, "My Alpha Classic");
    RB_REQUIRE(reloadedCfg.setCoreRomsFolder("fceumm", fceummDirB.string()), "Switch fceumm folder to dirB");

    const auto scanFceummB = index.scanCoreFolder(
        fs, ConsoleId::Nes, "fceumm",
        reloadedCfg.effectiveCoreRomsFolderUri("fceumm", ConsoleId::Nes),
        nes, saves, true
    );
    RB_REQUIRE(scanFceummB.succeeded && scanFceummB.scannedCount == 2, "dirB scanned 2 games");
    RB_REQUIRE(
        index.gamesForCore(ConsoleId::Nes, "nestopia", false).size() == 1,
        "Replacing fceumm folder must NOT delete nestopia games"
    );
    LibraryGameEntry renamedAlpha;
    renamedAlpha.coreId = "fceumm";
    RB_REQUIRE(identifyNesRomFile(fceummDirB / "AlphaRenamed.nes", renamedAlpha.identity), "Identify selected renamed ROM");
    index.upsertGame(renamedAlpha);
    const auto updatedFce = index.gamesForCore(ConsoleId::Nes, "fceumm", true);
    RB_REQUIRE(updatedFce.size() == 2, "FCEUmm now has 2 games");
    bool preservedAlpha = false;
    for (const auto& g : updatedFce) {
        if (g.identity.gameId == fceGames[0].identity.gameId) {
            preservedAlpha = (g.favourite && g.title() == "My Alpha Classic");
        }
    }
    RB_REQUIRE(preservedAlpha, "Favourite and custom title preserved across folder switch by content hash");

    LibraryGameEntry oldN64;
    oldN64.identity.console = ConsoleId::N64;
    oldN64.identity.gameId = "legacy-n64";
    oldN64.identity.resourceUri = "smb://nas.test/share/N64/Homebrew.z64";
    oldN64.coreId = "parallel_n64";
    oldN64.favourite = true;
    oldN64.customTitle = "My N64 Homebrew";
    index.upsertGame(oldN64);

    // Persist V2 index and reload; disconnect remote backend and verify remote game is NOT falsely evicted.
    RB_REQUIRE(index.saveIndex(), "Save V2 LibraryIndex");
    fs.disconnectAll();

    LibraryIndex reloadedIdx(layout);
    RB_REQUIRE(reloadedIdx.loadIndex(), "Reload V2 LibraryIndex");
    const auto migratedN64 = reloadedIdx.gamesForCore(ConsoleId::N64, "mupen64plus_next", false);
    RB_REQUIRE(migratedN64.size() == 1 && migratedN64.front().favourite &&
        migratedN64.front().title() == oldN64.customTitle &&
        migratedN64.front().identity.resourceUri == oldN64.identity.resourceUri,
        "N64 index migration preserves favourites, titles and original ROM locations");
    RB_REQUIRE(reloadedIdx.verifyFilesAndFlagEvicted(&fs) == 0, "Connected local + offline remote games stay available");

    // Clear custom folder reverts to default layout romsDir.
    RB_REQUIRE(reloadedCfg.clearCoreRomsFolder("fceumm"), "Clear fceumm custom folder");
    RB_REQUIRE(
        reloadedCfg.effectiveCoreRomsFolderUri("fceumm", ConsoleId::Nes) ==
            kitfs::Uri::fromLocalPath(layout.romsDir(ConsoleId::Nes)).toString(false),
        "Cleared core folder reverts to default local romsDir"
    );

    std::filesystem::remove_all(root);
}

void testRollingSaveHistoryAndEmulatorSettings() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_rolling_history";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root);
    RB_REQUIRE(layout.ensureDirectories(), "Create rolling history layout");
    SaveManager saves(layout);
    SaveStateRecord record;
    record.metadata.gameId = "history_game";
    record.metadata.coreId = "fceumm";
    record.metadata.romSha256 = "rom";
    record.metadata.timestampUnix = 1000;
    for (int i = 0; i < 25; ++i) {
        record.coreState = {static_cast<std::uint8_t>(i)};
        const auto id = saves.appendSaveState(ConsoleId::Nes, record);
        RB_REQUIRE(id && *id == i, "Each save receives a fresh entry ID");
    }
    auto entries = saves.listSaveStateSlots(ConsoleId::Nes, "history_game");
    RB_REQUIRE(entries.size() == 20 && entries.front().slotIndex == 24 && entries.back().slotIndex == 5,
        "Default retains latest twenty entries, newest first even within one second");
    RB_REQUIRE(!std::filesystem::exists(saves.saveStatePath(ConsoleId::Nes, "history_game", 0)), "Oldest entry removed");
    RB_REQUIRE(saves.readSaveState(ConsoleId::Nes, "history_game", 24, "fceumm", "rom")->coreState[0] == 24,
        "Latest payload is preserved");
    record.metadata.timestampUnix = 10; // Clock moved backward; a new save must still remain newest.
    record.coreState = {25};
    RB_REQUIRE(saves.appendSaveState(ConsoleId::Nes, record, 3).has_value(), "Append with lower limit");
    entries = saves.listSaveStateSlots(ConsoleId::Nes, "history_game");
    RB_REQUIRE(entries.size() == 3 && entries.front().slotIndex == 25 && entries.back().slotIndex == 23,
        "Configured retention applies without overwriting existing entries");
    const auto corrupt = saves.saveStatePath(ConsoleId::Nes, "history_game", 26);
    RB_REQUIRE(writeTextAtomic(corrupt, "corrupt"), "Write interrupted/corrupt state");
    const auto next = saves.appendSaveState(ConsoleId::Nes, record, 3);
    RB_REQUIRE(next && *next == 27, "Fresh saves do not overwrite even a corrupt entry");
    record.metadata.gameId = "another_game";
    for (int i = 0; i < 3; ++i) RB_REQUIRE(saves.appendSaveState(ConsoleId::Nes, record, 3).has_value(), "Save other game");
    for (int i = 0; i < 3; ++i) RB_REQUIRE(saves.appendSaveState(ConsoleId::Snes, record, 3).has_value(), "Save other emulator");
    RB_REQUIRE(saves.pruneConsoleSaveStates(ConsoleId::Nes, 1), "Apply changed limit to all games for one emulator");
    RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, "another_game").size() == 1 &&
        saves.listSaveStateSlots(ConsoleId::Nes, "history_game").size() == 1 &&
        saves.listSaveStateSlots(ConsoleId::Snes, "another_game").size() == 3,
        "Retention applies per game and leaves other emulators alone");
    record.metadata.coreId.clear();
    RB_REQUIRE(!saves.appendSaveState(ConsoleId::Nes, record, 1), "Reject failed save");
    RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, "another_game").size() == 1, "Failed saves do not prune history");
    EmulatorSettings settings(layout);
    RB_REQUIRE(settings.saveLimit(ConsoleId::Nes) == 20 && settings.saveLimit(ConsoleId::Snes) == 20, "Default limit is twenty");
    settings.setSaveLimit(ConsoleId::Nes, 3);
    settings.setSaveLimit(ConsoleId::Snes, 40);
    RB_REQUIRE(settings.hideVirtualControllers(), "Virtual controllers are hidden by default");
    settings.setHideVirtualControllers(false);
    RB_REQUIRE(settings.ps1Core() == "auto", "PS1 selection defaults to automatic");
    settings.setPs1Core("pcsx_rearmed");
    settings.setPs1Core("swanstation");
    RB_REQUIRE(settings.ps1Core() == "pcsx_rearmed", "Reject unregistered PS1 preferences");
    settings.setGenesisCore("clownmdemu");
    settings.setGenesisCore("unregistered");
    RB_REQUIRE(settings.genesisCore() == "clownmdemu", "Reject invalid Genesis core preferences");
    RB_REQUIRE(settings.save(), "Persist per-emulator settings");
    EmulatorSettings restarted(layout);
    RB_REQUIRE(restarted.load() && restarted.saveLimit(ConsoleId::Nes) == 3 && restarted.saveLimit(ConsoleId::Snes) == 40,
        "Per-emulator limits survive restart");
    RB_REQUIRE(restarted.ps1Core() == "pcsx_rearmed", "PS1 core preference survives restart");
    RB_REQUIRE(restarted.genesisCore() == "clownmdemu", "Genesis preference survives restart");
    RB_REQUIRE(!restarted.hideVirtualControllers(), "Controller visibility preference survives restart");
    ProfileStore profiles(layout);
    NavigationProfile nav {"pad", "unique_pad", PhysicalButton::LeftStick, PhysicalButton::RightStick};
    nav.dpad = {PhysicalControl::fromAxis(PhysicalAxis::RightY,false), PhysicalControl::fromAxis(PhysicalAxis::RightY,true),
        PhysicalControl::fromRawButton(15), PhysicalControl::fromRawButton(16)};
    RB_REQUIRE(profiles.saveNavigationProfiles({nav}), "Persist independent navigation settings");
    const auto navigation = profiles.loadNavigationProfiles();
    RB_REQUIRE(navigation.size() == 1 && navigation[0].ok == nav.ok && navigation[0].back == nav.back && navigation[0].dpad == nav.dpad,
        "Navigation buttons survive restart");
    RB_REQUIRE(profiles.loadProfiles().empty(), "Navigation does not create gameplay profiles");
    std::filesystem::remove_all(root);
}

void testZipAndDirectSourceRomLoading() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_zip_loading";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    kitfs::FileSystem fs;
    const auto rom = makeSyntheticInesRom(false, true, 0x56);
    const auto plain = root / "Source.nes";
    RB_REQUIRE(writeFileAtomic(plain, rom.data(), rom.size()), "Write source ROM");
    const auto source = fs.resource(kitfs::Uri::fromLocalPath(plain));
    auto direct = prepareRomResource(source, ConsoleId::Nes);
    RB_REQUIRE(direct.ok() && direct->bytes == rom && direct->path() == plain && !direct->source && !direct->extraction,
        "Plain ROM reads original source into memory with no copy");
    auto directFile = prepareRomResource(source, ConsoleId::Nes, {}, true);
    RB_REQUIRE(directFile.ok() && directFile->path() == plain && directFile->source && !directFile->extraction,
        "File-required local cores use the original file");
    const auto identity = identifyPreparedRom(*direct, source, ConsoleId::Nes);
    for (bool deflated : {false, true}) {
        const auto zip = retroblast::test::makeZip({
            {"__MACOSX/._Source.nes", {0}, false}, {"readme.txt", {'h', 'i'}, false},
            {"nested/Game.NES", rom, deflated}});
        const auto path = root / (deflated ? "Deflated.ZIP" : "Stored.zip");
        RB_REQUIRE(writeFileAtomic(path, zip.data(), zip.size()), "Write ZIP");
        const auto resource = fs.resource(kitfs::Uri::fromLocalPath(path));
        auto archive = openRomArchive(resource, ConsoleId::Nes);
        RB_REQUIRE(archive.ok() && (*archive)->members == std::vector<std::string>({"nested/Game.NES"}),
            "ZIP lists supported ROMs, skips metadata and recognizes uppercase extension");
        auto prepared = prepareRomResource(resource, ConsoleId::Nes, {}, false, *archive);
        RB_REQUIRE(prepared.ok() && prepared->bytes == rom && prepared->archiveMember == "nested/Game.NES" &&
            !prepared->extraction && !prepared->source, "Stored and deflated ZIP ROMs decompress entirely into RAM");
        const auto zippedIdentity = identifyPreparedRom(*prepared, resource, ConsoleId::Nes);
        RB_REQUIRE(zippedIdentity.gameId == identity.gameId && zippedIdentity.contentSha256 == identity.contentSha256 &&
            zippedIdentity.resourceUri == resource.uriString() && zippedIdentity.archiveMember == "nested/Game.NES",
            "Zipped ROM keeps source and member while sharing saves with the plain ROM");
        RomIdentity fromFile;
        RB_REQUIRE(identifyNesRomFile(path, fromFile) && fromFile.gameId == identity.gameId,
            "File identity helper supports ZIPs");
        std::filesystem::path temporary;
        {
            auto file = prepareRomResource(resource, ConsoleId::Nes, {}, true, *archive);
            RB_REQUIRE(file.ok() && file->extraction && std::filesystem::is_regular_file(file->path()),
                "File-required ZIP core gets a temporary extracted file");
            temporary = file->path();
            std::vector<std::uint8_t> extracted;
            RB_REQUIRE(readFileBytes(temporary, extracted) && extracted == rom, "Temporary extraction contains selected ROM");
        }
        RB_REQUIRE(!std::filesystem::exists(temporary.parent_path()), "Temporary extracted directory is removed after use");
    }
    auto remote = std::make_shared<MockRemoteRomBackend>();
    remote->addDir("/");
    remote->addFile("/Game.nes", rom);
    remote->addFile("/Collection.zip", retroblast::test::makeZip({{"B.nes", rom, false}, {"A.nes", rom, true}}));
    fs.registerBackend("ftp", remote);
    auto remoteRom = fs.resolve("ftp://nas.test/Game.nes");
    RB_REQUIRE(remoteRom.ok(), "Resolve remote ROM");
    auto memory = prepareRomResource(*remoteRom, ConsoleId::Nes);
    RB_REQUIRE(memory.ok() && memory->bytes == rom && remote->readCount == 1 && !memory->source && !memory->extraction,
        "Remote source is read once directly into RAM without materializing a file");
    auto collection = fs.resolve("ftp://nas.test/Collection.zip");
    auto archive = openRomArchive(*collection, ConsoleId::Nes);
    RB_REQUIRE(archive.ok() && (*archive)->members == std::vector<std::string>({"A.nes", "B.nes"}), "Multiple ROMs listed alphabetically");
    RB_REQUIRE(!prepareRomResource(*collection, ConsoleId::Nes, {}, false, *archive), "Multiple-ROM ZIP requires game selection");
    auto selected = prepareRomResource(*collection, ConsoleId::Nes, "B.nes", false, *archive);
    RB_REQUIRE(selected.ok() && selected->bytes == rom && remote->readCount == 2,
        "Selected ZIP game uses cached archive without another network download");
    RB_REQUIRE(!prepareRomResource(*collection, ConsoleId::Nes, "Missing.nes", false, *archive), "Missing ZIP member rejected");
    RomIdentity selectedIdentity = identifyPreparedRom(*selected, *collection, ConsoleId::Nes);
    const auto layout = StorageLayout::fromSingleRoot(root / "data");
    LibraryIndex index(layout);
    LibraryGameEntry entry;
    entry.identity = selectedIdentity;
    entry.coreId = "fceumm";
    index.upsertGame(entry);
    RB_REQUIRE(index.saveIndex(), "Persist ZIP identity");
    LibraryIndex reloaded(layout);
    RB_REQUIRE(reloaded.loadIndex() && reloaded.gamesForConsole(ConsoleId::Nes)[0].identity.archiveMember == "B.nes",
        "Selected archive member persists across app restart");
    auto rejected = [&](std::vector<std::uint8_t> bytes) {
        remote->addFile("/Invalid.zip", std::move(bytes));
        auto resource = fs.resolve("ftp://nas.test/Invalid.zip");
        return !prepareRomResource(*resource, ConsoleId::Nes);
    };
    RB_REQUIRE(rejected({0, 1, 2}), "Truncated ZIP rejected");
    RB_REQUIRE(rejected(retroblast::test::makeZip({{"../Escape.nes", rom, false}})), "Unsafe ZIP member rejected");
    auto corrupt = retroblast::test::makeZip({{"Game.nes", rom, false}});
    corrupt[30 + std::string("Game.nes").size() + 16] ^= 0xFF;
    RB_REQUIRE(rejected(corrupt), "Corrupted stored payload rejected by checksum");
    corrupt = retroblast::test::makeZip({{"Game.nes", rom, true}});
    corrupt[30 + std::string("Game.nes").size()] ^= 0xFF;
    RB_REQUIRE(rejected(corrupt), "Corrupted deflated payload rejected");
    std::filesystem::remove_all(root);
}

void testNamedArchiveAndSafeRotation() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_named_archive";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root);
    RB_REQUIRE(layout.ensureDirectories(), "Prepare archive storage");
    SaveManager saves(layout);
    SaveStateRecord record;
    record.metadata.gameId = "archive_game";
    record.metadata.coreId = "test_core";
    record.metadata.romSha256 = "test_rom";
    record.metadata.coreVersion = "1.2.3";
    record.metadata.screenshotWidth = record.metadata.screenshotHeight = 1;
    record.metadata.screenshotRgba = {10, 20, 30, 255};
    record.coreState = {1, 2, 3, 4};
    auto append = [&](int time) {
        record.metadata.timestampUnix = time;
        const auto id = saves.appendSaveState(ConsoleId::Nes, record, 3);
        RB_REQUIRE(id.has_value(), "Append verified rotating save");
        return *id;
    };
    append(10); const auto anchor = append(20); append(30);
    const auto path = saves.saveStatePath(ConsoleId::Nes, record.metadata.gameId, anchor);
    std::vector<std::uint8_t> original;
    RB_REQUIRE(readFileBytes(path, original), "Read state bundle before promotion");
    RB_REQUIRE(saves.archiveSaveState(ConsoleId::Nes, record.metadata.gameId, anchor, "Before boss / Room: 4? \"Anchor\""), "Archive with a name containing filename punctuation");
    std::vector<std::uint8_t> after;
    RB_REQUIRE(readFileBytes(path, after) && after == original, "Promotion changes metadata without copying or rewriting the state/thumbnail bundle");
    auto archive = saves.listArchivedSaveStates(ConsoleId::Nes, record.metadata.gameId);
    RB_REQUIRE(archive.size() == 1 && archive[0].archiveName == "Before boss / Room: 4? \"Anchor\"" &&
        archive[0].saveId.size() == 36 && archive[0].coreVersion == "1.2.3", "Archive names, stable UUIDs and producing core versions persist");
    const auto uuid = archive[0].saveId;
    RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, record.metadata.gameId).size() == 2, "Archived entries do not count toward the rotating pool");
    for (int time = 40; time < 190; time += 10) append(time);
    RB_REQUIRE(saves.listSaveStateSlots(ConsoleId::Nes, record.metadata.gameId).size() == 3 && std::filesystem::exists(path), "Rotation preserves N recent entries in addition to archives");
    RB_REQUIRE(saves.renameArchivedSaveState(ConsoleId::Nes, record.metadata.gameId, anchor, "Zulu / 秘密"), "Rename accepts UTF-8 without using the name as a path");
    RB_REQUIRE(readFileBytes(path, after) && after == original, "Rename leaves the entire state bundle unchanged");
    const auto newest = saves.listSaveStateSlots(ConsoleId::Nes, record.metadata.gameId).front();
    RB_REQUIRE(saves.archiveSaveState(ConsoleId::Nes, record.metadata.gameId, newest.slotIndex, "alpha"), "Archive another milestone");
    archive = saves.listArchivedSaveStates(ConsoleId::Nes, record.metadata.gameId);
    RB_REQUIRE(archive.size() == 2 && archive[0].archiveName == "alpha" && archive[1].saveId == uuid && archive[0].saveId != uuid,
        "Archives browse by name and retain independent identities");
    RB_REQUIRE(saves.pruneConsoleSaveStates(ConsoleId::Nes, 1) && saves.listSaveStateSlots(ConsoleId::Nes, record.metadata.gameId).size() == 1 &&
        saves.listArchivedSaveStates(ConsoleId::Nes, record.metadata.gameId).size() == 2, "Changing save limits never prunes archive entries");
    const auto kept = saves.listSaveStateSlots(ConsoleId::Nes, record.metadata.gameId).front().slotIndex;
    auto invalid = record; invalid.metadata.coreId.clear();
    RB_REQUIRE(!saves.appendSaveState(ConsoleId::Nes, invalid, 1) && std::filesystem::exists(saves.saveStatePath(ConsoleId::Nes, record.metadata.gameId, kept)),
        "Failed new saves cannot remove the prior good save");
    const auto manifest = layout.saveStatesDir(ConsoleId::Nes, record.metadata.gameId) / "archive.rbcfg";
    std::string index;
    RB_REQUIRE(readFileText(manifest, index), "Read archive index");
    RB_REQUIRE(writeTextAtomic(manifest, "RBARCHIVE_V1\n1 \"truncated"), "Simulate an incomplete archive index");
    RB_REQUIRE(!saves.pruneSaveStates(ConsoleId::Nes, record.metadata.gameId, 1) && !saves.appendSaveState(ConsoleId::Nes, record, 1) && std::filesystem::exists(path),
        "A damaged archive index stops rotation rather than exposing archived states to pruning");
    RB_REQUIRE(writeTextAtomic(manifest, index), "Restore archive index");
    RB_REQUIRE(!saves.renameArchivedSaveState(ConsoleId::Nes, record.metadata.gameId, anchor, "\n") &&
        !saves.renameArchivedSaveState(ConsoleId::Nes, record.metadata.gameId, anchor, std::string(193, 'x')), "Invalid display names leave the archive intact");
    RB_REQUIRE(saves.deleteSaveState(ConsoleId::Nes, record.metadata.gameId, kept) && saves.hasAnySaveState(ConsoleId::Nes, record.metadata.gameId), "An archive-only game still has resumable states");
    RB_REQUIRE(saves.deleteSaveState(ConsoleId::Nes, record.metadata.gameId, anchor) && !std::filesystem::exists(path) &&
        saves.listArchivedSaveStates(ConsoleId::Nes, record.metadata.gameId).size() == 1, "Deleting an archived save removes its bundle and index entry together");

    // Original RBST v1 fixture: no UUID or core-version fields.
    std::vector<std::uint8_t> legacy {'R','B','S','T'};
    auto u32 = [&](unsigned value) { for (unsigned i = 0; i < 4; ++i) legacy.push_back(static_cast<std::uint8_t>(value >> (i * 8))); };
    auto text = [&](std::string value) { u32(static_cast<unsigned>(value.size())); legacy.insert(legacy.end(), value.begin(), value.end()); };
    u32(1); u32(0); text("old_core"); text("legacy_archive"); text("old_rom");
    u32(100); u32(0); u32(1); u32(1); u32(4);
    legacy.insert(legacy.end(), {10,20,30,255}); u32(3); legacy.insert(legacy.end(), {7,8,9});
    const auto oldPath = saves.saveStatePath(ConsoleId::Nes, "legacy_archive", 0);
    RB_REQUIRE(writeFileAtomic(oldPath, legacy.data(), legacy.size()), "Write original-format fixture");
    const auto old = saves.readSaveState(ConsoleId::Nes, "legacy_archive", 0, "old_core", "old_rom");
    RB_REQUIRE(old && old->coreState == std::vector<std::uint8_t>({7,8,9}) && old->metadata.coreVersion.empty(), "Existing saves load without a format migration");
    RB_REQUIRE(saves.archiveSaveState(ConsoleId::Nes, "legacy_archive", 0, "Original save"), "Archive a legacy save without rewriting it");
    RB_REQUIRE(readFileBytes(oldPath, after) && after == legacy && saves.listArchivedSaveStates(ConsoleId::Nes, "legacy_archive")[0].saveId.size() == 36,
        "Legacy archives receive a stable index identity while their binary stays untouched");
    std::filesystem::remove_all(root);
}

void testGenesisSmdNormalizationAndInheritedFolder() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_genesis_smd";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const auto layout = StorageLayout::fromSingleRoot(root / "data");
    CoreStorageConfig config(layout);
    RB_REQUIRE(config.setCoreRomsFolder("ares_md", root.string()), "Set existing ares ROM folder");
    RB_REQUIRE(config.effectiveCoreRomsFolderUri("clownmdemu", ConsoleId::Genesis) ==
        config.effectiveCoreRomsFolderUri("ares_md", ConsoleId::Genesis), "Fast core inherits the source without changing ares config");
    std::vector<std::uint8_t> decoded(32768);
    std::copy_n("SEGA GENESIS    ", 16, decoded.begin() + 0x100);
    decoded[0x211] = 0x5a;
    std::vector<std::uint8_t> smd(decoded.size() + 512);
    for (std::size_t i = 0; i < decoded.size(); ++i)
        smd[512 + i / 16384 * 16384 + (i % 2 ? 0 : 8192) + i % 16384 / 2] = decoded[i];
    kitfs::FileSystem fs;
    auto resource = fs.localResource(root / "original.smd");
    RB_REQUIRE(writeFileAtomic(root / "original.smd", smd.data(), smd.size()), "Create interleaved SMD fixture");
    auto prepared = prepareRomResource(resource, ConsoleId::Genesis, {}, true, {}, true);
    RB_REQUIRE(prepared && prepared->bytes == decoded && prepared->path().extension() == ".md",
        "Fast core receives a normalized MD temporary file");
    auto original = resource.readAll();
    RB_REQUIRE(original && *original == smd, "Original SMD source remains unchanged");
    const auto packed = retroblast::test::makeZip({{"inside/game.smd", smd, true}});
    auto archive = fs.localResource(root / "collection.zip");
    RB_REQUIRE(writeFileAtomic(root / "collection.zip", packed.data(), packed.size()), "Create zipped SMD fixture");
    auto member = prepareRomResource(archive, ConsoleId::Genesis, "inside/game.smd", true, {}, true);
    RB_REQUIRE(member && member->bytes == decoded && member->path().extension() == ".md",
        "Zipped SMD members retain support in the new core");
    std::filesystem::remove_all(root);
}

void testHiddenOneShotResumeStorage() {
    const auto root = std::filesystem::current_path() / "build" / "resume-storage-test";
    std::filesystem::remove_all(root);
    const auto layout = StorageLayout::fromSingleRoot(root);
    SaveManager saves(layout);
    SaveStateRecord record;
    record.metadata.gameId = "game-one";
    record.metadata.coreId = "ares";
    record.metadata.coreVersion = "1";
    record.metadata.romSha256 = "rom-one";
    record.coreState = {1, 2, 3};
    RB_REQUIRE(saves.writeBatterySave(ConsoleId::Genesis, record.metadata.gameId, {4, 5}), "Seed independent battery save");
    RB_REQUIRE(saves.appendSaveState(ConsoleId::Genesis, record, 2).has_value(), "Seed an existing Recent state");
    RB_REQUIRE(saves.archiveSaveState(ConsoleId::Genesis, record.metadata.gameId, 0, "Keep"), "Seed an archived state");
    RB_REQUIRE(saves.appendSaveState(ConsoleId::Genesis, record, 2).has_value(), "Seed retained Recent state");
    std::vector<std::uint8_t> original;
    RB_REQUIRE(readFileBytes(saves.saveStatePath(ConsoleId::Genesis, record.metadata.gameId, 0), original), "Read original archive");

    std::string error = "old error";
    RB_REQUIRE(!saves.readResumeState(ConsoleId::Genesis, "missing", "ares", "rom-one", "1", &error) && error.empty(),
        "Missing resume is distinct from a read failure");
    RB_REQUIRE(saves.writeResumeState(ConsoleId::Genesis, record, &error), "Write hidden resume atomically");
    record.coreState = {7, 8, 9};
    RB_REQUIRE(saves.writeResumeState(ConsoleId::Genesis, record), "Replace the one-shot without appending history");
    auto otherCore = record;
    otherCore.metadata.coreId = "clownmdemu";
    otherCore.coreState = {10};
    RB_REQUIRE(saves.writeResumeState(ConsoleId::Genesis, otherCore), "Same game has an independent per-core resume");
    auto otherGame = record;
    otherGame.metadata.gameId = "game-two";
    RB_REQUIRE(saves.writeResumeState(ConsoleId::Genesis, otherGame), "Another game has an independent resume");
    auto loaded = saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "rom-one", "1", &error);
    RB_REQUIRE(loaded && loaded->coreState == record.coreState && error.empty(), "Resume round trip preserves latest payload");
    RB_REQUIRE(!saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "different-rom", "1", &error) && !error.empty(),
        "Wrong ROM is an explicit incompatible-resume error");
    RB_REQUIRE(!saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "rom-one", "2", &error) && !error.empty(),
        "Changed core version cannot silently restore");
    RB_REQUIRE(saves.pruneConsoleSaveStates(ConsoleId::Genesis, 1) &&
        saves.listSaveStateSlots(ConsoleId::Genesis, "game-one").size() == 1 &&
        saves.listArchivedSaveStates(ConsoleId::Genesis, "game-one").size() == 1,
        "Hidden resumes neither appear in lists nor affect rotation");
    RB_REQUIRE(saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "rom-one", "1").has_value(),
        "History pruning does not consume resume");
    RB_REQUIRE(saves.deleteResumeState(ConsoleId::Genesis, "game-one", "ares", &error), "Explicit successful-start consumption");
    RB_REQUIRE(!saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "rom-one", "1", &error) && error.empty() &&
        saves.readResumeState(ConsoleId::Genesis, "game-one", "clownmdemu", "rom-one", "1").has_value() &&
        saves.readResumeState(ConsoleId::Genesis, "game-two", "ares", "rom-one", "1").has_value(),
        "Consumption deletes only the selected game/core resume");
    std::vector<std::uint8_t> after;
    RB_REQUIRE(readFileBytes(saves.saveStatePath(ConsoleId::Genesis, "game-one", 0), after) && after == original &&
        saves.readBatterySave(ConsoleId::Genesis, "game-one") == std::vector<std::uint8_t>({4, 5}),
        "Resume operations leave archive bytes and battery RAM unchanged");
    const auto path = saves.resumeStatePath(ConsoleId::Genesis, "game-one", "ares");
    RB_REQUIRE(writeTextAtomic(path, "damaged"), "Seed corrupt resume");
    RB_REQUIRE(!saves.readResumeState(ConsoleId::Genesis, "game-one", "ares", "rom-one", "1", &error) && !error.empty() &&
        std::filesystem::exists(path), "Corrupt resume reports an error without being consumed on read");
    std::filesystem::remove(path);
    std::filesystem::create_directories(path / "nonempty");
    RB_REQUIRE(!saves.writeResumeState(ConsoleId::Genesis, record, &error) && !error.empty(), "Resume write failure is explicit");
    RB_REQUIRE(!saves.deleteResumeState(ConsoleId::Genesis, "game-one", "ares", &error) && !error.empty(),
        "Resume deletion failure is explicit");
    std::filesystem::remove_all(root);
}

void runAll() {
    testHiddenOneShotResumeStorage();
    testGenesisSmdNormalizationAndInheritedFolder();
    testNamedArchiveAndSafeRotation();
    testZipAndDirectSourceRomLoading();
    testRollingSaveHistoryAndEmulatorSettings();
    testSha256AndRomIdentity();
    testSaveSeparationVisualStatesAndTvosEvictionRecovery();
    testCoreStorageConfigAndPerCoreKitfsScanning();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("StorageTests", &runAll);
}
