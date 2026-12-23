#pragma once
#include "retroblast/adapters/ConsoleAdapter.hpp"

namespace retroblast::adapters {
class StandardConsoleAdapter final : public ConsoleAdapter {
public:
    explicit StandardConsoleAdapter(ConsoleId console, bool privateGenesisPrototype = false);
    const ConsoleProfile& profile() const noexcept override { return profile_; }
    const std::vector<ActionDescriptor>& actions() const noexcept override { return actions_; }
    std::vector<CoreOption> defaultCoreOptions(Region region) const override;
    int retroPadIdForAction(ActionId action) const noexcept override;
    const CheatKeyboardSpec& cheatKeyboardSpec() const noexcept override { return keyboard_; }
    CheatCodeValidation validateCheatCode(std::string_view code) const override;
    std::vector<CoreCheatCommand> translateCheatGroups(const std::vector<CheatGroup>& groups,
        std::vector<std::string>* errors = nullptr) const override;
    bool supportsExtension(std::string_view extension) const noexcept override;
    std::uint8_t portCountForGame(bool fourPlayers) const noexcept override;
private:
    ConsoleProfile profile_;
    std::vector<ActionDescriptor> actions_;
    CheatKeyboardSpec keyboard_ { "Core-native code", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-: =", {}, true };
};
}
