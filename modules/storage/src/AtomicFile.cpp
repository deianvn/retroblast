#include "retroblast/storage/AtomicFile.hpp"

#include <atomic>
#include <fstream>

namespace retroblast::storage {
namespace {

std::atomic<std::uint64_t> gTempCounter { 1 };

} // namespace

bool writeFileAtomic(
    const std::filesystem::path& targetPath,
    const std::uint8_t* data,
    std::size_t size,
    std::string* errorOut
) {
    std::error_code ec;
    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
        if (ec) {
            if (errorOut) {
                *errorOut = "Failed to create parent directory: " + ec.message();
            }
            return false;
        }
    }

    const std::uint64_t seq = gTempCounter.fetch_add(1);
    std::filesystem::path tempPath = targetPath;
    tempPath += ".tmp." + std::to_string(seq);

    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (errorOut) {
                *errorOut = "Failed to open temporary file for writing: " + tempPath.string();
            }
            return false;
        }
        if (size > 0 && data != nullptr) {
            out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(tempPath, ec);
            if (errorOut) {
                *errorOut = "Write failed for temporary file: " + tempPath.string();
            }
            return false;
        }
    }

    std::filesystem::rename(tempPath, targetPath, ec);
    if (ec) {
        std::error_code removeEc;
        std::filesystem::remove(tempPath, removeEc);
        if (errorOut) {
            *errorOut = "Atomic rename failed for '" + targetPath.string() + "': " + ec.message();
        }
        return false;
    }

    return true;
}

bool writeTextAtomic(
    const std::filesystem::path& targetPath,
    std::string_view text,
    std::string* errorOut
) {
    return writeFileAtomic(
        targetPath,
        reinterpret_cast<const std::uint8_t*>(text.data()),
        text.size(),
        errorOut
    );
}

bool readFileBytes(
    const std::filesystem::path& path,
    std::vector<std::uint8_t>& outBytes,
    std::size_t maxBytes,
    std::string* errorOut
) {
    std::error_code ec;
    const auto fileSize = std::filesystem::file_size(path, ec);
    if (ec) {
        if (errorOut) {
            *errorOut = "Cannot stat file '" + path.string() + "': " + ec.message();
        }
        return false;
    }
    if (fileSize > maxBytes) {
        if (errorOut) {
            *errorOut = "File exceeds maximum allowed size: " + path.string();
        }
        return false;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (errorOut) {
            *errorOut = "Cannot open file for reading: " + path.string();
        }
        return false;
    }

    outBytes.resize(static_cast<std::size_t>(fileSize));
    if (fileSize > 0) {
        in.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(fileSize));
        if (!in) {
            outBytes.clear();
            if (errorOut) {
                *errorOut = "Failed reading file: " + path.string();
            }
            return false;
        }
    }
    return true;
}

bool readFileText(
    const std::filesystem::path& path,
    std::string& outText,
    std::size_t maxBytes,
    std::string* errorOut
) {
    std::vector<std::uint8_t> bytes;
    if (!readFileBytes(path, bytes, maxBytes, errorOut)) {
        return false;
    }
    outText.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

} // namespace retroblast::storage
