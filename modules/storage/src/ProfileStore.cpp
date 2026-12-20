#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <sstream>

namespace retroblast::storage {
namespace {

std::string escapeField(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        if (ch == '%' || ch == '|' || ch == '\n' || ch == '\r' || ch == ',' || ch == '=') {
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

ProfileStore::ProfileStore(StorageLayout layout) : layout_(std::move(layout)) {
}

bool ProfileStore::saveProfiles(
    const std::vector<input::MappingProfile>& profiles,
    std::string* errorOut
) const {
    std::ostringstream out;
    out << "RBPROFILES_V1\n";
    for (const auto& p : profiles) {
        out << adapters::consoleKey(p.console) << '|'
            << escapeField(p.controllerTypeKey) << '|'
            << escapeField(p.individualDeviceKey) << '|'
            << escapeField(p.gameId) << '|'
            << p.calibration.stickDeadZone << '|'
            << p.calibration.stickSensitivity << '|'
            << p.calibration.triggerThreshold << '|'
            << static_cast<int>(p.turboSpeed) << '|';
        bool first = true;
        for (const auto& [action, control] : p.bindings) {
            if (!first) {
                out << ',';
            }
            first = false;
            out << adapters::actionKey(action) << '=' << control.toKey();
        }
        out << '\n';
    }
    return writeTextAtomic(layout_.profilesDir() / "controller_profiles.rbcfg", out.str(), errorOut);
}

std::vector<input::MappingProfile> ProfileStore::loadProfiles(std::string* errorOut) const {
    const auto path = layout_.profilesDir() / "controller_profiles.rbcfg";
    if (!std::filesystem::exists(path)) {
        return {};
    }
    std::string text;
    if (!readFileText(path, text, 4u * 1024u * 1024u, errorOut)) {
        return {};
    }

    std::vector<input::MappingProfile> result;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "RBPROFILES_V1") {
        if (errorOut) {
            *errorOut = "Unsupported profile file version.";
        }
        return {};
    }

    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cols = splitBy(line, '|');
        if (cols.size() < 9) {
            continue;
        }
        const auto consoleOpt = adapters::consoleFromKey(cols[0]);
        if (!consoleOpt.has_value()) {
            continue;
        }
        input::MappingProfile profile;
        profile.console = *consoleOpt;
        profile.controllerTypeKey = unescapeField(cols[1]);
        profile.individualDeviceKey = unescapeField(cols[2]);
        profile.gameId = unescapeField(cols[3]);
        try {
            profile.calibration.stickDeadZone = std::stof(cols[4]);
            profile.calibration.stickSensitivity = std::stof(cols[5]);
            profile.calibration.triggerThreshold = std::stof(cols[6]);
            profile.turboSpeed = static_cast<input::TurboSpeed>(std::stoi(cols[7]));
        } catch (...) {
        }
        if (!cols[8].empty()) {
            for (const auto& pairTok : splitBy(cols[8], ',')) {
                const auto eq = pairTok.find('=');
                if (eq == std::string::npos) {
                    continue;
                }
                const auto actOpt = adapters::actionFromKey(pairTok.substr(0, eq));
                const auto ctrlOpt = input::PhysicalControl::fromKey(pairTok.substr(eq + 1));
                if (actOpt.has_value() && ctrlOpt.has_value()) {
                    profile.bindings[*actOpt] = *ctrlOpt;
                }
            }
        }
        result.push_back(std::move(profile));
    }
    return result;
}

bool ProfileStore::savePortPreferences(
    adapters::ConsoleId console,
    const std::string& gameId,
    const std::vector<input::SavedPortPreference>& preferences,
    std::string* errorOut
) const {
    std::ostringstream out;
    out << "RBPORTS_V1\n";
    for (const auto& pref : preferences) {
        out << pref.portIndex << '|'
            << escapeField(pref.individualDeviceKey) << '|'
            << escapeField(pref.controllerTypeKey) << '\n';
    }
    const std::string filename = std::string("ports_") + adapters::consoleKey(console) + "_" +
        (gameId.empty() ? "default" : gameId) + ".rbcfg";
    return writeTextAtomic(layout_.profilesDir() / filename, out.str(), errorOut);
}

std::vector<input::SavedPortPreference> ProfileStore::loadPortPreferences(
    adapters::ConsoleId console,
    const std::string& gameId
) const {
    const std::string filename = std::string("ports_") + adapters::consoleKey(console) + "_" +
        (gameId.empty() ? "default" : gameId) + ".rbcfg";
    const auto path = layout_.profilesDir() / filename;
    if (!std::filesystem::exists(path)) {
        return {};
    }
    std::string text;
    if (!readFileText(path, text)) {
        return {};
    }

    std::vector<input::SavedPortPreference> prefs;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line != "RBPORTS_V1") {
        return {};
    }
    while (std::getline(in, line)) {
        if (line.empty()) {
            continue;
        }
        const auto cols = splitBy(line, '|');
        if (cols.size() < 3) {
            continue;
        }
        try {
            prefs.push_back({
                std::stoi(cols[0]),
                unescapeField(cols[1]),
                unescapeField(cols[2])
            });
        } catch (...) {
        }
    }
    return prefs;
}

} // namespace retroblast::storage
