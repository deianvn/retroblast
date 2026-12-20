#include "retroblast/storage/LibraryIndex.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/Uri.hpp>

#include <algorithm>
#include <functional>
#include <sstream>
#include <unordered_map>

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

LibraryIndex::LibraryIndex(StorageLayout layout) : layout_(std::move(layout)) {
}

std::size_t LibraryIndex::scanConsole(
    adapters::ConsoleId console,
    const adapters::ConsoleAdapter& adapter,
    const SaveManager& saves
) {
    const auto romDir = layout_.romsDir(console);
    std::error_code ec;
    if (!std::filesystem::exists(romDir, ec)) {
        return 0;
    }

    std::size_t addedOrUpdated = 0;
    for (const auto& file : std::filesystem::recursive_directory_iterator(romDir, ec)) {
        if (!file.is_regular_file()) {
            continue;
        }
        const std::string ext = file.path().extension().string();
        if (!adapter.supportsExtension(ext)) {
            continue;
        }
        RomIdentity id;
        if (console == adapters::ConsoleId::Nes) {
            if (!identifyNesRomFile(file.path(), id, nullptr)) {
                continue;
            }
        } else {
            std::vector<std::uint8_t> bytes;
            if (!readFileBytes(file.path(), bytes)) {
                continue;
            }
            id.console = console;
            id.filePath = file.path();
            id.displayTitle = file.path().stem().string();
            id.sizeBytes = bytes.size();
            id.contentSha256 = sha256Hex(bytes);
            id.gameId = id.contentSha256.substr(0, 16);
        }

        LibraryGameEntry entry;
        entry.identity = std::move(id);
        entry.coreId = adapter.profile().defaultCoreId;
        entry.resumeAvailable = saves.hasAnySaveState(console, entry.identity.gameId);
        entry.fileAvailable = true;
        upsertGame(std::move(entry));
        ++addedOrUpdated;
    }
    return addedOrUpdated;
}

LibraryScanResult LibraryIndex::scanCoreFolder(
    kitfs::FileSystem& fs,
    adapters::ConsoleId console,
    const std::string& coreId,
    std::string_view folderUriOrPath,
    const adapters::ConsoleAdapter& adapter,
    const SaveManager& saves,
    bool replaceExistingForCore,
    int maxDepth
) {
    LibraryScanResult result;
    auto rootUriRes = kitfs::Uri::parse(folderUriOrPath);
    if (!rootUriRes) {
        result.errorMessage = rootUriRes.error().message;
        return result;
    }

    const kitfs::Uri rootUri = rootUriRes->withoutCredentials();
    auto topEntries = fs.list(rootUri);
    if (!topEntries) {
        result.authRequired = topEntries.error().isAuthError();
        result.errorMessage = topEntries.error().message;
        return result;
    }

    struct SavedMeta {
        std::string customTitle;
        bool favourite { false };
        std::int64_t lastPlayedUnix { 0 };
        bool resumeAvailable { false };
    };
    std::unordered_map<std::string, SavedMeta> preservedMeta;

    if (replaceExistingForCore) {
        const bool isDefaultCore = (coreId == adapter.profile().defaultCoreId);
        auto shouldRemove = [&](const LibraryGameEntry& e) {
            if (e.identity.console != console) {
                return false;
            }
            if (e.coreId == coreId) {
                return true;
            }
            return isDefaultCore && e.coreId.empty();
        };

        for (const auto& e : entries_) {
            if (shouldRemove(e)) {
                preservedMeta[e.identity.gameId] = {
                    e.customTitle,
                    e.favourite,
                    e.lastPlayedUnix,
                    e.resumeAvailable
                };
            }
        }
        entries_.erase(
            std::remove_if(entries_.begin(), entries_.end(), shouldRemove),
            entries_.end()
        );
    }

    std::function<void(const std::vector<kitfs::Entry>&, int)> walkEntries;
    walkEntries = [&](const std::vector<kitfs::Entry>& entries, int depth) {
        for (const auto& item : entries) {
            if (item.hidden || (!item.name.empty() && item.name.front() == '.')) {
                continue;
            }
            auto itemUri = kitfs::Uri::parse(item.uri);
            if (!itemUri) {
                continue;
            }
            if (item.isDirectory()) {
                if (depth < maxDepth) {
                    auto subList = fs.list(*itemUri);
                    if (subList.ok()) {
                        walkEntries(*subList, depth + 1);
                    }
                }
                continue;
            }
            if (!item.isFile()) {
                continue;
            }

            const std::string ext = std::filesystem::path(item.name).extension().string();
            if (!adapter.supportsExtension(ext)) {
                continue;
            }

            RomIdentity id;
            if (!identifyRomResource(fs.resource(*itemUri), console, id, nullptr)) {
                continue;
            }

            LibraryGameEntry gameEntry;
            gameEntry.identity = std::move(id);
            gameEntry.coreId = coreId;
            gameEntry.resumeAvailable = saves.hasAnySaveState(console, gameEntry.identity.gameId);
            gameEntry.fileAvailable = true;

            if (const auto metaIt = preservedMeta.find(gameEntry.identity.gameId);
                metaIt != preservedMeta.end()) {
                gameEntry.customTitle = metaIt->second.customTitle;
                gameEntry.favourite = metaIt->second.favourite;
                gameEntry.lastPlayedUnix = metaIt->second.lastPlayedUnix;
                gameEntry.resumeAvailable = gameEntry.resumeAvailable || metaIt->second.resumeAvailable;
            }

            upsertGame(std::move(gameEntry));
            ++result.scannedCount;
        }
    };

    walkEntries(*topEntries, 0);
    result.succeeded = true;
    return result;
}

