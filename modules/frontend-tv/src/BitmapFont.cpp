#include "retroblast/frontend/BitmapFont.hpp"

#include <kit2d/core/BitmapFont.hpp>
#include <algorithm>

namespace retroblast::frontend {

int BitmapFont::measureWidth(std::string_view text) noexcept {
    return kit2d::BitmapFont::measureWidth(text, kTextScale);
}

std::string BitmapFont::fitText(std::string_view text, int maxWidth) {
    if (maxWidth <= 0) return {};
    if (measureWidth(text) <= maxWidth) return std::string(text);
    const auto count = static_cast<std::size_t>((maxWidth + kTextScale) / (6 * kTextScale));
    if (count < 3) return std::string(count, '.');
    return kit2d::truncateUtf8(text, count);
}

void BitmapFont::drawText(
    kit2d::Graphics& graphics,
    std::string_view text,
    int x,
    int y,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b,
    std::uint8_t a
) {
    const auto fitted = fitText(text, graphics.getOutputSize().x - x - 24);
    kit2d::BitmapFont::drawText(graphics, fitted, x, y, kTextScale, r, g, b, a);
}

void BitmapFont::drawParagraph(kit2d::Graphics& graphics, std::string_view text, int x, int y,
    int maxWidth, int maxLines, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const int maxChars = (maxWidth + kTextScale) / (6 * kTextScale);
    if (maxChars <= 0) return;
    for (int line = 0; line < maxLines && !text.empty(); ++line) {
        if (line + 1 == maxLines || measureWidth(text) <= maxWidth) {
            drawText(graphics, fitText(text, maxWidth), x, y, r, g, b);
            break;
        }
        std::size_t end = 0;
        for (int i = 0; i < maxChars && end < text.size(); ++i) kit2d::decodeNextUtf8(text, end);
        const auto space = text.substr(0, end).find_last_of(" ");
        if (space != std::string_view::npos && space > 0) end = space;
        drawText(graphics, text.substr(0, end), x, y, r, g, b);
        text.remove_prefix(end);
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        y += kLineHeight + 8;
    }
}

void BitmapFont::drawTextCentered(
    kit2d::Graphics& graphics,
    std::string_view text,
    int centerX,
    int y,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b,
    std::uint8_t a
) {
    const auto size = graphics.getOutputSize();
    const auto fitted = fitText(text, 2 * std::max(0, std::min(centerX - 24, size.x - 24 - centerX)));
    const int width = measureWidth(fitted);
    drawText(graphics, fitted, centerX - width / 2, y, r, g, b, a);
}

} // namespace retroblast::frontend
