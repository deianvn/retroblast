#pragma once

#include "retroblast/adapters/Types.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <string>
#include <vector>

namespace retroblast::storage {

class CheatStore {
public:
    explicit CheatStore(StorageLayout layout);

    bool saveGameCheats(
        adapters::ConsoleId console,
        const std::string& gameId,
        const std::vector<adapters::CheatGroup>& groups,
        std::string* errorOut = nullptr
    ) const;

    std::vector<adapters::CheatGroup> loadGameCheats(
        adapters::ConsoleId console,
        const std::string& gameId,
        std::string* errorOut = nullptr
    ) const;

    std::filesystem::path cheatFilePath(
        adapters::ConsoleId console,
        const std::string& gameId
    ) const;

private:
    StorageLayout layout_;
};

} // namespace retroblast::storage
