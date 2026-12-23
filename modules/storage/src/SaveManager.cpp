#include "retroblast/storage/SaveManager.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <algorithm>
#include <cstring>
#include <charconv>
#include <limits>
#include <iomanip>
#include <sstream>
#include <random>
#include <unordered_set>
#include <cctype>

namespace retroblast::storage {
namespace {

constexpr char kStateMagic[4] = { 'R', 'B', 'S', 'T' };
constexpr std::uint32_t kStateVersion = 2;

std::string newSaveId() {
    std::random_device random;
    unsigned char bytes[16];
    for (auto& byte : bytes) byte = static_cast<unsigned char>(random());
    bytes[6] = (bytes[6] & 15) | 64;
    bytes[8] = (bytes[8] & 63) | 128;
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (unsigned i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) result << '-';
        result << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return result.str();
}

struct ArchiveEntry { int slot; std::string id, name; };

bool validArchiveName(const std::string& name, std::string* error) {
    if (name.empty() || name.size() > 192 || std::all_of(name.begin(), name.end(), [](unsigned char ch) { return std::isspace(ch); }) ||
        std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32 || ch == 127; })) {
        if (error) *error = "Enter a name of 1-192 bytes without control characters.";
        return false;
    }
    return true;
}

bool readArchiveIndex(const std::filesystem::path& directory, std::vector<ArchiveEntry>& entries, std::string* error) {
    const auto path = directory / "archive.rbcfg";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec && error) *error = ec.message();
        return !ec;
    }
    std::string text;
    if (!readFileText(path, text, 4 * 1024 * 1024, error)) return false;
    std::istringstream input(text);
    std::string header;
    std::getline(input, header);
    std::unordered_set<int> slots;
    if (header == "RBARCHIVE_V1") {
        bool valid = true;
        while (input >> std::ws && input.peek() != std::char_traits<char>::eof()) {
            ArchiveEntry entry;
            if (!(input >> entry.slot >> std::quoted(entry.id) >> std::quoted(entry.name)) || entry.slot < 0 ||
                entry.id.empty() || !validArchiveName(entry.name, nullptr) || !slots.insert(entry.slot).second) { valid = false; break; }
            entries.push_back(std::move(entry));
        }
        if (valid && input.eof()) return true;
    }
    if (error) *error = "Save archive index is damaged; rotation is stopped to protect archived saves.";
    entries.clear();
    return false;
}

