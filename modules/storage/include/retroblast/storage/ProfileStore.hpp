#pragma once

#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/NavigationProfile.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <string>
#include <vector>

namespace retroblast::storage {

class ProfileStore {
public:
    explicit ProfileStore(StorageLayout layout);

    bool saveNavigationProfiles(const std::vector<input::NavigationProfile>& profiles, std::string* errorOut = nullptr) const;
    std::vector<input::NavigationProfile> loadNavigationProfiles(std::string* errorOut = nullptr) const;

    bool saveProfiles(
        const std::vector<input::MappingProfile>& profiles,
        std::string* errorOut = nullptr
    ) const;

    std::vector<input::MappingProfile> loadProfiles(std::string* errorOut = nullptr) const;

    bool savePortPreferences(
        adapters::ConsoleId console,
        const std::string& gameId,
        const std::vector<input::SavedPortPreference>& preferences,
        std::string* errorOut = nullptr
    ) const;

    std::vector<input::SavedPortPreference> loadPortPreferences(
        adapters::ConsoleId console,
        const std::string& gameId
    ) const;

private:
    StorageLayout layout_;
};

} // namespace retroblast::storage
