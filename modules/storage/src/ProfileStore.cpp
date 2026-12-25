#include "retroblast/storage/ProfileStore.hpp"
#include "retroblast/storage/AtomicFile.hpp"

#include <algorithm>
#include <sstream>
#include <iomanip>
#include <charconv>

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

bool ProfileStore::saveNavigationProfiles(const std::vector<input::NavigationProfile>& profiles, std::string* errorOut) const {
    std::ostringstream out;
    out << "RBNAV_V3\n";
    for (const auto& profile : profiles) {
        out << std::quoted(profile.controllerTypeKey) << ' ' << std::quoted(profile.individualDeviceKey) << ' '
            << std::quoted(input::PhysicalControl::fromButton(profile.ok).toKey()) << ' '
            << std::quoted(input::PhysicalControl::fromButton(profile.back).toKey()) << ' ' << profile.menuShortcut.size();
        for (const auto button : profile.menuShortcut) out << ' ' << std::quoted(input::PhysicalControl::fromButton(button).toKey());
        for (const auto button : profile.dpad) out << ' ' << std::quoted(button.toKey());
        out << '\n';
    }
    return writeTextAtomic(layout_.profilesDir() / "navigation_profiles.rbcfg", out.str(), errorOut);
}

std::vector<input::NavigationProfile> ProfileStore::loadNavigationProfiles(std::string* errorOut) const {
    const auto path = layout_.profilesDir() / "navigation_profiles.rbcfg";
    if (!std::filesystem::exists(path)) return {};
    std::string text;
    if (!readFileText(path, text, 1024 * 1024, errorOut)) return {};
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || (line != "RBNAV_V1" && line != "RBNAV_V2" && line != "RBNAV_V3")) {
        if (errorOut) *errorOut = "Unsupported navigation profile version.";
        return {};
    }
    const bool v3 = line == "RBNAV_V3";
    const bool v2 = v3 || line == "RBNAV_V2";
    std::vector<input::NavigationProfile> result;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        input::NavigationProfile profile;
        std::string okKey, backKey;
        if (!(row >> std::quoted(profile.controllerTypeKey) >> std::quoted(profile.individualDeviceKey) >>
            std::quoted(okKey) >> std::quoted(backKey))) continue;
        const auto ok = input::PhysicalControl::fromKey(okKey), back = input::PhysicalControl::fromKey(backKey);
        if (!ok || !back || ok->kind != input::PhysicalControlKind::Button || back->kind != input::PhysicalControlKind::Button || *ok == *back) continue;
        profile.ok = ok->button;
        profile.back = back->button;
        if (v2) {
            std::size_t count = 0;
            if (!(row >> count) || count > static_cast<std::size_t>(input::PhysicalButton::Count)) continue;
            bool valid = true;
            for (std::size_t i = 0; i < count; ++i) {
                std::string key;
                if (!(row >> std::quoted(key))) { valid = false; break; }
                const auto button = input::PhysicalControl::fromKey(key);
                if (!button || button->kind != input::PhysicalControlKind::Button ||
                    std::find(profile.menuShortcut.begin(), profile.menuShortcut.end(), button->button) != profile.menuShortcut.end()) { valid = false; break; }
                profile.menuShortcut.push_back(button->button);
            }
            if (!valid) continue;
        }
        if (v3) {
            bool valid = true;
            for (auto& direction : profile.dpad) {
                std::string key;
                if (!(row >> std::quoted(key))) { valid = false; break; }
                const auto button = input::PhysicalControl::fromKey(key);
                if (!button) { valid = false; break; }
                direction = *button;
            }
            if (!valid) continue;
        }
        result.push_back(std::move(profile));
    }
    return result;
}

