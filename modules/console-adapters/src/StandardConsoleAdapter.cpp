#include "retroblast/adapters/StandardConsoleAdapter.hpp"
#include <libretro.h>
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace retroblast::adapters {
StandardConsoleAdapter::StandardConsoleAdapter(ConsoleId console, bool privateGenesisPrototype) {
    profile_.id = console;
    profile_.key = consoleKey(console);
    profile_.displayName = consoleDisplayName(console);
    profile_.standardPorts = 2;
    profile_.maxPorts = 4;
    profile_.supportedCheatFormats = { CheatFormat::RawHex };
    auto add = [&](ActionId id, const char* label, int retroId, bool required = true, bool analog = false) {
        actions_.push_back({ id, actionKey(id), label, required, false, std::nullopt, analog, retroId });
    };
    add(ActionId::DPadUp, "D-Pad Up", RETRO_DEVICE_ID_JOYPAD_UP);
    add(ActionId::DPadDown, "D-Pad Down", RETRO_DEVICE_ID_JOYPAD_DOWN);
    add(ActionId::DPadLeft, "D-Pad Left", RETRO_DEVICE_ID_JOYPAD_LEFT);
    add(ActionId::DPadRight, "D-Pad Right", RETRO_DEVICE_ID_JOYPAD_RIGHT);
    auto analog = [&](bool right) {
        add(right ? ActionId::RightAnalogUp : ActionId::AnalogUp,
            right ? "Right Stick Up" : "Analog Stick Up", -1, false, true);
        add(right ? ActionId::RightAnalogDown : ActionId::AnalogDown,
            right ? "Right Stick Down" : "Analog Stick Down", -1, false, true);
        add(right ? ActionId::RightAnalogLeft : ActionId::AnalogLeft,
            right ? "Right Stick Left" : "Analog Stick Left", -1, false, true);
        add(right ? ActionId::RightAnalogRight : ActionId::AnalogRight,
            right ? "Right Stick Right" : "Analog Stick Right", -1, false, true);
    };
    switch (console) {
    case ConsoleId::Snes:
        profile_.defaultCoreId = "supafaust";
        profile_.supportedExtensions = {".sfc", ".smc", ".fig", ".swc", ".zip"};
        add(ActionId::B,"B",RETRO_DEVICE_ID_JOYPAD_B); add(ActionId::A,"A",RETRO_DEVICE_ID_JOYPAD_A);
        add(ActionId::Y,"Y",RETRO_DEVICE_ID_JOYPAD_Y); add(ActionId::X,"X",RETRO_DEVICE_ID_JOYPAD_X);
        add(ActionId::L,"L",RETRO_DEVICE_ID_JOYPAD_L); add(ActionId::R,"R",RETRO_DEVICE_ID_JOYPAD_R);
        break;
    case ConsoleId::Genesis:
        profile_.defaultCoreId = privateGenesisPrototype ? "clownmdemu" : "ares_md";
        profile_.maxPorts = 2;
        profile_.supportedCheatFormats.clear();
        profile_.supportedExtensions = {".md", ".gen", ".bin", ".smd", ".zip"};
        add(ActionId::A,"A",RETRO_DEVICE_ID_JOYPAD_B); add(ActionId::B,"B",RETRO_DEVICE_ID_JOYPAD_A);
        add(ActionId::R,"C",RETRO_DEVICE_ID_JOYPAD_R);
        add(ActionId::X,"X",RETRO_DEVICE_ID_JOYPAD_Y,false); add(ActionId::Y,"Y",RETRO_DEVICE_ID_JOYPAD_X,false);
        add(ActionId::Z,"Z",RETRO_DEVICE_ID_JOYPAD_L,false);
        break;
    case ConsoleId::GameBoy:
    case ConsoleId::GameBoyColor:
    case ConsoleId::Gba:
        profile_.defaultCoreId = console == ConsoleId::Gba ? "mgba"
            : console == ConsoleId::GameBoyColor ? "mgba-gbc" : "mgba-gb";
        profile_.standardPorts = profile_.maxPorts = 1;
        profile_.supportedExtensions = console == ConsoleId::Gba ? std::vector<std::string>{".gba", ".zip"}
            : console == ConsoleId::GameBoyColor ? std::vector<std::string>{".gbc", ".zip"}
            : std::vector<std::string>{".gb", ".dmg", ".zip"};
        add(ActionId::B,"B",RETRO_DEVICE_ID_JOYPAD_B); add(ActionId::A,"A",RETRO_DEVICE_ID_JOYPAD_A);
        if (console == ConsoleId::Gba) {
            add(ActionId::L,"L",RETRO_DEVICE_ID_JOYPAD_L); add(ActionId::R,"R",RETRO_DEVICE_ID_JOYPAD_R);
        }
        break;
    case ConsoleId::PlayStation:
        profile_.defaultCoreId = "mednafen_psx";
        profile_.analogStickCount = 2;
        profile_.supportedExtensions = {".cue", ".chd", ".bin", ".iso", ".m3u", ".exe"};
        profile_.libretroControllerDevice = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1); // Core-advertised DualShock preferred by host.
        add(ActionId::B,"Cross",RETRO_DEVICE_ID_JOYPAD_B); add(ActionId::A,"Circle",RETRO_DEVICE_ID_JOYPAD_A);
        add(ActionId::Y,"Square",RETRO_DEVICE_ID_JOYPAD_Y); add(ActionId::X,"Triangle",RETRO_DEVICE_ID_JOYPAD_X);
        add(ActionId::L,"L1",RETRO_DEVICE_ID_JOYPAD_L); add(ActionId::R,"R1",RETRO_DEVICE_ID_JOYPAD_R);
        add(ActionId::L2,"L2",RETRO_DEVICE_ID_JOYPAD_L2); add(ActionId::R2,"R2",RETRO_DEVICE_ID_JOYPAD_R2);
        add(ActionId::L3,"L3",RETRO_DEVICE_ID_JOYPAD_L3,false); add(ActionId::R3,"R3",RETRO_DEVICE_ID_JOYPAD_R3,false);
        analog(false); analog(true);
        break;
    case ConsoleId::N64:
        profile_.defaultCoreId = "mupen64plus_next";
        profile_.standardPorts = profile_.maxPorts = 4;
        profile_.supportedExtensions = {".z64", ".n64", ".v64", ".zip"};
        add(ActionId::A,"A",RETRO_DEVICE_ID_JOYPAD_B); add(ActionId::B,"B",RETRO_DEVICE_ID_JOYPAD_Y);
        add(ActionId::Z,"Z Trigger",RETRO_DEVICE_ID_JOYPAD_L2);
        add(ActionId::L,"L Shoulder",RETRO_DEVICE_ID_JOYPAD_SELECT); add(ActionId::R,"R Shoulder",RETRO_DEVICE_ID_JOYPAD_R2);
        add(ActionId::CameraUp,"C-Up",RETRO_DEVICE_ID_JOYPAD_X); add(ActionId::CameraDown,"C-Down",RETRO_DEVICE_ID_JOYPAD_A);
        add(ActionId::CameraLeft,"C-Left",RETRO_DEVICE_ID_JOYPAD_L); add(ActionId::CameraRight,"C-Right",RETRO_DEVICE_ID_JOYPAD_R);
        analog(false);
        break;
    default: throw std::invalid_argument("Use NesAdapter for NES");
    }
    if (console != ConsoleId::N64)
        add(ActionId::Select, console == ConsoleId::Genesis ? "Mode" : "Select", RETRO_DEVICE_ID_JOYPAD_SELECT);
    add(ActionId::Start,"Start",RETRO_DEVICE_ID_JOYPAD_START);
}

