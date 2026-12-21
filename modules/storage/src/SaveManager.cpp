#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <algorithm>
#include <cstring>
#include <charconv>
#include <limits>

namespace retroblast::storage {
namespace {

constexpr char kStateMagic[4] = { 'R', 'B', 'S', 'T' };
constexpr std::uint32_t kStateVersion = 1;

void appendU32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void appendI64(std::vector<std::uint8_t>& buf, std::int64_t v) {
    const auto u = static_cast<std::uint64_t>(v);
    for (int i = 0; i < 8; ++i) {
        buf.push_back(static_cast<std::uint8_t>((u >> (i * 8)) & 0xFFu));
    }
}

void appendString(std::vector<std::uint8_t>& buf, const std::string& s) {
    appendU32(buf, static_cast<std::uint32_t>(s.size()));
    buf.insert(buf.end(), s.begin(), s.end());
}

bool readU32(const std::vector<std::uint8_t>& buf, std::size_t& pos, std::uint32_t& out) {
    if (pos + 4 > buf.size()) {
        return false;
    }
    out = static_cast<std::uint32_t>(buf[pos]) |
        (static_cast<std::uint32_t>(buf[pos + 1]) << 8) |
        (static_cast<std::uint32_t>(buf[pos + 2]) << 16) |
        (static_cast<std::uint32_t>(buf[pos + 3]) << 24);
    pos += 4;
    return true;
}

bool readI64(const std::vector<std::uint8_t>& buf, std::size_t& pos, std::int64_t& out) {
    if (pos + 8 > buf.size()) {
        return false;
    }
    std::uint64_t u = 0;
    for (int i = 0; i < 8; ++i) {
        u |= (static_cast<std::uint64_t>(buf[pos + static_cast<std::size_t>(i)]) << (i * 8));
    }
    pos += 8;
    out = static_cast<std::int64_t>(u);
    return true;
}

bool readString(const std::vector<std::uint8_t>& buf, std::size_t& pos, std::string& out) {
    std::uint32_t len = 0;
    if (!readU32(buf, pos, len) || pos + len > buf.size()) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(buf.data() + pos), len);
    pos += len;
    return true;
}

bool parseStateFile(
    const std::vector<std::uint8_t>& bytes,
    SaveStateRecord& outRecord,
    bool loadCorePayload,
    std::string* errorOut
) {
    if (bytes.size() < 8 || std::memcmp(bytes.data(), kStateMagic, 4) != 0) {
        if (errorOut) {
            *errorOut = "Invalid save state file header.";
        }
        return false;
    }
    std::size_t pos = 4;
    std::uint32_t version = 0;
    if (!readU32(bytes, pos, version) || version != kStateVersion) {
        if (errorOut) {
            *errorOut = "Unsupported save state format version.";
        }
        return false;
    }

    std::uint32_t slotU32 = 0;
    std::uint32_t shotBytes = 0;
    std::uint32_t stateBytes = 0;
    if (!readU32(bytes, pos, slotU32) ||
        !readString(bytes, pos, outRecord.metadata.coreId) ||
        !readString(bytes, pos, outRecord.metadata.gameId) ||
        !readString(bytes, pos, outRecord.metadata.romSha256) ||
        !readI64(bytes, pos, outRecord.metadata.timestampUnix) ||
        !readU32(bytes, pos, outRecord.metadata.screenshotWidth) ||
        !readU32(bytes, pos, outRecord.metadata.screenshotHeight) ||
        !readU32(bytes, pos, shotBytes) ||
        pos + shotBytes > bytes.size()) {
        if (errorOut) {
            *errorOut = "Corrupted save state metadata.";
        }
        return false;
    }

    outRecord.metadata.slotIndex = static_cast<int>(slotU32);
    outRecord.metadata.screenshotRgba.assign(
        bytes.begin() + static_cast<std::ptrdiff_t>(pos),
        bytes.begin() + static_cast<std::ptrdiff_t>(pos + shotBytes)
    );
    pos += shotBytes;

    if (!readU32(bytes, pos, stateBytes) || pos + stateBytes > bytes.size()) {
        if (errorOut) {
            *errorOut = "Corrupted save state payload.";
        }
        return false;
    }

    if (loadCorePayload) {
        outRecord.coreState.assign(
            bytes.begin() + static_cast<std::ptrdiff_t>(pos),
            bytes.begin() + static_cast<std::ptrdiff_t>(pos + stateBytes)
        );
    }
    return true;
}

} // namespace

