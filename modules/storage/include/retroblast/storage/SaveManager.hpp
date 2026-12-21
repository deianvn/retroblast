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

    bool hasAnySaveState(adapters::ConsoleId console, const std::string& gameId) const;

    std::filesystem::path batterySavePath(adapters::ConsoleId console, const std::string& gameId) const;
    std::filesystem::path saveStatePath(adapters::ConsoleId console, const std::string& gameId, int slotIndex) const;

private:
    StorageLayout layout_;
};

} // namespace retroblast::storage
