#pragma once

#include "retroblast/adapters/Types.hpp"

#include <kitfs/Resource.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace retroblast::storage {

struct RomIdentity {
    std::string gameId;          // Stable 16-hex prefix of content SHA-256
    std::string contentSha256;   // Full 64-hex lowercase SHA-256 of ROM payload
    std::string displayTitle;
    std::filesystem::path filePath;
    std::string resourceUri;     // Canonical KitFS URI (file://, webdav://, ftp://, smb://, ...)
    adapters::ConsoleId console { adapters::ConsoleId::Nes };
    adapters::Region detectedRegion { adapters::Region::Ntsc };
    std::uint64_t sizeBytes { 0 };
    std::uint16_t mapperNumber { 0 };
    bool hasInesHeader { false };
    bool hasBatteryRam { false };

    std::string effectiveUri() const;
};

std::string sha256Hex(const std::uint8_t* data, std::size_t size);
std::string sha256Hex(const std::vector<std::uint8_t>& bytes);

RomIdentity identifyNesRomBytes(
    const std::vector<std::uint8_t>& bytes,
    const std::filesystem::path& filePath
);

bool identifyNesRomFile(
    const std::filesystem::path& filePath,
    RomIdentity& outIdentity,
    std::string* errorOut = nullptr
);

bool identifyNesRomResource(
    const kitfs::Resource& resource,
    RomIdentity& outIdentity,
    std::string* errorOut = nullptr
);

bool identifyRomResource(
    const kitfs::Resource& resource,
    adapters::ConsoleId console,
    RomIdentity& outIdentity,
    std::string* errorOut = nullptr
);

} // namespace retroblast::storage
