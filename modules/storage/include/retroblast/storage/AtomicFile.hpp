#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace retroblast::storage {

bool writeFileAtomic(
    const std::filesystem::path& targetPath,
    const std::uint8_t* data,
    std::size_t size,
    std::string* errorOut = nullptr
);

bool writeTextAtomic(
    const std::filesystem::path& targetPath,
    std::string_view text,
    std::string* errorOut = nullptr
);

bool readFileBytes(
    const std::filesystem::path& path,
    std::vector<std::uint8_t>& outBytes,
    std::size_t maxBytes = 64u * 1024u * 1024u,
    std::string* errorOut = nullptr
);

bool readFileText(
    const std::filesystem::path& path,
    std::string& outText,
    std::size_t maxBytes = 8u * 1024u * 1024u,
    std::string* errorOut = nullptr
);

} // namespace retroblast::storage
