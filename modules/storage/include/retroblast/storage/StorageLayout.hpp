#pragma once

#include "retroblast/adapters/Types.hpp"

#include <filesystem>
#include <string>

namespace retroblast::storage {

// Separates ROMs, BIOS, metadata, battery saves, save states, cheats, and profiles.
// Supports splitting persistent user data from tvOS-evictable large media caches.
struct StorageLayout {
    std::filesystem::path persistentRoot;
    std::filesystem::path cacheableRoot;

    static StorageLayout fromSingleRoot(const std::filesystem::path& root);
    static StorageLayout fromSplitRoots(
        const std::filesystem::path& persistent,
        const std::filesystem::path& cacheable
    );

    std::filesystem::path romsDir(adapters::ConsoleId console) const;
    std::filesystem::path biosDir() const;
    std::filesystem::path metadataDir() const;
    std::filesystem::path batterySavesDir(adapters::ConsoleId console) const;
    std::filesystem::path saveStatesDir(adapters::ConsoleId console, const std::string& gameId) const;
    std::filesystem::path cheatsDir(adapters::ConsoleId console) const;
    std::filesystem::path profilesDir() const;
    std::filesystem::path backupsDir() const;

    bool ensureDirectories(std::string* errorOut = nullptr) const;
};

} // namespace retroblast::storage
