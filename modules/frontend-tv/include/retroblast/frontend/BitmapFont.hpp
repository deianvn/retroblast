#pragma once

#include <kit2d/core/Graphics.hpp>

#include <cstdint>
#include <string_view>
#include <string>

namespace retroblast::frontend {

// Crisp dependency-free 5x7 bitmap font renderer using kit2d::Graphics primitives.
class BitmapFont {
public:
    static constexpr int kTextScale = 4;
    static constexpr int kPromptTextScale = 6;
    static constexpr int kLineHeight = 7 * kTextScale;
    static int measureWidth(std::string_view text, int scale = kTextScale) noexcept;
    static std::string fitText(std::string_view text, int maxWidth, int scale = kTextScale);
    static std::string fitTextSuffix(std::string_view text, int maxWidth);
    static int lineHeight() noexcept { return kLineHeight; }

    static void drawText(
        kit2d::Graphics& graphics,
        std::string_view text,
        int x,
        int y,
        std::uint8_t r,
        std::uint8_t g,
        std::uint8_t b,
        std::uint8_t a = 255,
        int scale = kTextScale
    );

    static void drawParagraph(kit2d::Graphics& graphics, std::string_view text, int x, int y,
        int maxWidth, int maxLines, std::uint8_t r, std::uint8_t g, std::uint8_t b);

    static void drawTextCentered(
        kit2d::Graphics& graphics,
        std::string_view text,
        int centerX,
        int y,
        std::uint8_t r,
        std::uint8_t g,
        std::uint8_t b,
        std::uint8_t a = 255,
        int scale = kTextScale
    );
};

} // namespace retroblast::frontend