SaveManager::SaveManager(StorageLayout layout) : layout_(std::move(layout)) {
}

std::filesystem::path SaveManager::batterySavePath(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    return layout_.batterySavesDir(console) / (gameId + ".srm");
}

std::filesystem::path SaveManager::saveStatePath(
    adapters::ConsoleId console,
    const std::string& gameId,
    int slotIndex
) const {
    return layout_.saveStatesDir(console, gameId) / ("slot_" + std::to_string(slotIndex) + ".rbstate");
}

bool SaveManager::writeBatterySave(
    adapters::ConsoleId console,
    const std::string& gameId,
    const std::vector<std::uint8_t>& ram,
    std::string* errorOut
) const {
    if (ram.empty()) {
        return true;
    }
    return writeFileAtomic(batterySavePath(console, gameId), ram.data(), ram.size(), errorOut);
}

std::vector<std::uint8_t> SaveManager::readBatterySave(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    const auto path = batterySavePath(console, gameId);
    if (!std::filesystem::exists(path)) {
        return {};
    }
    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(path, bytes, 4u * 1024u * 1024u)) {
        return {};
    }
    return bytes;
}

bool SaveManager::exportBatteryBackup(
    adapters::ConsoleId console,
    const std::string& gameId,
    const std::filesystem::path& destinationPath,
    std::string* errorOut
) const {
    const auto ram = readBatterySave(console, gameId);
    if (ram.empty()) {
        if (errorOut) {
            *errorOut = "No battery save exists for game '" + gameId + "'.";
        }
        return false;
    }
    return writeFileAtomic(destinationPath, ram.data(), ram.size(), errorOut);
}

bool SaveManager::restoreBatteryBackup(
    adapters::ConsoleId console,
    const std::string& gameId,
    const std::filesystem::path& sourcePath,
    std::string* errorOut
) const {
    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(sourcePath, bytes, 4u * 1024u * 1024u, errorOut)) {
        return false;
    }
    return writeBatterySave(console, gameId, bytes, errorOut);
}

bool SaveManager::writeSaveState(
    adapters::ConsoleId console,
    const SaveStateRecord& record,
    std::string* errorOut
) const {
    if (record.metadata.gameId.empty() || record.metadata.coreId.empty()) {
        if (errorOut) {
            *errorOut = "Save state metadata requires non-empty gameId and coreId.";
        }
        return false;
    }

    std::vector<std::uint8_t> encoded;
    encoded.reserve(128 + record.metadata.screenshotRgba.size() + record.coreState.size());
    encoded.insert(encoded.end(), kStateMagic, kStateMagic + 4);
    appendU32(encoded, kStateVersion);
    appendU32(encoded, static_cast<std::uint32_t>(record.metadata.slotIndex));
    appendString(encoded, record.metadata.coreId);
    appendString(encoded, record.metadata.gameId);
    appendString(encoded, record.metadata.romSha256);
    appendI64(encoded, record.metadata.timestampUnix);
    appendU32(encoded, record.metadata.screenshotWidth);
    appendU32(encoded, record.metadata.screenshotHeight);
    appendU32(encoded, static_cast<std::uint32_t>(record.metadata.screenshotRgba.size()));
    encoded.insert(encoded.end(), record.metadata.screenshotRgba.begin(), record.metadata.screenshotRgba.end());
    appendU32(encoded, static_cast<std::uint32_t>(record.coreState.size()));
    encoded.insert(encoded.end(), record.coreState.begin(), record.coreState.end());

    return writeFileAtomic(
        saveStatePath(console, record.metadata.gameId, record.metadata.slotIndex),
        encoded.data(),
        encoded.size(),
        errorOut
    );
}

