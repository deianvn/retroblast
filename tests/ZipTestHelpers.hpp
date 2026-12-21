#pragma once

#include "TestHarness.hpp"
#include <zlib.h>
#include <cstdint>
#include <string>
#include <vector>

namespace retroblast::test {
struct ZipTestEntry {
    std::string name;
    std::vector<std::uint8_t> bytes;
    bool deflated {true};
};

// Small, valid ZIP fixtures with both common compression methods.
inline std::vector<std::uint8_t> makeZip(const std::vector<ZipTestEntry>& entries) {
    std::vector<std::uint8_t> zip, directory;
    auto word = [](auto& out, std::uint32_t value, int width) {
        for (int i = 0; i < width; ++i) out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    };
    for (const auto& entry : entries) {
        auto compressed = entry.bytes;
        if (entry.deflated) {
            z_stream stream {};
            RB_REQUIRE(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
                "Initialize raw deflate fixture");
            compressed.resize(deflateBound(&stream, entry.bytes.size()));
            stream.next_in = const_cast<Bytef*>(entry.bytes.data());
            stream.avail_in = static_cast<uInt>(entry.bytes.size());
            stream.next_out = compressed.data();
            stream.avail_out = static_cast<uInt>(compressed.size());
            const int result = deflate(&stream, Z_FINISH);
            compressed.resize(stream.total_out);
            deflateEnd(&stream);
            RB_REQUIRE(result == Z_STREAM_END, "Compress ZIP fixture");
        }
        const auto offset = zip.size();
        const auto crc = crc32(0, entry.bytes.data(), static_cast<uInt>(entry.bytes.size()));
        word(zip, 0x04034b50, 4); word(zip, 20, 2); word(zip, 0, 2);
        word(zip, entry.deflated ? 8 : 0, 2); word(zip, 0, 4);
        word(zip, crc, 4); word(zip, compressed.size(), 4); word(zip, entry.bytes.size(), 4);
        word(zip, entry.name.size(), 2); word(zip, 0, 2);
        zip.insert(zip.end(), entry.name.begin(), entry.name.end());
        zip.insert(zip.end(), compressed.begin(), compressed.end());

        word(directory, 0x02014b50, 4); word(directory, 20, 2); word(directory, 20, 2);
        word(directory, 0, 2); word(directory, entry.deflated ? 8 : 0, 2); word(directory, 0, 4);
        word(directory, crc, 4); word(directory, compressed.size(), 4); word(directory, entry.bytes.size(), 4);
        word(directory, entry.name.size(), 2); word(directory, 0, 2); word(directory, 0, 2);
        word(directory, 0, 2); word(directory, 0, 2); word(directory, 0, 4); word(directory, offset, 4);
        directory.insert(directory.end(), entry.name.begin(), entry.name.end());
    }
    const auto offset = zip.size();
    zip.insert(zip.end(), directory.begin(), directory.end());
    word(zip, 0x06054b50, 4); word(zip, 0, 2); word(zip, 0, 2);
    word(zip, entries.size(), 2); word(zip, entries.size(), 2);
    word(zip, directory.size(), 4); word(zip, offset, 4); word(zip, 0, 2);
    return zip;
}
} // namespace retroblast::test
