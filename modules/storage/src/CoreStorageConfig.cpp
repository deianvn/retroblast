#include "retroblast/storage/CoreStorageConfig.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/Uri.hpp>

#include <algorithm>
#include <filesystem>
#include <sstream>

namespace retroblast::storage {
namespace {

std::string escapeField(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        if (ch == '%' || ch == '|' || ch == '\n' || ch == '\r') {
            static constexpr char kHex[] = "0123456789ABCDEF";
            out.push_back('%');
            out.push_back(kHex[(ch >> 4) & 0xFu]);
            out.push_back(kHex[ch & 0xFu]);
        } else {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::string unescapeField(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()) {
            const int hi = hexVal(input[i + 1]);
            const int lo = hexVal(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

std::vector<std::string> splitBy(std::string_view s, char delim) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= s.size()) {
        const auto pos = s.find(delim, start);
        if (pos == std::string_view::npos) {
            parts.emplace_back(s.substr(start));
            break;
        }
        parts.emplace_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

} // namespace

CoreStorageConfig::CoreStorageConfig(StorageLayout layout) : layout_(std::move(layout)) {
}

bool CoreStorageConfig::setCoreRomsFolder(
    const std::string& coreId,
    std::string_view uriOrPath,
    std::string* errorOut
) {
    if (coreId.empty()) {
        if (errorOut) {
            *errorOut = "Core ID cannot be empty.";
        }
        return false;
    }
    auto parsed = kitfs::Uri::parse(uriOrPath);
    if (!parsed) {
        if (errorOut) {
            *errorOut = parsed.error().message;
        }
        return false;
    }
    coreRomsFolders_[coreId] = parsed->withoutCredentials().toString(false);
    return true;
}

bool CoreStorageConfig::clearCoreRomsFolder(const std::string& coreId) {
    return coreRomsFolders_.erase(coreId) > 0;
}

std::optional<std::string> CoreStorageConfig::coreRomsFolder(const std::string& coreId) const {
    const auto it = coreRomsFolders_.find(coreId);
    if (it == coreRomsFolders_.end() || it->second.empty()) {
        return std::nullopt;
    }
    return it->second;
}

bool CoreStorageConfig::hasCustomCoreRomsFolder(const std::string& coreId) const {
    return coreRomsFolder(coreId).has_value();
}

std::string CoreStorageConfig::effectiveCoreRomsFolderUri(
    const std::string& coreId,
    adapters::ConsoleId console
) const {
    if (const auto custom = coreRomsFolder(coreId); custom.has_value()) {
        return *custom;
    }
    if (coreId == "clownmdemu" && console == adapters::ConsoleId::Genesis)
        if (const auto inherited = coreRomsFolder("ares_md")) return *inherited;
    return kitfs::Uri::fromLocalPath(layout_.romsDir(console)).toString(false);
}

bool CoreStorageConfig::upsertMount(kitfs::MountConfig mount, std::string* errorOut) {
    if (mount.id.empty()) {
        if (errorOut) {
            *errorOut = "Mount ID cannot be empty.";
        }
        return false;
    }
    auto parsed = kitfs::Uri::parse(mount.rootUri);
    if (!parsed) {
        if (errorOut) {
            *errorOut = parsed.error().message;
        }
        return false;
    }
    mount.rootUri = parsed->withoutCredentials().toString(false);
    if (mount.label.empty()) {
        mount.label = mount.id;
    }
    mount.defaultCredentials.reset();

    for (auto& existing : customMounts_) {
        if (existing.id == mount.id) {
            existing = std::move(mount);
            return true;
        }
    }
    customMounts_.push_back(std::move(mount));
    return true;
}

bool CoreStorageConfig::removeMount(std::string_view id) {
    const auto before = customMounts_.size();
    customMounts_.erase(
        std::remove_if(
            customMounts_.begin(),
            customMounts_.end(),
            [id](const kitfs::MountConfig& m) { return m.id == id; }
        ),
        customMounts_.end()
    );
    return customMounts_.size() != before;
}

void CoreStorageConfig::applyMountsTo(kitfs::FileSystem& fs) const {
    for (const auto& mount : customMounts_) {
        (void)fs.addMount(mount);
    }
}

void CoreStorageConfig::setDefaultFilenameEncoding(std::string encodingKey) {
    defaultFilenameEncoding_ = encodingKey.empty()
        ? "auto"
        : std::string(kitfs::textEncodingKey(kitfs::textEncodingFromKey(encodingKey)));
}

bool CoreStorageConfig::save(std::string* errorOut) const {
    std::ostringstream out;
    out << "RBKITFS_V1\n";
    out << "FSENC|" << escapeField(defaultFilenameEncoding_) << '\n';

    std::vector<std::string> sortedCores;
    sortedCores.reserve(coreRomsFolders_.size());
    for (const auto& [coreId, uri] : coreRomsFolders_) {
        sortedCores.push_back(coreId);
    }
    std::sort(sortedCores.begin(), sortedCores.end());

    for (const auto& coreId : sortedCores) {
        const auto it = coreRomsFolders_.find(coreId);
        if (it != coreRomsFolders_.end() && !it->second.empty()) {
            out << "CORE|" << escapeField(coreId) << '|' << escapeField(it->second) << '\n';
        }
    }

    for (const auto& m : customMounts_) {
        out << "MOUNT|"
            << escapeField(m.id) << '|'
            << escapeField(m.label) << '|'
            << escapeField(m.rootUri) << '|'
            << (m.requiresCredentials ? "1" : "0") << '|'
            << (m.readOnly ? "1" : "0") << '|'
            << (m.filenameEncoding.has_value() ? escapeField(kitfs::textEncodingKey(*m.filenameEncoding)) : "") << '\n';
    }

    return writeTextAtomic(layout_.metadataDir() / "kitfs_config.rbcfg", out.str(), errorOut);
}

bool CoreStorageConfig::load(std::string* errorOut) {
    const auto path = layout_.metadataDir() / "kitfs_config.rbcfg";
    if (!std::filesystem::exists(path)) {
        coreRomsFolders_.clear();
        customMounts_.clear();
        defaultFilenameEncoding_ = "auto";
        return true;
    }

    std::string text;
    if (!readFileText(path, text, 4u * 1024u * 1024u, errorOut)) {
        return false;
    }

    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "RBKITFS_V1") {
        if (errorOut) {
            *errorOut = "Unsupported KitFS config file version.";
        }
        return false;
    }

    coreRomsFolders_.clear();
    customMounts_.clear();
    defaultFilenameEncoding_ = "auto";

    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cols = splitBy(line, '|');
        if (cols.empty()) {
            continue;
        }
        if (cols[0] == "FSENC" && cols.size() >= 2) {
            setDefaultFilenameEncoding(unescapeField(cols[1]));
        } else if (cols[0] == "CORE" && cols.size() >= 3) {
            const std::string coreId = unescapeField(cols[1]);
            const std::string uri = unescapeField(cols[2]);
            if (!coreId.empty() && !uri.empty()) {
                (void)setCoreRomsFolder(coreId, uri);
            }
        } else if (cols[0] == "MOUNT" && cols.size() >= 6) {
            kitfs::MountConfig mount;
            mount.id = unescapeField(cols[1]);
            mount.label = unescapeField(cols[2]);
            mount.rootUri = unescapeField(cols[3]);
            mount.requiresCredentials = (cols[4] == "1");
            mount.readOnly = (cols[5] == "1");
            if (cols.size() >= 7 && !cols[6].empty()) {
                mount.filenameEncoding = kitfs::textEncodingFromKey(unescapeField(cols[6]));
            }
            (void)upsertMount(std::move(mount));
        }
    }
    for (const auto& migration : {std::pair{"swanstation", "mednafen_psx"}, std::pair{"swanstation", "pcsx_rearmed"},
                                  std::pair{"bsnes2014_performance", "supafaust"}, std::pair{"blastem", "ares_md"},
                                  std::pair{"parallel_n64", "mupen64plus_next"}}) {
        if (!hasCustomCoreRomsFolder(migration.second))
            if (const auto old = coreRomsFolder(migration.first)) setCoreRomsFolder(migration.second, *old);
    }
    return true;
}

} // namespace retroblast::storage
