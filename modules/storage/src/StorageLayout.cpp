#include "retroblast/storage/StorageLayout.hpp"

namespace retroblast::storage {

StorageLayout StorageLayout::fromSingleRoot(const std::filesystem::path& root) {
    return StorageLayout { root, root };
}

StorageLayout StorageLayout::fromSplitRoots(
    const std::filesystem::path& persistent,
    const std::filesystem::path& cacheable
) {
    return StorageLayout { persistent, cacheable };
}

std::filesystem::path StorageLayout::romsDir(adapters::ConsoleId console) const {
    return cacheableRoot / "roms" / adapters::consoleKey(console);
}

std::filesystem::path StorageLayout::biosDir() const {
    return cacheableRoot / "bios";
}

std::filesystem::path StorageLayout::metadataDir() const {
    return persistentRoot / "metadata";
}

std::filesystem::path StorageLayout::batterySavesDir(adapters::ConsoleId console) const {
    return persistentRoot / "saves" / "battery" / adapters::consoleKey(console);
}

std::filesystem::path StorageLayout::saveStatesDir(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    return persistentRoot / "saves" / "states" / adapters::consoleKey(console) / gameId;
}

std::filesystem::path StorageLayout::cheatsDir(adapters::ConsoleId console) const {
    return persistentRoot / "cheats" / adapters::consoleKey(console);
}

std::filesystem::path StorageLayout::profilesDir() const {
    return persistentRoot / "profiles";
}

std::filesystem::path StorageLayout::backupsDir() const {
    return persistentRoot / "backups";
}

bool StorageLayout::ensureDirectories(std::string* errorOut) const {
    std::error_code ec;
    std::vector<std::filesystem::path> dirs {
        romsDir(adapters::ConsoleId::Nes),
        biosDir(),
        metadataDir(),
        batterySavesDir(adapters::ConsoleId::Nes),
        persistentRoot / "saves" / "states" / adapters::consoleKey(adapters::ConsoleId::Nes),
        cheatsDir(adapters::ConsoleId::Nes),
        profilesDir(),
        backupsDir(),
    };
    for (const auto console : {adapters::ConsoleId::Snes, adapters::ConsoleId::Genesis,
        adapters::ConsoleId::GameBoy, adapters::ConsoleId::GameBoyColor, adapters::ConsoleId::Gba,
        adapters::ConsoleId::PlayStation, adapters::ConsoleId::N64}) {
        dirs.push_back(romsDir(console));
        dirs.push_back(batterySavesDir(console));
        dirs.push_back(saveStatesDir(console, ""));
        dirs.push_back(cheatsDir(console));
    }
    for (const auto& dir : dirs) {
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            if (errorOut) {
                *errorOut = "Failed to create storage directory '" + dir.string() + "': " + ec.message();
            }
            return false;
        }
    }
    return true;
}

} // namespace retroblast::storage
