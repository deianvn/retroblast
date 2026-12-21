#include "retroblast/adapters/NesAdapter.hpp"

#include <libretro.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>
#include <string>

namespace retroblast::adapters {
namespace {

std::string trimWhitespace(std::string_view input) {
    std::size_t begin = 0;
    while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin]))) {
        ++begin;
    }
    std::size_t end = input.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }
    return std::string { input.substr(begin, end - begin) };
}

int gameGenieCharToNibble(char ch) noexcept {
    constexpr std::string_view alphabet = NesAdapter::kGameGenieAlphabet;
    const auto pos = alphabet.find(ch);
    return pos == std::string_view::npos ? -1 : static_cast<int>(pos);
}

std::string stripQuotes(std::string_view raw) {
    std::string trimmed = trimWhitespace(raw);
    if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') {
        return trimmed.substr(1, trimmed.size() - 2);
    }
    return trimmed;
}

std::vector<std::string> splitCodeTokens(std::string_view raw) {
    std::vector<std::string> tokens;
    std::string current;
    for (char ch : raw) {
        if (ch == '+' || ch == ',' || ch == ';' || ch == ' ' || ch == '\t') {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        tokens.push_back(current);
    }
    return tokens;
}

} // namespace

NesAdapter::NesAdapter() {
    profile_.id = ConsoleId::Nes;
    profile_.key = consoleKey(ConsoleId::Nes);
    profile_.displayName = consoleDisplayName(ConsoleId::Nes);
    profile_.defaultCoreId = "fceumm";
    profile_.standardPorts = 2;
    profile_.maxPorts = 4;
    profile_.supportedExtensions = { ".nes", ".unf", ".unif", ".zip" };
    profile_.supportedCheatFormats = { CheatFormat::NesGameGenie };
    profile_.supportsTvRemote = false;

    // NES action descriptors; the wizard places Select and Start after all other mapping steps.
    actions_ = {
        { ActionId::DPadUp, "dpad_up", "D-Pad Up", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_UP },
        { ActionId::DPadDown, "dpad_down", "D-Pad Down", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_DOWN },
        { ActionId::DPadLeft, "dpad_left", "D-Pad Left", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_LEFT },
        { ActionId::DPadRight, "dpad_right", "D-Pad Right", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_RIGHT },
        { ActionId::B, "b", "B", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_B },
        { ActionId::A, "a", "A", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_A },
        { ActionId::Select, "select", "Select", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_SELECT },
        { ActionId::Start, "start", "Start", true, false, std::nullopt, false, RETRO_DEVICE_ID_JOYPAD_START },
        { ActionId::TurboB, "turbo_b", "Turbo B", false, true, ActionId::B, false, -1 },
        { ActionId::TurboA, "turbo_a", "Turbo A", false, true, ActionId::A, false, -1 },
    };

    keyboardSpec_.formatName = "Game Genie";
    keyboardSpec_.allowedCharacters = kGameGenieAlphabet;
    keyboardSpec_.validLengths = { 6, 8 };
    keyboardSpec_.uppercaseOnly = true;
}

const ConsoleProfile& NesAdapter::profile() const noexcept {
    return profile_;
}

const std::vector<ActionDescriptor>& NesAdapter::actions() const noexcept {
    return actions_;
}

std::vector<CoreOption> NesAdapter::defaultCoreOptions(Region region) const {
    return {
        { "fceumm_region", regionName(region) },
        // Frontend turbo drives Turbo A/B consistently across all player ports.
        { "fceumm_turbo_enable", "None" },
        { "fceumm_up_down_allowed", "disabled" },
        { "fceumm_nospritelimit", "disabled" },
    };
}

int NesAdapter::retroPadIdForAction(ActionId action) const noexcept {
    for (const auto& descriptor : actions_) {
        if (descriptor.id == action) {
            return descriptor.retroPadId;
        }
    }
    return -1;
}

const CheatKeyboardSpec& NesAdapter::cheatKeyboardSpec() const noexcept {
    return keyboardSpec_;
}

