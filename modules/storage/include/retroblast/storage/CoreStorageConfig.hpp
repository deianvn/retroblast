#pragma once

#include "retroblast/adapters/Types.hpp"
#include "retroblast/storage/StorageLayout.hpp"

#include <kitfs/FileSystem.hpp>
#include <kitfs/Types.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace retroblast::storage {

// Persists per-core ROM folder URIs (Local, WebDAV, FTP, SMB) and user-configured KitFS mounts.
class CoreStorageConfig {
public:
    explicit CoreStorageConfig(StorageLayout layout);

    // Core-specific ROMs folder configuration (keyed by coreId, e.g. "fceumm").
    // Accepts either a KitFS URI (file://, webdav://, ftp://, smb://) or a plain local path.
    bool setCoreRomsFolder(
        const std::string& coreId,
        std::string_view uriOrPath,
        std::string* errorOut = nullptr
    );
    bool clearCoreRomsFolder(const std::string& coreId);
    std::optional<std::string> coreRomsFolder(const std::string& coreId) const;
    bool hasCustomCoreRomsFolder(const std::string& coreId) const;
    const std::unordered_map<std::string, std::string>& allCoreRomsFolders() const noexcept {
        return coreRomsFolders_;
    }

    // Returns the configured custom URI for coreId if set, otherwise the default local romsDir URI.
    std::string effectiveCoreRomsFolderUri(
        const std::string& coreId,
        adapters::ConsoleId console
    ) const;

    // User-configured KitFS storage mounts (Local, WebDAV, FTP, SMB).
    bool upsertMount(kitfs::MountConfig mount, std::string* errorOut = nullptr);
    bool removeMount(std::string_view id);
    const std::vector<kitfs::MountConfig>& customMounts() const noexcept { return customMounts_; }
    void applyMountsTo(kitfs::FileSystem& fs) const;

    // Default fallback filename encoding passed into KitFS on init (e.g. "auto", "cp1251", "cp1253").
    void setDefaultFilenameEncoding(std::string encodingKey);
    const std::string& defaultFilenameEncoding() const noexcept { return defaultFilenameEncoding_; }

    bool save(std::string* errorOut = nullptr) const;
    bool load(std::string* errorOut = nullptr);

private:
    StorageLayout layout_;
    std::unordered_map<std::string, std::string> coreRomsFolders_;
    std::vector<kitfs::MountConfig> customMounts_;
    std::string defaultFilenameEncoding_ { "auto" };
};

} // namespace retroblast::storage