bool ProfileStore::saveProfiles(
    const std::vector<input::MappingProfile>& profiles,
    std::string* errorOut
) const {
    std::ostringstream out;
    out << "RBPROFILES_V1\n";
    for (const auto& p : profiles) {
        if (p.modifierButtons[0] && p.modifierButtons[0] == p.modifierButtons[1]) {
            if (errorOut) *errorOut = "ALT1 and ALT2 must use different buttons.";
            return false;
        }
        for (const auto& [action, mask] : p.bindingModifiers) {
            if (mask == 0 || mask > 3 || !p.bindingFor(action)) {
                if (errorOut) *errorOut = "Invalid modifier combination in controller profile.";
                return false;
            }
        }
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
        out << '|' << (p.analogDpadEnabled ? 1 : 0) << '|';
        for (std::size_t i = 0; i < p.menuShortcut.size(); ++i) {
            if (i) out << ',';
            out << input::PhysicalControl::fromButton(p.menuShortcut[i]).toKey();
        }
        out << '|' << input::PhysicalControl::fromButton(p.pauseButton).toKey()
            << '|' << (p.allowStartSelectPauseChord ? 1 : 0)
            << '|' << (p.analogEnabled ? 1 : 0) << '|';
        for (std::size_t i = 0; i < p.modifierButtons.size(); ++i) {
            if (i) out << ',';
            out << (p.modifierButtons[i] ? input::PhysicalControl::fromButton(*p.modifierButtons[i]).toKey() : "-");
        }
        out << '|';
        first = true;
        for (const auto& [action, mask] : p.bindingModifiers) {
            if (!first) out << ',';
            first = false;
            out << adapters::actionKey(action) << '=' << static_cast<unsigned>(mask);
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
        profile.analogDpadEnabled = cols.size() > 9 && cols[9] == "1";
        if (cols.size() > 10 && !cols[10].empty()) {
            for (const auto& key : splitBy(cols[10], ',')) {
                const auto button = input::PhysicalControl::fromKey(key);
                if (!button || button->kind != input::PhysicalControlKind::Button) {
                    profile.menuShortcut.clear();
                    break;
                }
                if (std::find(profile.menuShortcut.begin(), profile.menuShortcut.end(), button->button) == profile.menuShortcut.end()) {
                    profile.menuShortcut.push_back(button->button);
                }
            }
        }
        if (cols.size() > 11) {
            if (const auto button = input::PhysicalControl::fromKey(cols[11]);
                button && button->kind == input::PhysicalControlKind::Button) profile.pauseButton = button->button;
        }
        if (cols.size() > 12) profile.allowStartSelectPauseChord = cols[12] == "1";
        if (cols.size() > 13) profile.analogEnabled = cols[13] != "0";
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
        if (cols.size() > 14) {
            const auto modifiers = splitBy(cols[14], ',');
            if (modifiers.size() != profile.modifierButtons.size()) {
                if (errorOut) *errorOut = "Invalid modifier buttons in controller profile.";
                return {};
            }
            for (std::size_t i = 0; i < modifiers.size(); ++i) {
                if (modifiers[i] == "-") continue;
                const auto button = input::PhysicalControl::fromKey(modifiers[i]);
                if (!button || button->kind != input::PhysicalControlKind::Button) {
                    if (errorOut) *errorOut = "Invalid ALT modifier button in controller profile.";
                    return {};
                }
                profile.modifierButtons[i] = button->button;
            }
            if (profile.modifierButtons[0] && profile.modifierButtons[0] == profile.modifierButtons[1]) {
                if (errorOut) *errorOut = "ALT1 and ALT2 must use different buttons.";
                return {};
            }
        }
        if (cols.size() > 15 && !cols[15].empty()) {
            for (const auto& token : splitBy(cols[15], ',')) {
                const auto eq = token.find('=');
                const auto action = adapters::actionFromKey(token.substr(0, eq));
                unsigned mask = 0;
                const auto value = std::string_view(token).substr(eq == std::string::npos ? token.size() : eq + 1);
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), mask);
                if (!action || !profile.bindingFor(*action) || parsed.ec != std::errc{} ||
                    parsed.ptr != value.data() + value.size() || mask == 0 || mask > 3) {
                    if (errorOut) *errorOut = "Invalid shifted binding in controller profile.";
                    return {};
                }
                profile.bindingModifiers[*action] = static_cast<std::uint8_t>(mask);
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