std::optional<int> SaveManager::appendSaveState(adapters::ConsoleId console,
    SaveStateRecord record, std::size_t limit, std::string* errorOut) const {
    if (limit == 0) { if (errorOut) *errorOut = "Save history limit must be at least one."; return std::nullopt; }
    const auto directory = layout_.saveStatesDir(console, record.metadata.gameId);
    int highest = -1;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) { if (errorOut) *errorOut = ec.message(); return std::nullopt; }
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (!name.starts_with("slot_") || !name.ends_with(".rbstate")) continue;
        const auto digits = std::string_view(name).substr(5, name.size() - 13);
        int id = -1;
        const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), id);
        if (parsed.ec == std::errc {} && parsed.ptr == digits.data() + digits.size()) highest = std::max(highest, id);
    }
    if (ec || highest == std::numeric_limits<int>::max()) {
        if (errorOut) *errorOut = ec ? ec.message() : "Save entry identifiers are exhausted.";
        return std::nullopt;
    }
    record.metadata.slotIndex = highest + 1;
    const auto previous = listSaveStateSlots(console, record.metadata.gameId);
    if (!previous.empty()) record.metadata.timestampUnix = std::max(record.metadata.timestampUnix, previous.front().timestampUnix);
    if (!writeSaveState(console, record, errorOut)) return std::nullopt;
    if (!pruneSaveStates(console, record.metadata.gameId, limit, errorOut)) return std::nullopt;
    return record.metadata.slotIndex;
}

bool SaveManager::pruneSaveStates(adapters::ConsoleId console, const std::string& gameId,
    std::size_t limit, std::string* errorOut) const {
    if (limit == 0) { if (errorOut) *errorOut = "Save history limit must be at least one."; return false; }
    const auto entries = listSaveStateSlots(console, gameId);
    for (std::size_t i = limit; i < entries.size(); ++i) {
        std::error_code ec;
        std::filesystem::remove(saveStatePath(console, gameId, entries[i].slotIndex), ec);
        if (ec) { if (errorOut) *errorOut = "Save written, but removing an old save failed: " + ec.message(); return false; }
    }
    return true;
}

bool SaveManager::pruneConsoleSaveStates(adapters::ConsoleId console, std::size_t limit, std::string* errorOut) const {
    const auto root = layout_.saveStatesDir(console, "");
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) return !ec;
    for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) && !pruneSaveStates(console, it->path().filename().string(), limit, errorOut)) return false;
    }
    if (ec && errorOut) *errorOut = ec.message();
    return !ec;
}

std::optional<SaveStateRecord> SaveManager::readSaveState(
    adapters::ConsoleId console,
    const std::string& gameId,
    int slotIndex,
    const std::string& expectedCoreId,
    const std::string& expectedRomSha256,
    std::string* errorOut
) const {
    const auto path = saveStatePath(console, gameId, slotIndex);
    if (!std::filesystem::exists(path)) {
        if (errorOut) {
            *errorOut = "Save state slot " + std::to_string(slotIndex) + " is empty.";
        }
        return std::nullopt;
    }

    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(path, bytes, 64u * 1024u * 1024u, errorOut)) {
        return std::nullopt;
    }

    SaveStateRecord record;
    if (!parseStateFile(bytes, record, true, errorOut)) {
        return std::nullopt;
    }

    if (!expectedCoreId.empty() && record.metadata.coreId != expectedCoreId) {
        if (errorOut) {
            *errorOut = "Save state was created by core '" + record.metadata.coreId +
                "', which is incompatible with active core '" + expectedCoreId + "'.";
        }
        return std::nullopt;
    }

    if (!expectedRomSha256.empty() && record.metadata.romSha256 != expectedRomSha256) {
        if (errorOut) {
            *errorOut = "Save state ROM hash mismatch; cannot load into a different ROM revision.";
        }
        return std::nullopt;
    }

    return record;
}

std::vector<SaveStateSlotMetadata> SaveManager::listSaveStateSlots(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    std::vector<SaveStateSlotMetadata> slots;
    const auto dir = layout_.saveStatesDir(console, gameId);
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return slots;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".rbstate") {
            continue;
        }
        std::vector<std::uint8_t> bytes;
        if (!readFileBytes(entry.path(), bytes, 64u * 1024u * 1024u)) {
            continue;
        }
        SaveStateRecord record;
        if (parseStateFile(bytes, record, false, nullptr) && record.metadata.gameId == gameId &&
            record.metadata.slotIndex >= 0 && entry.path() == saveStatePath(console, gameId, record.metadata.slotIndex)) {
            slots.push_back(std::move(record.metadata));
        }
    }
    std::sort(slots.begin(), slots.end(), [](const SaveStateSlotMetadata& a, const SaveStateSlotMetadata& b) {
        if (a.timestampUnix != b.timestampUnix) return a.timestampUnix > b.timestampUnix;
        return a.slotIndex > b.slotIndex;
    });
    return slots;
}

bool SaveManager::hasAnySaveState(adapters::ConsoleId console, const std::string& gameId) const {
    return !listSaveStateSlots(console, gameId).empty();
}

} // namespace retroblast::storage
