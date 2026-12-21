#pragma once

#include "retroblast/adapters/NesAdapter.hpp"

#include <kit2d/core/Graphics.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace retroblast::frontend {

// Format-aware custom cheat keyboard using only the adapter's allowed characters.
// Default NES Game Genie layout:
// Row 0: A P Z L G I T Y | Delete
// Row 1: E O X U K S V N | Add code
class GameGenieKeyboard {
public:
    GameGenieKeyboard();

    void configure(adapters::CheatKeyboardSpec spec);
    void typeCharacter(char ch);
    void moveUp();
    void moveDown();
    void moveLeft();
    void moveRight();

    // Activates the focused key. Returns true when a valid 6/8-char code is submitted
    // into `outSubmittedCode`.
    bool activate(const adapters::ConsoleAdapter& adapter, std::string& outSubmittedCode);
    void backspace();
    void clearInput();

    const std::string& buffer() const noexcept { return buffer_; }
    const std::string& statusMessage() const noexcept { return statusMessage_; }
    bool lastError() const noexcept { return hasError_; }
    int rowCount() const noexcept { return std::max(2, static_cast<int>((spec_.allowedCharacters.size() + 7) / 8)); }
    int focusedRow() const noexcept { return row_; }
    int focusedCol() const noexcept { return col_; }

    void render(kit2d::Graphics& graphics, int originX, int originY, int width) const;

private:
    static constexpr int kCols = 9; // 8 letters + 1 action button (Delete / Add code)

    adapters::CheatKeyboardSpec spec_ { "Game Genie", "APZLGITYEOXUKSVN", {6, 8}, true };
    int row_ { 0 };
    int col_ { 0 };
    std::string buffer_;
    std::string statusMessage_ { "Uppercase only / Valid Game Genie letters / 6 or 8 characters" };
    bool hasError_ { false };
};

} // namespace retroblast::frontend