std::size_t LibraryIndex::verifyFilesAndFlagEvicted(kitfs::FileSystem* fs) {
    std::size_t evictedCount = 0;
    std::error_code ec;
    for (auto& entry : entries_) {
        const std::string uriStr = entry.identity.effectiveUri();
        if (auto parsed = kitfs::Uri::parse(uriStr); parsed.ok()) {
            if (parsed->isRemote()) {
                // Only verify remote files when a live KitFS session is already connected;
                // never falsely mark offline/auth-gated remote shares as evicted.
                if (fs != nullptr && fs->connectionState(*parsed) == kitfs::ConnectionState::Connected) {
                    auto existsRes = fs->exists(*parsed);
                    if (existsRes.ok()) {
                        entry.fileAvailable = existsRes.value();
                    }
                } else {
                    entry.fileAvailable = true;
                }
            } else {
                const auto localPath = parsed->toLocalPath();
                entry.fileAvailable = localPath.has_value() &&
                    std::filesystem::is_regular_file(*localPath, ec);
            }
        } else {
            entry.fileAvailable = !entry.identity.filePath.empty() &&
                std::filesystem::is_regular_file(entry.identity.filePath, ec);
        }

        if (!entry.fileAvailable) {
            ++evictedCount;
        }
    }
    return evictedCount;
}

void LibraryIndex::upsertGame(LibraryGameEntry entry) {
    for (auto& existing : entries_) {
        const bool sameCore = (existing.coreId == entry.coreId) ||
            existing.coreId.empty() || entry.coreId.empty();
        if (existing.identity.gameId == entry.identity.gameId &&
            existing.identity.console == entry.identity.console &&
            sameCore) {
            // Preserve user favourites, custom title, and play history across rescans.
            existing.identity = std::move(entry.identity);
            if (!entry.coreId.empty()) {
                existing.coreId = std::move(entry.coreId);
            }
            existing.fileAvailable = entry.fileAvailable;
            existing.resumeAvailable = existing.resumeAvailable || entry.resumeAvailable;
            return;
        }
    }
    entries_.push_back(std::move(entry));
}

bool LibraryIndex::setFavourite(const std::string& gameId, bool favourite) {
    for (auto& e : entries_) {
        if (e.identity.gameId == gameId) {
            e.favourite = favourite;
            return true;
        }
    }
    return false;
}

bool LibraryIndex::renameGame(const std::string& gameId, const std::string& newTitle) {
    for (auto& e : entries_) {
        if (e.identity.gameId == gameId) {
            e.customTitle = newTitle;
            return true;
        }
    }
    return false;
}

bool LibraryIndex::recordPlayed(const std::string& gameId, std::int64_t timestampUnix, bool hasResume) {
    for (auto& e : entries_) {
        if (e.identity.gameId == gameId) {
            e.lastPlayedUnix = timestampUnix;
            e.resumeAvailable = hasResume;
            return true;
        }
    }
    return false;
}

std::vector<LibraryGameEntry> LibraryIndex::gamesForConsole(adapters::ConsoleId console) const {
    std::vector<LibraryGameEntry> result;
    for (const auto& e : entries_) {
        if (e.identity.console == console) {
            result.push_back(e);
        }
    }
    std::sort(result.begin(), result.end(), [](const LibraryGameEntry& a, const LibraryGameEntry& b) {
        return a.title() < b.title();
    });
    return result;
}