CheatCodeValidation NesAdapter::validateCheatCode(std::string_view rawCode) const {
    CheatCodeValidation result;
    const std::string trimmed = trimWhitespace(rawCode);
    if (trimmed.empty()) {
        result.errorMessage = "Game Genie code cannot be empty.";
        return result;
    }

    std::string normalized;
    normalized.reserve(trimmed.size());
    for (unsigned char ch : trimmed) {
        const char upper = static_cast<char>(std::toupper(ch));
        if (gameGenieCharToNibble(upper) < 0) {
            result.errorMessage = std::string("Invalid Game Genie character '") +
                static_cast<char>(ch) + "' (allowed: " + kGameGenieAlphabet + ").";
            return result;
        }
        normalized.push_back(upper);
    }

    if (normalized.size() != 6 && normalized.size() != 8) {
        result.errorMessage = "NES Game Genie codes must be 6 or 8 characters (got " +
            std::to_string(normalized.size()) + ").";
        return result;
    }

    if (!decodeGameGenie(normalized).has_value()) {
        result.errorMessage = "Failed to decode NES Game Genie code '" + normalized + "'.";
        return result;
    }

    result.valid = true;
    result.normalizedCode = std::move(normalized);
    return result;
}

std::vector<CoreCheatCommand> NesAdapter::translateCheatGroups(
    const std::vector<CheatGroup>& groups,
    std::vector<std::string>* errors
) const {
    std::vector<CoreCheatCommand> commands;
    unsigned nextIndex = 0;

    for (const auto& group : groups) {
        if (!group.enabled) {
            continue;
        }

        if (group.format != CheatFormat::NesGameGenie) {
            if (errors) {
                errors->push_back("Cheat '" + group.name + "' uses an unsupported cheat format for NES.");
            }
            continue;
        }

        if (group.codes.empty()) {
            if (errors) {
                errors->push_back("Cheat '" + group.name + "' has no codes.");
            }
            continue;
        }

        std::vector<std::string> normalizedCodes;
        normalizedCodes.reserve(group.codes.size());
        bool groupValid = true;
        for (const auto& rawCode : group.codes) {
            const auto validation = validateCheatCode(rawCode);
            if (!validation.valid) {
                groupValid = false;
                if (errors) {
                    errors->push_back("Cheat '" + group.name + "': " + validation.errorMessage);
                }
            } else {
                normalizedCodes.push_back(validation.normalizedCode);
            }
        }

        if (!groupValid || normalizedCodes.empty()) {
            continue;
        }

        // Pack grouped codes using '+' (supported by FCEUmm's retro_cheat_set)
        // while staying well below FCEUmm's 1024-byte internal copy buffer.
        std::string payload;
        for (const auto& code : normalizedCodes) {
            const std::size_t extra = payload.empty() ? code.size() : code.size() + 1;
            if (!payload.empty() && payload.size() + extra > kMaxFceummCodePayloadLength) {
                commands.push_back({ nextIndex++, group.id, true, payload });
                payload.clear();
            }
            if (!payload.empty()) {
                payload.push_back('+');
            }
            payload += code;
        }
        if (!payload.empty()) {
            commands.push_back({ nextIndex++, group.id, true, payload });
        }
    }

    return commands;
}

bool NesAdapter::supportsExtension(std::string_view extension) const noexcept {
    std::string normalized;
    normalized.reserve(extension.size() + 1);
    if (!extension.empty() && extension.front() != '.') {
        normalized.push_back('.');
    }
    for (unsigned char ch : extension) {
        normalized.push_back(static_cast<char>(std::tolower(ch)));
    }
    return std::find(
        profile_.supportedExtensions.begin(),
        profile_.supportedExtensions.end(),
        normalized
    ) != profile_.supportedExtensions.end();
}

std::uint8_t NesAdapter::portCountForGame(bool fourPlayerSupported) const noexcept {
    return fourPlayerSupported ? profile_.maxPorts : profile_.standardPorts;
}

