#include "TestHarness.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include "retroblast/storage/CoreStorageConfig.hpp"
#include "retroblast/storage/LibraryIndex.hpp"
#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/RomIdentity.hpp"
#include "retroblast/storage/SaveManager.hpp"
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
    RB_REQUIRE(profStore.saveProfiles({ prof }), "Save controller profiles");
    const auto reloadedProfs = profStore.loadProfiles();
    RB_REQUIRE(reloadedProfs.size() == 1 && reloadedProfs[0].turboSpeed == TurboSpeed::VeryFast,
        "Reloaded controller profiles match");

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
    cfg.setDefaultFilenameEncoding("cp1251");
    RB_REQUIRE(cfg.save(), "Save CoreStorageConfig");

    CoreStorageConfig reloadedCfg(layout);
    RB_REQUIRE(reloadedCfg.load(), "Reload CoreStorageConfig");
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

    const auto fceGames = index.gamesForCore(ConsoleId::Nes, "fceumm", true);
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
    const auto updatedFce = index.gamesForCore(ConsoleId::Nes, "fceumm", true);
    RB_REQUIRE(updatedFce.size() == 2, "FCEUmm now has 2 games");
    bool preservedAlpha = false;
    for (const auto& g : updatedFce) {
        if (g.identity.gameId == fceGames[0].identity.gameId) {
            preservedAlpha = (g.favourite && g.title() == "My Alpha Classic");
        }
    }
    RB_REQUIRE(preservedAlpha, "Favourite and custom title preserved across folder switch by content hash");

    // Persist V2 index and reload; disconnect remote backend and verify remote game is NOT falsely evicted.
    RB_REQUIRE(index.saveIndex(), "Save V2 LibraryIndex");
    fs.disconnectAll();

    LibraryIndex reloadedIdx(layout);
    RB_REQUIRE(reloadedIdx.loadIndex(), "Reload V2 LibraryIndex");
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

void runAll() {
    testSha256AndRomIdentity();
    testSaveSeparationVisualStatesAndTvosEvictionRecovery();
    testCoreStorageConfigAndPerCoreKitfsScanning();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("StorageTests", &runAll);
}