std::vector<LibraryGameEntry> LibraryIndex::gamesForCore(
    adapters::ConsoleId console,
    const std::string& coreId,
    bool includeLegacyUnassigned
) const {
    std::vector<LibraryGameEntry> result;
    for (const auto& e : entries_) {
        if (e.identity.console != console) {
            continue;
        }
        if (e.coreId == coreId || (includeLegacyUnassigned && e.coreId.empty())) {
            result.push_back(e);
        }
    }
    std::sort(result.begin(), result.end(), [](const LibraryGameEntry& a, const LibraryGameEntry& b) {
        return a.title() < b.title();
    });
    return result;
}

std::vector<LibraryGameEntry> LibraryIndex::favouritesForConsole(adapters::ConsoleId console) const {
    std::vector<LibraryGameEntry> result;
    for (const auto& e : entries_) {
        if (e.identity.console == console && e.favourite) {
            result.push_back(e);
        }
    }
    std::sort(result.begin(), result.end(), [](const LibraryGameEntry& a, const LibraryGameEntry& b) {
        return a.title() < b.title();
    });
    return result;
}

std::vector<LibraryGameEntry> LibraryIndex::recentForConsole(adapters::ConsoleId console) const {
    std::vector<LibraryGameEntry> result;
    for (const auto& e : entries_) {
        if (e.identity.console == console && e.lastPlayedUnix > 0) {
            result.push_back(e);
        }
    }
    std::sort(result.begin(), result.end(), [](const LibraryGameEntry& a, const LibraryGameEntry& b) {
        return a.lastPlayedUnix > b.lastPlayedUnix;
    });
    return result;
}

std::vector<LibraryGameEntry> LibraryIndex::evictedGames() const {
    std::vector<LibraryGameEntry> result;
    for (const auto& e : entries_) {
        if (!e.fileAvailable) {
            result.push_back(e);
        }
    }
    return result;
}

bool LibraryIndex::saveIndex(std::string* errorOut) const {
    std::ostringstream out;
    out << "RBLIBRARY_V2\n";
    for (const auto& e : entries_) {
        out << adapters::consoleKey(e.identity.console) << '|'
            << escapeField(e.identity.gameId) << '|'
            << escapeField(e.identity.contentSha256) << '|'
            << escapeField(e.identity.displayTitle) << '|'
            << escapeField(e.customTitle) << '|'
            << escapeField(e.identity.filePath.string()) << '|'
            << static_cast<int>(e.identity.detectedRegion) << '|'
            << (e.favourite ? "1" : "0") << '|'
            << e.lastPlayedUnix << '|'
            << (e.resumeAvailable ? "1" : "0") << '|'
            << (e.fileAvailable ? "1" : "0") << '|'
            << escapeField(e.identity.effectiveUri()) << '|'
            << escapeField(e.coreId) << '\n';
    }
    return writeTextAtomic(layout_.metadataDir() / "library_index.rbidx", out.str(), errorOut);
}

bool LibraryIndex::loadIndex(std::string* errorOut) {
    const auto path = layout_.metadataDir() / "library_index.rbidx";
    if (!std::filesystem::exists(path)) {
        entries_.clear();
        return true;
    }
    std::string text;
    if (!readFileText(path, text, 8u * 1024u * 1024u, errorOut)) {
        return false;
    }

    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || (line != "RBLIBRARY_V1" && line != "RBLIBRARY_V2")) {
        if (errorOut) {
            *errorOut = "Unsupported library index version.";
        }
        return false;
    }
    const bool isV2 = (line == "RBLIBRARY_V2");

    entries_.clear();
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cols = splitBy(line, '|');
        if (cols.size() < 11) {
            continue;
        }
        const auto consoleOpt = adapters::consoleFromKey(cols[0]);
        if (!consoleOpt.has_value()) {
            continue;
        }
        LibraryGameEntry e;
        e.identity.console = *consoleOpt;
        e.identity.gameId = unescapeField(cols[1]);
        e.identity.contentSha256 = unescapeField(cols[2]);
        e.identity.displayTitle = unescapeField(cols[3]);
        e.customTitle = unescapeField(cols[4]);
        e.identity.filePath = unescapeField(cols[5]);
        try {
            e.identity.detectedRegion = static_cast<adapters::Region>(std::stoi(cols[6]));
            e.lastPlayedUnix = std::stoll(cols[8]);
        } catch (...) {
        }
        e.favourite = (cols[7] == "1");
        e.resumeAvailable = (cols[9] == "1");
        e.fileAvailable = (cols[10] == "1");
        if (isV2 && cols.size() >= 13) {
            e.identity.resourceUri = unescapeField(cols[11]);
            e.coreId = unescapeField(cols[12]);
        } else if (!e.identity.filePath.empty()) {
            e.identity.resourceUri = kitfs::Uri::fromLocalPath(e.identity.filePath).toString(false);
        }
        entries_.push_back(std::move(e));
    }
    return true;
}

} // namespace retroblast::storage
