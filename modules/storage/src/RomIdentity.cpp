#include "retroblast/storage/RomIdentity.hpp"
#include "retroblast/storage/RomContent.hpp"
#include <kitfs/FileSystem.hpp>
#include "retroblast/storage/AtomicFile.hpp"

#include <kitfs/Uri.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>

namespace retroblast::storage {
namespace {

constexpr std::array<std::uint32_t, 64> kSha256K {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

inline std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (32u - n));
}

void sha256Transform(std::array<std::uint32_t, 8>& state, const std::uint8_t block[64]) {
    std::uint32_t w[64] {};
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4 + 0]) << 24) |
            (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
            (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
            static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    std::uint32_t a = state[0];
    std::uint32_t b = state[1];
    std::uint32_t c = state[2];
    std::uint32_t d = state[3];
    std::uint32_t e = state[4];
    std::uint32_t f = state[5];
    std::uint32_t g = state[6];
    std::uint32_t h = state[7];

    for (int i = 0; i < 64; ++i) {
        const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t temp1 = h + S1 + ch + kSha256K[static_cast<std::size_t>(i)] + w[i];
        const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

adapters::Region inferRegionFromFilename(const std::string& filename) {
    std::string lower = filename;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (lower.find("(europe)") != std::string::npos ||
        lower.find("(pal)") != std::string::npos ||
        lower.find("(uk)") != std::string::npos ||
        lower.find("(germany)") != std::string::npos ||
        lower.find("(france)") != std::string::npos) {
        return adapters::Region::Pal;
    }
    return adapters::Region::Ntsc;
}

} // namespace

std::string sha256Hex(const std::uint8_t* data, std::size_t size) {
    std::array<std::uint32_t, 8> state {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    std::size_t offset = 0;
    while (offset + 64 <= size) {
        sha256Transform(state, data + offset);
        offset += 64;
    }

    std::uint8_t tail[128] {};
    const std::size_t rem = size - offset;
    if (rem > 0 && data != nullptr) {
        std::memcpy(tail, data + offset, rem);
    }
    tail[rem] = 0x80u;
    const std::size_t totalTailBlocks = (rem < 56) ? 1 : 2;
    const std::uint64_t bitLen = static_cast<std::uint64_t>(size) * 8u;
    const std::size_t lenOffset = totalTailBlocks * 64 - 8;
    for (int i = 0; i < 8; ++i) {
        tail[lenOffset + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((bitLen >> (56 - i * 8)) & 0xFFu);
    }

    for (std::size_t b = 0; b < totalTailBlocks; ++b) {
        sha256Transform(state, tail + b * 64);
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (std::uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            out.push_back(kHex[(word >> shift) & 0xFu]);
        }
    }
    return out;
}

std::string sha256Hex(const std::vector<std::uint8_t>& bytes) {
    return sha256Hex(bytes.data(), bytes.size());
}

std::string RomIdentity::effectiveUri() const {
    if (!resourceUri.empty()) {
        return resourceUri;
    }
    if (!filePath.empty()) {
        return kitfs::Uri::fromLocalPath(filePath).toString(false);
    }
    return {};
}

RomIdentity identifyNesRomBytes(
    const std::vector<std::uint8_t>& bytes,
    const std::filesystem::path& filePath
) {
    RomIdentity id;
    id.console = adapters::ConsoleId::Nes;
    id.filePath = filePath;
    if (!filePath.empty()) {
        id.resourceUri = kitfs::Uri::fromLocalPath(filePath).toString(false);
    }
    id.sizeBytes = bytes.size();
    id.displayTitle = filePath.stem().string();
    if (id.displayTitle.empty()) {
        id.displayTitle = "Untitled NES Game";
    }

    // Check for standard 16-byte iNES / NES 2.0 magic "NES\x1A".
    std::size_t payloadOffset = 0;
    if (bytes.size() >= 16 &&
        bytes[0] == 'N' && bytes[1] == 'E' && bytes[2] == 'S' && bytes[3] == 0x1Au) {
        id.hasInesHeader = true;
        payloadOffset = 16;

        const std::uint8_t flags6 = bytes[6];
        const std::uint8_t flags7 = bytes[7];
        const std::uint8_t flags9 = bytes[9];
        const bool nes2 = ((flags7 & 0x0Cu) == 0x08u);

        id.hasBatteryRam = (flags6 & 0x02u) != 0;
        id.mapperNumber = static_cast<std::uint16_t>((flags6 >> 4) | (flags7 & 0xF0u));
        if (nes2) {
            id.mapperNumber |= static_cast<std::uint16_t>((bytes[8] & 0x0Fu) << 8);
            const std::uint8_t timing = static_cast<std::uint8_t>(bytes[12] & 0x03u);
            id.detectedRegion = (timing == 1u) ? adapters::Region::Pal : adapters::Region::Ntsc;
        } else if ((flags9 & 0x01u) != 0) {
            id.detectedRegion = adapters::Region::Pal;
        } else {
            id.detectedRegion = inferRegionFromFilename(filePath.filename().string());
        }
    } else {
        id.detectedRegion = inferRegionFromFilename(filePath.filename().string());
    }

    // Hash ROM content (excluding mutable iNES header when present so re-headered dumps match).
    const std::uint8_t* hashPtr = bytes.empty() ? nullptr : (bytes.data() + payloadOffset);
    const std::size_t hashLen = bytes.size() > payloadOffset ? (bytes.size() - payloadOffset) : 0;
    id.contentSha256 = sha256Hex(hashPtr, hashLen);
    id.gameId = id.contentSha256.substr(0, 16);
    return id;
}

bool identifyNesRomFile(
    const std::filesystem::path& filePath,
    RomIdentity& outIdentity,
    std::string* errorOut
) {
    if (isZipRom(filePath.string())) {
        kitfs::FileSystem fs;
        return identifyRomResource(fs.resource(kitfs::Uri::fromLocalPath(filePath)), adapters::ConsoleId::Nes, outIdentity, errorOut);
    }
    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(filePath, bytes, 32u * 1024u * 1024u, errorOut)) {
        return false;
    }
    outIdentity = identifyNesRomBytes(bytes, filePath);
    return true;
}

bool identifyNesRomResource(
    const kitfs::Resource& resource,
    RomIdentity& outIdentity,
    std::string* errorOut
) {
    return identifyRomResource(resource, adapters::ConsoleId::Nes, outIdentity, errorOut);
}

bool identifyRomResource(
    const kitfs::Resource& resource,
    adapters::ConsoleId console,
    RomIdentity& outIdentity,
    std::string* errorOut,
    std::string_view archiveMember
) {
    if (!resource.valid()) {
        if (errorOut) {
            *errorOut = "Invalid KitFS resource.";
        }
        return false;
    }

    auto prepared = prepareRomResource(resource, console, archiveMember);
    if (!prepared) {
        if (errorOut) *errorOut = prepared.error().message;
        return false;
    }
    outIdentity = identifyPreparedRom(*prepared, resource, console);
    return true;
}

RomIdentity describeRomResource(const kitfs::Resource& resource, adapters::ConsoleId console,
    std::uint64_t sizeBytes, std::string_view archiveMember) {
    RomIdentity identity;
    identity.console = console;
    identity.resourceUri = resource.uriString();
    identity.filePath = resource.uri().toLocalPath().value_or(std::filesystem::path {});
    identity.archiveMember = archiveMember;
    const std::filesystem::path name = archiveMember.empty() ? resource.displayName() : std::string(archiveMember);
    identity.displayTitle = name.stem().string();
    identity.detectedRegion = inferRegionFromFilename(name.filename().string());
    identity.sizeBytes = sizeBytes;
    identity.gameId = "source_" + sha256Hex(std::vector<std::uint8_t>(identity.resourceUri.begin(), identity.resourceUri.end())).substr(0, 16);
    if (!archiveMember.empty()) {
        const auto key = identity.resourceUri + "\n" + std::string(archiveMember);
        identity.gameId = "source_" + sha256Hex(std::vector<std::uint8_t>(key.begin(), key.end())).substr(0, 16);
    }
    return identity;
}

RomIdentity identifyPreparedRom(const PreparedRom& prepared, const kitfs::Resource& resource, adapters::ConsoleId console) {
    RomIdentity identity;
    const auto& bytes = prepared.bytes;
    const auto localPathOpt = resource.uri().toLocalPath();
    const std::string decodedName = resource.displayName();
    const std::filesystem::path nameHint = prepared.archiveMember.empty()
        ? (localPathOpt ? *localPathOpt : std::filesystem::path(decodedName))
        : std::filesystem::path(prepared.archiveMember);

    if (bytes.empty()) {
        auto metadata = resource.stat();
        identity = describeRomResource(resource, console, metadata ? metadata->size : 0, prepared.archiveMember);
    } else if (console == adapters::ConsoleId::Nes) {
        identity = identifyNesRomBytes(bytes, nameHint);
    } else {
        identity = RomIdentity {};
        identity.console = console;
        identity.displayTitle = nameHint.stem().string();
        if (identity.displayTitle.empty()) {
            identity.displayTitle = decodedName.empty() ? "Untitled Game" : decodedName;
        }
        identity.sizeBytes = bytes.size();
        identity.detectedRegion = inferRegionFromFilename(nameHint.filename().string());
        identity.contentSha256 = sha256Hex(bytes);
        identity.gameId = identity.contentSha256.substr(0, 16);
    }

    identity.archiveMember = prepared.archiveMember;
    identity.resourceUri = resource.uriString();
    identity.filePath = localPathOpt.value_or(std::filesystem::path {});
    return identity;
}

} // namespace retroblast::storage