std::optional<DecodedGameGenieCode> NesAdapter::decodeGameGenie(std::string_view code) {
    if (code.size() != 6 && code.size() != 8) {
        return std::nullopt;
    }

    int n[8] {};
    for (std::size_t i = 0; i < code.size(); ++i) {
        const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(code[i])));
        n[i] = gameGenieCharToNibble(upper);
        if (n[i] < 0) {
            return std::nullopt;
        }
    }

    DecodedGameGenieCode decoded;
    std::uint16_t address = 0x8000;
    std::uint8_t value = 0;

    value |= static_cast<std::uint8_t>(n[0] & 0x07);
    value |= static_cast<std::uint8_t>((n[0] & 0x08) << 4);
    value |= static_cast<std::uint8_t>((n[1] & 0x07) << 4);

    address |= static_cast<std::uint16_t>((n[1] & 0x08) << 4);
    address |= static_cast<std::uint16_t>((n[2] & 0x07) << 4);
    address |= static_cast<std::uint16_t>((n[3] & 0x07) << 12);
    address |= static_cast<std::uint16_t>(n[3] & 0x08);
    address |= static_cast<std::uint16_t>(n[4] & 0x07);
    address |= static_cast<std::uint16_t>((n[4] & 0x08) << 8);
    address |= static_cast<std::uint16_t>((n[5] & 0x07) << 8);

    if (code.size() == 6) {
        value |= static_cast<std::uint8_t>(n[5] & 0x08);
    } else {
        std::uint8_t compare = 0;
        compare |= static_cast<std::uint8_t>(n[5] & 0x08);
        compare |= static_cast<std::uint8_t>(n[6] & 0x07);
        compare |= static_cast<std::uint8_t>((n[6] & 0x08) << 4);
        compare |= static_cast<std::uint8_t>((n[7] & 0x07) << 4);
        value |= static_cast<std::uint8_t>(n[7] & 0x08);
        decoded.compare = compare;
    }

    decoded.address = address;
    decoded.value = value;
    return decoded;
}

std::vector<CheatGroup> NesAdapter::parseChtContent(
    std::string_view chtText,
    std::vector<std::string>* warnings
) const {
    struct RawEntry {
        std::string desc;
        std::string code;
        bool enable { false };
    };

    std::map<unsigned, RawEntry> entries;
    std::istringstream stream { std::string { chtText } };
    std::string line;
    while (std::getline(stream, line)) {
        const std::string trimmed = trimWhitespace(line);
        if (trimmed.empty() || trimmed.front() == '#' || trimmed.front() == ';') {
            continue;
        }
        const auto eqPos = trimmed.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }
        const std::string key = trimWhitespace(std::string_view { trimmed }.substr(0, eqPos));
        const std::string value = stripQuotes(std::string_view { trimmed }.substr(eqPos + 1));

        if (key.rfind("cheat", 0) != 0) {
            continue;
        }
        const auto underscorePos = key.find('_');
        if (underscorePos == std::string::npos || underscorePos <= 5) {
            continue;
        }
        unsigned index = 0;
        try {
            index = static_cast<unsigned>(std::stoul(key.substr(5, underscorePos - 5)));
        } catch (...) {
            continue;
        }

        const std::string field = key.substr(underscorePos + 1);
        auto& entry = entries[index];
        if (field == "desc") {
            entry.desc = value;
        } else if (field == "code") {
            entry.code = value;
        } else if (field == "enable") {
            std::string lower = value;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            entry.enable = (lower == "true" || lower == "1");
        }
    }

    std::vector<CheatGroup> result;
    for (const auto& [index, entry] : entries) {
        if (entry.code.empty()) {
            continue;
        }
        const auto tokens = splitCodeTokens(entry.code);
        std::vector<std::string> validCodes;
        bool valid = !tokens.empty();
        for (const auto& token : tokens) {
            const auto check = validateCheatCode(token);
            if (!check.valid) {
                valid = false;
                if (warnings) {
                    warnings->push_back("Skipped cheat #" + std::to_string(index) +
                        " ('" + entry.desc + "'): " + check.errorMessage);
                }
                break;
            }
            validCodes.push_back(check.normalizedCode);
        }
        if (!valid) {
            continue;
        }

        CheatGroup group;
        group.id = "cht_" + std::to_string(index);
        group.name = entry.desc.empty() ? ("Cheat " + std::to_string(index + 1)) : entry.desc;
        group.enabled = entry.enable;
        group.format = CheatFormat::NesGameGenie;
        group.codes = std::move(validCodes);
        result.push_back(std::move(group));
    }
    return result;
}

} // namespace retroblast::adapters
