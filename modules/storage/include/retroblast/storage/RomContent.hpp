#pragma once
#include "retroblast/adapters/Types.hpp"
#include <kitfs/Resource.hpp>
#include <memory>

namespace retroblast::storage {
struct RomExtractionDirectory {
    std::filesystem::path path;
    ~RomExtractionDirectory();
};
struct RomArchive {
    std::vector<std::uint8_t> bytes;
    std::vector<std::string> members;
};
struct PreparedRom {
    std::vector<std::uint8_t> bytes;
    std::string archiveMember;
    std::filesystem::path playablePath;
    std::string streamPath; // Preserve URI syntax independently of filesystem path normalization.
    std::string corePath() const { return streamPath.empty() ? playablePath.string() : streamPath; }
    std::optional<kitfs::MaterializedFile> source;
    std::shared_ptr<RomExtractionDirectory> extraction;
    const std::filesystem::path& path() const noexcept { return playablePath; }
};
bool isZipRom(std::string_view filename);
kitfs::Result<std::shared_ptr<RomArchive>> openRomArchive(const kitfs::Resource& resource, adapters::ConsoleId console);
kitfs::Result<PreparedRom> prepareRomResource(const kitfs::Resource& resource, adapters::ConsoleId console,
    std::string_view member = {}, bool requireFile = false, const std::shared_ptr<RomArchive>& archive = {},
    bool normalizeGenesisSmd = false);
} // namespace retroblast::storage
