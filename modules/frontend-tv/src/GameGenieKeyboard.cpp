#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/BitmapFont.hpp"

#include <array>

namespace retroblast::frontend {
namespace {

constexpr std::array<std::array<char, 8>, 2> kLetters { {
    { 'A', 'P', 'Z', 'L', 'G', 'I', 'T', 'Y' },
    { 'E', 'O', 'X', 'U', 'K', 'S', 'V', 'N' },
} };

} // namespace

GameGenieKeyboard::GameGenieKeyboard() = default;

void GameGenieKeyboard::moveUp() {
    row_ = (row_ + kRows - 1) % kRows;
}

void GameGenieKeyboard::moveDown() {
    row_ = (row_ + 1) % kRows;
}

void GameGenieKeyboard::moveLeft() {
    col_ = (col_ + kCols - 1) % kCols;
}

void GameGenieKeyboard::moveRight() {
    col_ = (col_ + 1) % kCols;
}

bool GameGenieKeyboard::activate(const adapters::NesAdapter& adapter, std::string& outSubmittedCode) {
    if (col_ < 8) {
        if (buffer_.size() < 8) {
            buffer_.push_back(kLetters[static_cast<std::size_t>(row_)][static_cast<std::size_t>(col_)]);
            hasError_ = false;
            statusMessage_ = "Uppercase only / Valid Game Genie letters / 6 or 8 characters";
        }
        return false;
    }

    if (row_ == 0) {
        backspace();
        return false;
    }

    // Row 1, Col 8 == "Add code"
    const auto validation = adapter.validateCheatCode(buffer_);
    if (!validation.valid) {
        hasError_ = true;
        statusMessage_ = validation.errorMessage;
        return false;
    }

    outSubmittedCode = validation.normalizedCode;
    buffer_.clear();
    hasError_ = false;
    statusMessage_ = "Added code " + outSubmittedCode;
    return true;
}

void GameGenieKeyboard::backspace() {
    if (!buffer_.empty()) {
        buffer_.pop_back();
    }
    hasError_ = false;
}

void GameGenieKeyboard::clearInput() {
    buffer_.clear();
    hasError_ = false;
    statusMessage_ = "Uppercase only / Valid Game Genie letters / 6 or 8 characters";
}

void GameGenieKeyboard::render(kit2d::Graphics& graphics, int originX, int originY, int width) const {
    const int gap = 10;
    const int actionW = 156;
    const int keyAreaW = width - actionW - gap;
    const int keyW = (keyAreaW - gap * 7) / 8;
    const int keyH = 48;

    BitmapFont::drawText(graphics, "ADD GAME GENIE CODE", originX, originY - 30, 2, 226, 232, 240);
    const std::string displayCode = buffer_.empty() ? "______" : buffer_;
    BitmapFont::drawText(graphics, displayCode, originX + 340, originY - 30, 3, 45, 212, 191);

    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const bool focused = (r == row_ && c == col_);
            const int kx = (c < 8)
                ? (originX + c * (keyW + gap))
                : (originX + 8 * (keyW + gap));
            const int ky = originY + r * (keyH + gap);
            const int kw = (c < 8) ? keyW : actionW;

            if (focused) {
                graphics.setColor(18, 138, 132, 255);
            } else if (c == 8 && r == 1) {
                graphics.setColor(14, 116, 112, 255);
            } else {
                graphics.setColor(27, 45, 66, 255);
            }
            graphics.fillRect({ kx, ky, kw, keyH });

            if (focused) {
                graphics.setColor(45, 212, 191, 255);
            } else {
                graphics.setColor(49, 73, 98, 255);
            }
            graphics.drawRect({ kx, ky, kw, keyH });

            std::string label;
            if (c < 8) {
                label.push_back(kLetters[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)]);
            } else {
                label = (r == 0) ? "DELETE" : "ADD CODE";
            }
            BitmapFont::drawTextCentered(
                graphics,
                label,
                kx + kw / 2,
                ky + (keyH - 14) / 2,
                2,
                241,
                245,
                249
            );
        }
    }

    const int statusY = originY + kRows * (keyH + gap) + 8;
    if (hasError_) {
        BitmapFont::drawText(graphics, statusMessage_, originX, statusY, 2, 248, 113, 113);
    } else {
        BitmapFont::drawText(graphics, statusMessage_, originX, statusY, 2, 148, 163, 184);
    }
}

} // namespace retroblast::frontend
