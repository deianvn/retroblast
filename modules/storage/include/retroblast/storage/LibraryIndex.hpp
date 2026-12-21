#pragma once

#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/storage/RomIdentity.hpp"
#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <kitfs/FileSystem.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace retroblast::storage {

struct LibraryGameEntry {
    RomIdentity identity;
    std::string coreId; // Empty for legacy/default-core entries; explicit when tied to a specific core
    std::string customTitle;
    bool favourite { false };
    std::int64_t lastPlayedUnix { 0 };
    bool resumeAvailable { false };
    bool listed { true }; // Old source metadata is retained for identity/favourite resolution after lazy loading.
    bool fileAvailable { true }; // false when evicted on tvOS until recovered/re-imported

    const std::string& title() const noexcept {
        return customTitle.empty() ? identity.displayTitle : customTitle;
    }
};

struct LibraryScanResult {
    std::size_t scannedCount { 0 };
    bool succeeded { false };
    bool authRequired { false };
    std::string errorMessage;
};

class LibraryIndex {
public:
    explicit LibraryIndex(StorageLayout layout);

    // Automatically discovers ROMs in the default local console folder without manual playlists.
    std::size_t scanConsole(
        adapters::ConsoleId console,
        const adapters::ConsoleAdapter& adapter,
        const SaveManager& saves
    );

    // Protocol-agnostic KitFS scan of a specific core's ROMs folder (Local, WebDAV, FTP, SMB).
    LibraryScanResult scanCoreFolder(
        kitfs::FileSystem& fs,
        adapters::ConsoleId console,
        const std::string& coreId,
        std::string_view folderUriOrPath,
        const adapters::ConsoleAdapter& adapter,
        const SaveManager& saves,
        bool replaceExistingForCore = false,
        int maxDepth = 5
    );

    // Checks existing entries against disk / KitFS (detecting tvOS cache eviction cleanly
    // without falsely marking unconnected remote shares as evicted).
    std::size_t verifyFilesAndFlagEvicted(kitfs::FileSystem* fs = nullptr);

    void upsertGame(LibraryGameEntry entry);
    bool setFavourite(const std::string& gameId, bool favourite);
    bool renameGame(const std::string& gameId, const std::string& newTitle);
    bool recordPlayed(const std::string& gameId, std::int64_t timestampUnix, bool hasResume);

    std::vector<LibraryGameEntry> gamesForConsole(adapters::ConsoleId console) const;
    std::vector<LibraryGameEntry> gamesForCore(
        adapters::ConsoleId console,
        const std::string& coreId,
        bool includeLegacyUnassigned = true
    ) const;
    std::vector<LibraryGameEntry> favouritesForConsole(adapters::ConsoleId console) const;
    std::vector<LibraryGameEntry> recentForConsole(adapters::ConsoleId console) const;
    std::vector<LibraryGameEntry> evictedGames() const;

    bool saveIndex(std::string* errorOut = nullptr) const;
    bool loadIndex(std::string* errorOut = nullptr);

private:
    StorageLayout layout_;
    std::vector<LibraryGameEntry> entries_;
};

} // namespace retroblast::storage
