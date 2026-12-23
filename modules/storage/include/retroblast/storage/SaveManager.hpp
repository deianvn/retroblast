#pragma once

#include "retroblast/adapters/Types.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace retroblast::storage {

struct SaveStateSlotMetadata {
    int slotIndex { 0 };
    std::string coreId;
    std::string gameId;
    std::string romSha256;
    std::int64_t timestampUnix { 0 };
    std::uint32_t screenshotWidth { 0 };
    std::uint32_t screenshotHeight { 0 };
    std::vector<std::uint8_t> screenshotRgba;
    std::string saveId;
    std::string coreVersion;
    std::string archiveName;
};

struct SaveStateRecord {
    SaveStateSlotMetadata metadata;
    std::vector<std::uint8_t> coreState;
};

class SaveManager {
public:
    explicit SaveManager(StorageLayout layout);

    // Battery saves are stored and backed up separately from save states.
    bool writeBatterySave(
        adapters::ConsoleId console,
        const std::string& gameId,
        const std::vector<std::uint8_t>& ram,
        std::string* errorOut = nullptr
    ) const;

    std::vector<std::uint8_t> readBatterySave(
        adapters::ConsoleId console,
        const std::string& gameId
    ) const;

    bool exportBatteryBackup(
        adapters::ConsoleId console,
        const std::string& gameId,
        const std::filesystem::path& destinationPath,
        std::string* errorOut = nullptr
    ) const;

    bool restoreBatteryBackup(
        adapters::ConsoleId console,
        const std::string& gameId,
        const std::filesystem::path& sourcePath,
        std::string* errorOut = nullptr
    ) const;

    // Visual save states with atomic writes and core/ROM version validation.
    bool writeSaveState(
        adapters::ConsoleId console,
        const SaveStateRecord& record,
        std::string* errorOut = nullptr
    ) const;

    // Each append allocates a fresh ID, commits atomically, then removes the oldest entries.
    std::optional<int> appendSaveState(adapters::ConsoleId console, SaveStateRecord record,
        std::size_t limit = 20, std::string* errorOut = nullptr) const;
    bool pruneSaveStates(adapters::ConsoleId console, const std::string& gameId,
        std::size_t limit, std::string* errorOut = nullptr) const;
    bool pruneConsoleSaveStates(adapters::ConsoleId console, std::size_t limit,
        std::string* errorOut = nullptr) const;

    std::optional<SaveStateRecord> readSaveState(
        adapters::ConsoleId console,
        const std::string& gameId,
        int slotIndex,
        const std::string& expectedCoreId,
        const std::string& expectedRomSha256,
        std::string* errorOut = nullptr
    ) const;

    std::vector<SaveStateSlotMetadata> listSaveStateSlots(
        adapters::ConsoleId console,
        const std::string& gameId
    ) const;

    // Archive promotion/rename changes only a small atomic per-game index.
    // Archived state bundles remain immutable and are excluded from rotation.
    bool archiveSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex,
        const std::string& name, std::string* errorOut = nullptr) const;
    bool renameArchivedSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex,
        const std::string& name, std::string* errorOut = nullptr) const;
    bool deleteSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex,
        std::string* errorOut = nullptr) const;
    std::vector<SaveStateSlotMetadata> listArchivedSaveStates(adapters::ConsoleId console,
        const std::string& gameId, std::string* errorOut = nullptr) const;

    bool hasAnySaveState(adapters::ConsoleId console, const std::string& gameId) const;

    // Hidden, core-specific one-shot resumes never participate in history or archive rotation.
    bool writeResumeState(adapters::ConsoleId console, const SaveStateRecord& record,
        std::string* errorOut = nullptr) const;
    // Absence returns nullopt with an empty error; damaged/incompatible resumes report an error.
    std::optional<SaveStateRecord> readResumeState(adapters::ConsoleId console,
        const std::string& gameId, const std::string& coreId, const std::string& romSha256,
        const std::string& coreVersion, std::string* errorOut = nullptr) const;
    // Call only after a successful start, including a successful fresh-start fallback.
    bool deleteResumeState(adapters::ConsoleId console, const std::string& gameId,
        const std::string& coreId, std::string* errorOut = nullptr) const;
    std::filesystem::path resumeStatePath(adapters::ConsoleId console,
        const std::string& gameId, const std::string& coreId) const;

    std::filesystem::path batterySavePath(adapters::ConsoleId console, const std::string& gameId) const;
    std::filesystem::path saveStatePath(adapters::ConsoleId console, const std::string& gameId, int slotIndex) const;

private:
    std::vector<SaveStateSlotMetadata> listStates(adapters::ConsoleId console,
        const std::string& gameId, bool archived, std::string* errorOut = nullptr) const;
    StorageLayout layout_;
};

} // namespace retroblast::storage