std::vector<CoreOption> StandardConsoleAdapter::defaultCoreOptions(Region) const {
    if (profile_.id == ConsoleId::PlayStation)
        return {{"beetle_psx_internal_resolution", "1x(native)"}};
    if (profile_.id == ConsoleId::N64)
        return {{"mupen64plus-rdp-plugin","gliden64"}, {"mupen64plus-rsp-plugin","hle"},
                {"mupen64plus-ThreadedRenderer","False"}, {"mupen64plus-alt-map","True"}};
    return {};
}
int StandardConsoleAdapter::retroPadIdForAction(ActionId action) const noexcept {
    for (const auto& descriptor : actions_) if (descriptor.id == action) return descriptor.retroPadId;
    return -1;
}
bool StandardConsoleAdapter::supportsExtension(std::string_view extension) const noexcept {
    std::string normalized;
    if (!extension.empty() && extension.front() != '.') normalized += '.';
    for (const unsigned char ch : extension) normalized += static_cast<char>(std::tolower(ch));
    return std::find(profile_.supportedExtensions.begin(), profile_.supportedExtensions.end(), normalized) != profile_.supportedExtensions.end();
}
std::uint8_t StandardConsoleAdapter::portCountForGame(bool fourPlayers) const noexcept {
    return fourPlayers ? std::min<std::uint8_t>(4, profile_.maxPorts) : profile_.standardPorts;
}
CheatCodeValidation StandardConsoleAdapter::validateCheatCode(std::string_view raw) const {
    CheatCodeValidation result;
    if (raw.empty() || raw.size() > 256) { result.errorMessage = "Enter a core-native cheat code (up to 256 characters)."; return result; }
    for (const unsigned char ch : raw) {
        const char upper = static_cast<char>(std::toupper(ch));
        if (keyboard_.allowedCharacters.find(upper) == std::string::npos) {
            result.errorMessage = "Unsupported character in cheat code."; return result;
        }
        result.normalizedCode += upper;
    }
    result.valid = result.normalizedCode.find_first_not_of(' ') != std::string::npos;
    return result;
}
std::vector<CoreCheatCommand> StandardConsoleAdapter::translateCheatGroups(
    const std::vector<CheatGroup>& groups, std::vector<std::string>* errors) const {
    std::vector<CoreCheatCommand> commands;
    for (const auto& group : groups) {
        if (!group.enabled) continue;
        std::vector<std::string> checkedCodes;
        bool valid = true;
        for (const auto& code : group.codes) {
            const auto checked = validateCheatCode(code);
            if (!checked.valid) {
                valid = false;
                if (errors) errors->push_back(group.name + ": " + checked.errorMessage);
            } else checkedCodes.push_back(checked.normalizedCode);
        }
        if (valid) for (const auto& code : checkedCodes)
            commands.push_back({static_cast<unsigned>(commands.size()), group.id, true, code});
    }
    return commands;
}
}