bool writeArchiveIndex(const std::filesystem::path& directory, const std::vector<ArchiveEntry>& entries, std::string* error) {
    std::ostringstream output;
    output << "RBARCHIVE_V1\n";
    for (const auto& entry : entries) output << entry.slot << ' ' << std::quoted(entry.id) << ' ' << std::quoted(entry.name) << '\n';
    const auto text = output.str();
    if (text.size() > 4 * 1024 * 1024) { if (error) *error = "Archive catalogue is full."; return false; }
    return writeTextAtomic(directory / "archive.rbcfg", text, error);
}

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
    if (!readU32(bytes, pos, version) || (version != 1 && version != kStateVersion)) {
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
    if (version >= 2 && (!readString(bytes, pos, outRecord.metadata.saveId) || !readString(bytes, pos, outRecord.metadata.coreVersion))) {
        if (errorOut) *errorOut = "Corrupted save state identity.";
        return false;
    }
    if (pos + shotBytes > bytes.size()) {
        if (errorOut) *errorOut = "Corrupted save state screenshot.";
        return false;
    }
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

bool writeStateFile(const std::filesystem::path& path, const SaveStateRecord& record, std::string* errorOut) {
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
    appendString(encoded, record.metadata.saveId.empty() ? newSaveId() : record.metadata.saveId);
    appendString(encoded, record.metadata.coreVersion);
    encoded.insert(encoded.end(), record.metadata.screenshotRgba.begin(), record.metadata.screenshotRgba.end());
    appendU32(encoded, static_cast<std::uint32_t>(record.coreState.size()));
    encoded.insert(encoded.end(), record.coreState.begin(), record.coreState.end());

    return writeFileAtomic(
        path,
        encoded.data(),
        encoded.size(),
        errorOut
    );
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

bool SaveManager::writeSaveState(adapters::ConsoleId console, const SaveStateRecord& record,
    std::string* errorOut) const {
    return writeStateFile(saveStatePath(console, record.metadata.gameId, record.metadata.slotIndex), record, errorOut);
}

std::filesystem::path SaveManager::resumeStatePath(adapters::ConsoleId console,
    const std::string& gameId, const std::string& coreId) const {
    std::ostringstream name;
    name << "resume_" << std::hex << std::setfill('0');
    for (unsigned char ch : coreId) name << std::setw(2) << static_cast<unsigned>(ch);
    return layout_.saveStatesDir(console, gameId) / (name.str() + ".rbresume");
}

bool SaveManager::writeResumeState(adapters::ConsoleId console, const SaveStateRecord& record,
    std::string* errorOut) const {
    if (record.coreState.empty()) {
        if (errorOut) *errorOut = "Resume state payload is empty.";
        return false;
    }
    return writeStateFile(resumeStatePath(console, record.metadata.gameId, record.metadata.coreId), record, errorOut);
}

std::optional<SaveStateRecord> SaveManager::readResumeState(adapters::ConsoleId console,
    const std::string& gameId, const std::string& coreId, const std::string& romSha256,
    const std::string& coreVersion, std::string* errorOut) const {
    if (errorOut) errorOut->clear();
    const auto path = resumeStatePath(console, gameId, coreId);
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) { if (errorOut) *errorOut = "Cannot inspect resume state: " + ec.message(); return std::nullopt; }
    if (!exists) return std::nullopt;
    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(path, bytes, 64u * 1024u * 1024u, errorOut)) return std::nullopt;
    SaveStateRecord record;
    if (!parseStateFile(bytes, record, true, errorOut)) return std::nullopt;
    if (record.metadata.gameId != gameId || record.metadata.coreId != coreId ||
        record.metadata.romSha256 != romSha256 || record.metadata.coreVersion != coreVersion || record.coreState.empty()) {
        if (errorOut) *errorOut = "Resume state is incompatible with this game, ROM revision or core version.";
        return std::nullopt;
    }
    return record;
}

bool SaveManager::deleteResumeState(adapters::ConsoleId console, const std::string& gameId,
    const std::string& coreId, std::string* errorOut) const {
    std::error_code ec;
    std::filesystem::remove(resumeStatePath(console, gameId, coreId), ec);
    if (ec && errorOut) *errorOut = "Cannot delete consumed resume state: " + ec.message();
    return !ec;
}

std::optional<int> SaveManager::appendSaveState(adapters::ConsoleId console,
    SaveStateRecord record, std::size_t limit, std::string* errorOut) const {
    if (limit == 0) { if (errorOut) *errorOut = "Save history limit must be at least one."; return std::nullopt; }
    const auto directory = layout_.saveStatesDir(console, record.metadata.gameId);
    int highest = -1;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) { if (errorOut) *errorOut = ec.message(); return std::nullopt; }
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(directory, archive, errorOut)) return std::nullopt;
    for (const auto& entry : archive) highest = std::max(highest, entry.slot);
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
    record.metadata.saveId = newSaveId();
    const auto previous = listSaveStateSlots(console, record.metadata.gameId);
    if (!previous.empty()) record.metadata.timestampUnix = std::max(record.metadata.timestampUnix, previous.front().timestampUnix);
    if (!writeSaveState(console, record, errorOut)) return std::nullopt;
    const auto verified = readSaveState(console, record.metadata.gameId, record.metadata.slotIndex,
        record.metadata.coreId, record.metadata.romSha256, errorOut);
    if (!verified || verified->coreState != record.coreState || verified->metadata.screenshotRgba != record.metadata.screenshotRgba) {
        if (errorOut && errorOut->empty()) *errorOut = "New save could not be verified; previous saves were retained.";
        return std::nullopt;
    }
    if (!pruneSaveStates(console, record.metadata.gameId, limit, errorOut)) return std::nullopt;
    return record.metadata.slotIndex;
}

