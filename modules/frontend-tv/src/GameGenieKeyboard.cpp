#include "retroblast/frontend/GameGenieKeyboard.hpp"
#include "retroblast/frontend/BitmapFont.hpp"

#include <algorithm>
#include <cctype>

namespace retroblast::frontend {
GameGenieKeyboard::GameGenieKeyboard() = default;

void GameGenieKeyboard::configure(adapters::CheatKeyboardSpec spec) {
    spec_ = std::move(spec);
    row_ = col_ = 0;
    clearInput();
}

void GameGenieKeyboard::typeCharacter(char ch) {
    if (spec_.uppercaseOnly) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    const auto maxLength = spec_.validLengths.empty() ? 256 : *std::max_element(spec_.validLengths.begin(), spec_.validLengths.end());
    if (spec_.allowedCharacters.find(ch) != std::string::npos && buffer_.size() < maxLength) {
        buffer_.push_back(ch);
        hasError_ = false;
    }
}

void GameGenieKeyboard::moveUp() {
    row_ = (row_ + rowCount() - 1) % rowCount();
}

void GameGenieKeyboard::moveDown() {
    row_ = (row_ + 1) % rowCount();
}

void GameGenieKeyboard::moveLeft() {
    col_ = (col_ + kCols - 1) % kCols;
}

void GameGenieKeyboard::moveRight() {
    col_ = (col_ + 1) % kCols;
}

bool GameGenieKeyboard::activate(const adapters::ConsoleAdapter& adapter, std::string& outSubmittedCode) {
    if (col_ < 8) {
        const auto index = static_cast<std::size_t>(row_ * 8 + col_);
        if (index < spec_.allowedCharacters.size()) typeCharacter(spec_.allowedCharacters[index]);
        return false;
    }

    if (row_ == 0) {
        backspace();
        return false;
    }

    if (row_ != 1) return false;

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
    statusMessage_ = spec_.formatName + " / Allowed: " + spec_.allowedCharacters;
}

void GameGenieKeyboard::render(kit2d::Graphics& graphics, int originX, int originY, int width) const {
    const int gap = 10;
    const int actionW = 220;
    const int keyAreaW = width - actionW - gap;
    const int keyW = (keyAreaW - gap * 7) / 8;
    const int keyH = 48;

    BitmapFont::drawText(graphics, "ADD " + spec_.formatName + " CODE", originX, originY - 42, 226, 232, 240);
    const std::string displayCode = buffer_.empty() ? "______" : buffer_;
    BitmapFont::drawText(graphics, BitmapFont::fitText(displayCode, 210), originX + width - 210, originY - 42, 45, 212, 191);

    for (int r = 0; r < rowCount(); ++r) {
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
                const auto index = static_cast<std::size_t>(r * 8 + c);
                if (index < spec_.allowedCharacters.size()) label = spec_.allowedCharacters[index] == ' ' ? "_" : std::string(1, spec_.allowedCharacters[index]);
            } else {
                label = r == 0 ? "DELETE" : r == 1 ? "ADD CODE" : "";
            }
            BitmapFont::drawTextCentered(
                graphics,
                label,
                kx + kw / 2,
                ky + (keyH - BitmapFont::kLineHeight) / 2,
                241,
                245,
                249
            );
        }
    }

    const int statusY = originY + rowCount() * (keyH + gap) + 8;
    if (hasError_) {
        BitmapFont::drawText(graphics, statusMessage_, originX, statusY, 248, 113, 113);
    } else {
        BitmapFont::drawText(graphics, statusMessage_, originX, statusY, 148, 163, 184);
    }
}

} // namespace retroblast::frontend
