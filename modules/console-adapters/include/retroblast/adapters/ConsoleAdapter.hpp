#pragma once

#include "retroblast/adapters/Types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace retroblast::adapters {

class ConsoleAdapter {
public:
    virtual ~ConsoleAdapter() = default;

    virtual const ConsoleProfile& profile() const noexcept = 0;
    virtual const std::vector<ActionDescriptor>& actions() const noexcept = 0;
    virtual std::vector<CoreOption> defaultCoreOptions(Region region) const = 0;
    virtual int retroPadIdForAction(ActionId action) const noexcept = 0;
    virtual const CheatKeyboardSpec& cheatKeyboardSpec() const noexcept = 0;
    virtual CheatCodeValidation validateCheatCode(std::string_view rawCode) const = 0;

    // Translates enabled user-facing grouped cheats into core-specific commands.
    // Invalid or unsupported codes are never silently ignored: errors are appended
    // to `errors` when provided.
    virtual std::vector<CoreCheatCommand> translateCheatGroups(
        const std::vector<CheatGroup>& groups,
        std::vector<std::string>* errors = nullptr
    ) const = 0;

    virtual bool supportsExtension(std::string_view extension) const noexcept = 0;
    virtual std::uint8_t portCountForGame(bool fourPlayerSupported) const noexcept = 0;
};

} // namespace retroblast::adapters
