#pragma once
#include "retroblast/adapters/ConsoleAdapter.hpp"
#include <array>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <optional>
#include <string_view>

namespace retroblast::adapters {
inline constexpr std::array kGameBoyConsoles {ConsoleId::Gba, ConsoleId::GameBoy, ConsoleId::GameBoyColor};
inline bool isGameBoyFamily(ConsoleId console) noexcept {
    return std::find(kGameBoyConsoles.begin(), kGameBoyConsoles.end(), console) != kGameBoyConsoles.end();
}
inline std::optional<ConsoleId> gameBoyConsoleForFilename(std::string_view name) {
    auto ext = std::filesystem::path(name).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (ext == ".gb" || ext == ".dmg") return ConsoleId::GameBoy;
    if (ext == ".gbc") return ConsoleId::GameBoyColor;
    if (ext == ".gba") return ConsoleId::Gba;
    return {};
}
inline const char* consoleMenuName(ConsoleId console) noexcept {
    return isGameBoyFamily(console) ? "Game Boy" : consoleDisplayName(console);
}
}