bool SaveManager::pruneSaveStates(adapters::ConsoleId console, const std::string& gameId,
    std::size_t limit, std::string* errorOut) const {
    if (limit == 0) { if (errorOut) *errorOut = "Save history limit must be at least one."; return false; }
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(layout_.saveStatesDir(console, gameId), archive, errorOut)) return false;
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
    if (record.metadata.gameId != gameId || record.metadata.slotIndex != slotIndex) {
        if (errorOut) *errorOut = "Save state identity does not match its game or entry.";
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
    return listStates(console, gameId, false);
}

std::vector<SaveStateSlotMetadata> SaveManager::listArchivedSaveStates(adapters::ConsoleId console,
    const std::string& gameId, std::string* errorOut) const {
    return listStates(console, gameId, true, errorOut);
}

std::vector<SaveStateSlotMetadata> SaveManager::listStates(adapters::ConsoleId console,
    const std::string& gameId, bool archived, std::string* errorOut) const {
    std::vector<SaveStateSlotMetadata> slots;
    const auto dir = layout_.saveStatesDir(console, gameId);
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(dir, archive, errorOut)) return slots;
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
            const auto named = std::find_if(archive.begin(), archive.end(), [&](const auto& saved) { return saved.slot == record.metadata.slotIndex; });
            if (archived != (named != archive.end())) continue;
            if (named != archive.end()) {
                record.metadata.archiveName = named->name;
                if (record.metadata.saveId.empty()) record.metadata.saveId = named->id;
            }
            slots.push_back(std::move(record.metadata));
        }
    }
    std::sort(slots.begin(), slots.end(), [](const SaveStateSlotMetadata& a, const SaveStateSlotMetadata& b) {
        if (a.timestampUnix != b.timestampUnix) return a.timestampUnix > b.timestampUnix;
        return a.slotIndex > b.slotIndex;
    });
    if (archived) std::stable_sort(slots.begin(), slots.end(), [](const auto& a, const auto& b) {
        auto folded = [](std::string name) { for (auto& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); return name; };
        return folded(a.archiveName) < folded(b.archiveName);
    });
    return slots;
}

bool SaveManager::archiveSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex,
    const std::string& name, std::string* errorOut) const {
    if (!validArchiveName(name, errorOut)) return false;
    const auto record = readSaveState(console, gameId, slotIndex, "", "", errorOut);
    if (!record) return false;
    const auto directory = layout_.saveStatesDir(console, gameId);
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(directory, archive, errorOut)) return false;
    if (std::any_of(archive.begin(), archive.end(), [&](const auto& entry) { return entry.slot == slotIndex; })) {
        if (errorOut) *errorOut = "This save is already archived.";
        return false;
    }
    archive.push_back({slotIndex, record->metadata.saveId.empty() ? newSaveId() : record->metadata.saveId, name});
    return writeArchiveIndex(directory, archive, errorOut);
}

bool SaveManager::renameArchivedSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex,
    const std::string& name, std::string* errorOut) const {
    if (!validArchiveName(name, errorOut)) return false;
    const auto directory = layout_.saveStatesDir(console, gameId);
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(directory, archive, errorOut)) return false;
    const auto entry = std::find_if(archive.begin(), archive.end(), [&](const auto& saved) { return saved.slot == slotIndex; });
    if (entry == archive.end()) { if (errorOut) *errorOut = "Archived save no longer exists."; return false; }
    entry->name = name;
    return writeArchiveIndex(directory, archive, errorOut);
}

bool SaveManager::deleteSaveState(adapters::ConsoleId console, const std::string& gameId, int slotIndex, std::string* errorOut) const {
    const auto directory = layout_.saveStatesDir(console, gameId);
    std::vector<ArchiveEntry> archive;
    if (!readArchiveIndex(directory, archive, errorOut)) return false;
    std::error_code ec;
    std::filesystem::remove(saveStatePath(console, gameId, slotIndex), ec);
    if (ec) { if (errorOut) *errorOut = ec.message(); return false; }
    const auto count = archive.size();
    std::erase_if(archive, [&](const auto& entry) { return entry.slot == slotIndex; });
    return count == archive.size() || writeArchiveIndex(directory, archive, errorOut);
}

bool SaveManager::hasAnySaveState(adapters::ConsoleId console, const std::string& gameId) const {
    return !listSaveStateSlots(console, gameId).empty() || !listArchivedSaveStates(console, gameId).empty();
}

} // namespace retroblast::storage
