#include "retroblast/storage/CheatStore.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <sstream>

namespace retroblast::storage {
namespace {

std::string escapeField(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        if (ch == '%' || ch == '|' || ch == '\n' || ch == '\r' || ch == ',') {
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

CheatStore::CheatStore(StorageLayout layout) : layout_(std::move(layout)) {
}

std::filesystem::path CheatStore::cheatFilePath(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    return layout_.cheatsDir(console) / (gameId + ".rbcheats");
}

bool CheatStore::saveGameCheats(
    adapters::ConsoleId console,
    const std::string& gameId,
    const std::vector<adapters::CheatGroup>& groups,
    std::string* errorOut
) const {
    std::ostringstream out;
    out << "RBCHEATS_V1\n";
    for (const auto& group : groups) {
        out << escapeField(group.id) << '|'
            << escapeField(group.name) << '|'
            << (group.enabled ? "1" : "0") << '|'
            << static_cast<int>(group.format) << '|';
        for (std::size_t i = 0; i < group.codes.size(); ++i) {
            if (i > 0) {
                out << ',';
            }
            out << escapeField(group.codes[i]);
        }
        out << '\n';
    }
    return writeTextAtomic(cheatFilePath(console, gameId), out.str(), errorOut);
}

std::vector<adapters::CheatGroup> CheatStore::loadGameCheats(
    adapters::ConsoleId console,
    const std::string& gameId,
    std::string* errorOut
) const {
    const auto path = cheatFilePath(console, gameId);
    if (!std::filesystem::exists(path)) {
        return {};
    }

    std::string text;
    if (!readFileText(path, text, 4u * 1024u * 1024u, errorOut)) {
        return {};
    }

    std::vector<adapters::CheatGroup> groups;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "RBCHEATS_V1") {
        if (errorOut) {
            *errorOut = "Unsupported cheat file version in " + path.string();
        }
        return {};
    }

    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cols = splitBy(line, '|');
        if (cols.size() < 5) {
            continue;
        }
        adapters::CheatGroup group;
        group.id = unescapeField(cols[0]);
        group.name = unescapeField(cols[1]);
        group.enabled = (cols[2] == "1");
        try {
            group.format = static_cast<adapters::CheatFormat>(std::stoi(cols[3]));
        } catch (...) {
            group.format = adapters::CheatFormat::NesGameGenie;
        }
        if (!cols[4].empty()) {
            for (const auto& codeTok : splitBy(cols[4], ',')) {
                if (!codeTok.empty()) {
                    group.codes.push_back(unescapeField(codeTok));
                }
            }
        }
        groups.push_back(std::move(group));
    }
    return groups;
}

} // namespace retroblast::storage
