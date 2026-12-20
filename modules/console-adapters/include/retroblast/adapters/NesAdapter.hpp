#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"

#include <optional>
#include <string_view>

namespace retroblast::adapters {

class NesAdapter final : public ConsoleAdapter {
public:
    static constexpr const char* kGameGenieAlphabet = "APZLGITYEOXUKSVN";
    static constexpr std::size_t kMaxFceummCodePayloadLength = 900;

    NesAdapter();

    const ConsoleProfile& profile() const noexcept override;
    const std::vector<ActionDescriptor>& actions() const noexcept override;
    std::vector<CoreOption> defaultCoreOptions(Region region) const override;
    int retroPadIdForAction(ActionId action) const noexcept override;
    const CheatKeyboardSpec& cheatKeyboardSpec() const noexcept override;
    CheatCodeValidation validateCheatCode(std::string_view rawCode) const override;

    std::vector<CoreCheatCommand> translateCheatGroups(
        const std::vector<CheatGroup>& groups,
        std::vector<std::string>* errors = nullptr
    ) const override;

    bool supportsExtension(std::string_view extension) const noexcept override;
    std::uint8_t portCountForGame(bool fourPlayerSupported) const noexcept override;

    // Decodes a validated 6- or 8-character NES Game Genie code to ROM address,
    // replacement byte, and optional compare byte.
    static std::optional<DecodedGameGenieCode> decodeGameGenie(std::string_view code);

    // Parses a RetroArch-style .cht file into named grouped cheats, keeping only
    // entries whose codes validate for NES Game Genie.
    std::vector<CheatGroup> parseChtContent(
        std::string_view chtText,
        std::vector<std::string>* warnings = nullptr
    ) const;

private:
    ConsoleProfile profile_;
    std::vector<ActionDescriptor> actions_;
    CheatKeyboardSpec keyboardSpec_;
};

} // namespace retroblast::adapters
