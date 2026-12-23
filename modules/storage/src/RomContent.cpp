#include "retroblast/adapters/ConsoleGroups.hpp"
#include "retroblast/storage/RomContent.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>

namespace retroblast::storage {
namespace {
constexpr std::size_t kMaxRomBytes = 128u * 1024u * 1024u;
constexpr std::size_t kMaxZipBytes = 256u * 1024u * 1024u;
kitfs::Error invalid(std::string text) { return kitfs::Error::make(kitfs::ErrorCode::InvalidArgument, std::move(text)); }
std::string extension(std::string_view name) {
    auto ext = std::filesystem::path(name).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext;
}
bool supportsMember(adapters::ConsoleId console, const std::string& path) {
    const auto ext = extension(path);
    switch (console) {
    case adapters::ConsoleId::Nes: return ext == ".nes" || ext == ".unf" || ext == ".unif";
    case adapters::ConsoleId::Snes: return ext == ".sfc" || ext == ".smc" || ext == ".fig" || ext == ".swc";
    case adapters::ConsoleId::Genesis: return ext == ".md" || ext == ".gen" || ext == ".smd" || ext == ".bin";
    case adapters::ConsoleId::N64: return ext == ".n64" || ext == ".z64" || ext == ".v64";
    case adapters::ConsoleId::PlayStation: return ext == ".cue" || ext == ".chd" || ext == ".pbp" || ext == ".iso";
    case adapters::ConsoleId::GameBoy:
    case adapters::ConsoleId::GameBoyColor:
    case adapters::ConsoleId::Gba: return adapters::gameBoyConsoleForFilename(path).has_value();
    }
    return false;
}
std::uint16_t u16(const std::vector<std::uint8_t>& b, std::size_t p) { return static_cast<std::uint16_t>(b[p] | (b[p + 1] << 8)); }
std::uint32_t u32(const std::vector<std::uint8_t>& b, std::size_t p) { return static_cast<std::uint32_t>(u16(b, p)) | (static_cast<std::uint32_t>(u16(b, p + 2)) << 16); }
struct ZipMember { std::string name; std::uint32_t compressed, size, crc, offset; std::uint16_t method, flags; };
kitfs::Result<std::vector<ZipMember>> zipMembers(const std::vector<std::uint8_t>& bytes, adapters::ConsoleId console) {
    if (bytes.size() < 22) return invalid("Invalid ZIP archive.");
    const auto earliest = bytes.size() > 65557 ? bytes.size() - 65557 : 0;
    std::size_t end = bytes.size() - 22;
    for (;;) {
        if (u32(bytes, end) == 0x06054b50 && end + 22 + u16(bytes, end + 20) == bytes.size()) break;
        if (end == earliest) return invalid("ZIP directory is missing or damaged.");
        --end;
    }
    const auto count = u16(bytes, end + 10);
    const auto length = u32(bytes, end + 12), offset = u32(bytes, end + 16);
    if (u16(bytes, end + 4) || u16(bytes, end + 6) || u16(bytes, end + 8) != count || count > 4096 ||
        offset > end || length > end - offset) return invalid("Unsupported or damaged ZIP directory.");
    std::vector<ZipMember> result;
    std::size_t p = offset;
    const std::size_t stop = static_cast<std::size_t>(offset) + length;
    for (unsigned i = 0; i < count; ++i) {
        if (p > stop || stop - p < 46 || u32(bytes, p) != 0x02014b50) return invalid("Invalid ZIP entry.");
        const auto n = u16(bytes, p + 28), extra = u16(bytes, p + 30), comment = u16(bytes, p + 32);
        const std::size_t next = p + 46 + n + extra + comment;
        if (next > stop) return invalid("Truncated ZIP entry.");
        std::string name(reinterpret_cast<const char*>(bytes.data() + p + 46), n);
        std::replace(name.begin(), name.end(), '\\', '/');
        bool safe = !name.empty() && name.front() != '/' && name.find(':') == std::string::npos && name.find('\0') == std::string::npos;
        for (const auto& part : std::filesystem::path(name)) if (part == "..") safe = false;
        if (safe && name.back() != '/' && !name.starts_with("__MACOSX/") &&
            !std::filesystem::path(name).filename().string().starts_with(".") && supportsMember(console, name)) {
            ZipMember member {name, u32(bytes, p + 20), u32(bytes, p + 24), u32(bytes, p + 16), u32(bytes, p + 42), u16(bytes, p + 10), u16(bytes, p + 8)};
            if (member.flags & 1) return invalid("Encrypted ROM ZIPs are not supported.");
            if (member.method != 0 && member.method != 8) return invalid("ZIP ROM uses an unsupported compression method.");
            if (!member.size || member.size > kMaxRomBytes) return invalid("ROM in ZIP exceeds the size limit or is empty.");
            if (std::any_of(result.begin(), result.end(), [&](const auto& old) { return old.name == name; })) return invalid("ZIP contains duplicate ROM filenames.");
            result.push_back(std::move(member));
        }
        p = next;
    }
    if (result.empty()) return invalid("ZIP contains no ROMs for this console.");
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return result;
}
kitfs::Result<std::vector<std::uint8_t>> decompress(const RomArchive& archive, const ZipMember& member) {
    const auto& b = archive.bytes;
    const std::size_t p = member.offset;
    if (p > b.size() || b.size() - p < 30 || u32(b, p) != 0x04034b50 || u16(b, p + 8) != member.method || (u16(b, p + 6) & 1)) return invalid("Invalid ZIP local file header.");
    const std::size_t data = p + 30 + u16(b, p + 26) + u16(b, p + 28);
    if (data > b.size() || member.compressed > b.size() - data) return invalid("Truncated ZIP ROM data.");
    std::vector<std::uint8_t> output(member.size);
    if (member.method == 0) {
        if (member.compressed != member.size) return invalid("Invalid stored ZIP ROM size.");
        std::copy_n(b.begin() + static_cast<std::ptrdiff_t>(data), member.size, output.begin());
    } else {
        z_stream stream {};
        stream.next_in = const_cast<Bytef*>(b.data() + data);
        stream.avail_in = member.compressed;
        stream.next_out = output.data();
        stream.avail_out = member.size;
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return invalid("Cannot initialize ZIP decompression.");
        const int status = inflate(&stream, Z_FINISH);
        const bool complete = status == Z_STREAM_END && stream.total_out == member.size && stream.total_in == member.compressed;
        inflateEnd(&stream);
        if (!complete) return invalid("ZIP ROM data is damaged.");
    }
    if (crc32(0, output.data(), static_cast<uInt>(output.size())) != member.crc) return invalid("ZIP ROM checksum mismatch.");
    return output;
}
}
RomExtractionDirectory::~RomExtractionDirectory() {
    if (path.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}
bool isZipRom(std::string_view filename) { return extension(filename) == ".zip"; }
kitfs::Result<std::shared_ptr<RomArchive>> openRomArchive(const kitfs::Resource& resource, adapters::ConsoleId console) {
    auto data = resource.readAll(kMaxZipBytes);
    if (!data) return data.error();
    auto archive = std::make_shared<RomArchive>();
    archive->bytes = std::move(*data);
    auto entries = zipMembers(archive->bytes, console);
    if (!entries) return entries.error();
    for (const auto& entry : *entries) archive->members.push_back(entry.name);
    return archive;
}
kitfs::Result<PreparedRom> prepareRomResource(const kitfs::Resource& resource, adapters::ConsoleId console,
    std::string_view member, bool requireFile, const std::shared_ptr<RomArchive>& cached, bool normalizeGenesisSmd) {
    PreparedRom result;
    result.playablePath = resource.uri().toLocalPath().value_or(std::filesystem::path(resource.displayName()));
    if (isZipRom(resource.name())) {
        auto opened = cached ? kitfs::Result<std::shared_ptr<RomArchive>>(cached) : openRomArchive(resource, console);
        if (!opened) return opened.error();
        const auto entries = zipMembers((*opened)->bytes, console);
        if (!entries) return entries.error();
        if (member.empty() && entries->size() != 1) return invalid("Choose a game from the ZIP archive.");
        const auto chosen = member.empty() ? entries->begin() : std::find_if(entries->begin(), entries->end(), [&](const auto& entry) { return entry.name == member; });
        if (chosen == entries->end()) return invalid("Selected ROM is no longer in the ZIP archive.");
        result.archiveMember = chosen->name;
        result.playablePath = std::filesystem::path(chosen->name).filename();
        auto bytes = decompress(**opened, *chosen);
        if (!bytes) return bytes.error();
        result.bytes = std::move(*bytes);
    } else {
        if (!member.empty()) return invalid("Archive member specified for a plain ROM.");
        if (requireFile && !(normalizeGenesisSmd && console == adapters::ConsoleId::Genesis &&
            extension(resource.name()) == ".smd")) {
            auto file = resource.materializeToLocalFile();
            if (!file) return file.error();
            result.playablePath = file->path();
            result.source = std::move(*file);
            return result;
        }
        auto bytes = resource.readAll(kMaxRomBytes);
        if (!bytes) return bytes.error();
        result.bytes = std::move(*bytes);
    }
    if (normalizeGenesisSmd && console == adapters::ConsoleId::Genesis &&
        extension(result.playablePath.string()) == ".smd") {
        const auto hasHeader = [](const auto& data) {
            return data.size() >= 0x104 && std::memcmp(data.data() + 0x100, "SEGA", 4) == 0;
        };
        if (!hasHeader(result.bytes)) {
            if (result.bytes.size() <= 16384 || result.bytes.size() % 16384 != 512)
                return invalid("Invalid interleaved SMD cartridge.");
            std::vector<std::uint8_t> decoded(result.bytes.size() - 512);
            for (std::size_t block = 0; block < decoded.size(); block += 16384)
                for (std::size_t i = 0; i < 8192; ++i) {
                    decoded[block + i * 2] = result.bytes[512 + block + 8192 + i];
                    decoded[block + i * 2 + 1] = result.bytes[512 + block + i];
                }
            if (!hasHeader(decoded)) return invalid("SMD cartridge has no valid Genesis header.");
            result.bytes = std::move(decoded);
        }
        result.playablePath.replace_extension(".md");
    }
    if (requireFile) {
        static std::atomic<std::uint64_t> counter {0};
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        if (ec) return kitfs::Error::make(kitfs::ErrorCode::IoError, ec.message());
        auto owned = std::make_shared<RomExtractionDirectory>();
        for (int attempt = 0; attempt < 10 && owned->path.empty(); ++attempt) {
            const auto directory = base / ("retroblast-rom-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(++counter));
            if (std::filesystem::create_directory(directory, ec)) owned->path = directory;
            else if (ec) return kitfs::Error::make(kitfs::ErrorCode::IoError, ec.message());
        }
        if (owned->path.empty()) return invalid("Cannot create a temporary ROM file.");
        result.playablePath = owned->path / result.playablePath.filename();
        std::string error;
        if (!writeFileAtomic(result.playablePath, result.bytes.data(), result.bytes.size(), &error)) return kitfs::Error::make(kitfs::ErrorCode::IoError, error);
        result.extraction = std::move(owned);
    }
    return result;
}
} // namespace retroblast::storage
