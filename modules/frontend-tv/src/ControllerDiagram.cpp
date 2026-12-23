#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include <kit2d/core/BitmapFont.hpp>
#include <algorithm>
#include <cmath>

namespace retroblast::frontend {
namespace {
using A = adapters::ActionId;
using C = adapters::ConsoleId;
constexpr unsigned ink = 0x18202d, graphite = 0x394456, silver = 0xc5cad3;
constexpr unsigned focus = 0xffcb46, ruby = 0xb42852, violet = 0x5a4aa0;

void ellipse(kit2d::Graphics &g, int x, int y, int rx, int ry) {
    if (ry < 1)
        return;
    for (int row = -ry; row <= ry; ++row) {
        const int half = std::lround(rx * std::sqrt(1.0 - double(row * row) / (ry * ry)));
        g.fillRect({x - half, y + row, half * 2 + 1, 1});
    }
}

// Orthographic projection of a 360 x 180 face. The top edge exposes the
// depth of the case as the front plane rotates away from the viewer.
class Pad {
    kit2d::Graphics &g;
    std::optional<A> active;
    int cx, cy;
    float scale, vertical, depth;

    int x(float u) const { return cx + std::lround((u - 180) * scale); }
    int y(float v) const { return cy + std::lround(((v - 90) * vertical + depth / 2) * scale); }
    void color(unsigned rgb) { g.setColor(rgb >> 16, (rgb >> 8) & 255, rgb & 255, 255); }
    void box(int u, int v, int w, int h, unsigned rgb) {
        color(rgb);
        g.fillRect({x(u), y(v), x(u + w) - x(u), y(v + h) - y(v)});
    }
    void oval(int u, int v, int w, int h, unsigned rgb) {
        color(rgb);
        ellipse(g, x(u), y(v), std::lround(w * scale), std::lround(h * scale * vertical));
    }
    void label(int px, int py, std::string_view text, int size) {
        kit2d::BitmapFont::drawTextCentered(g, text, px, py - 7 * size / 2, size, 255, 255, 255);
    }
    void key(A id, int u, int v, std::string_view text, unsigned rgb = graphite, int r = 15) {
        oval(u, v, r + 2, r + 2, active == id ? focus : ink);
        oval(u, v, r - 1, r - 1, rgb);
        label(x(u), y(v), text, std::clamp(int(r * scale * vertical / 6), 1, 3));
    }
    void pill(A id, int u, int v, std::string_view text) {
        oval(u, v, 20, 10, active == id ? focus : ink);
        oval(u, v, 17, 7, graphite);
        label(x(u), y(v), text, 1);
    }
    void dpad(int u, int v, int step = 19) {
        const int half = step / 2;
        oval(u, v, step * 2, step * 2, 0x8993a3);
        box(u - half, v - half, step, step, ink);
        auto arm = [&](A id, int dx, int dy) {
            box(u + dx * step - half, v + dy * step - half, step, step, active == id ? focus : ink);
            oval(u + dx * step, v + dy * step, 2, 2, 0x788399);
        };
        arm(A::DPadUp, 0, -1);
        arm(A::DPadDown, 0, 1);
        arm(A::DPadLeft, -1, 0);
        arm(A::DPadRight, 1, 0);
    }
    void shoulders(bool dual = false) {
        const int seam = y(33);
        const int rise = std::lround(depth * scale);
        color(0x728094);
        g.fillRect({x(52), seam - rise, x(308) - x(52), rise + 1});
        for (bool right : {false, true}) {
            const int mid = x(right ? 282 : 78);
            auto trigger = [&](A id, int bottom, int height, const char *text) {
                const int half = std::lround(scale * 34);
                color(active == id ? focus : ink);
                g.fillRect({mid - half, bottom - height, 2 * half, height});
                if (height < 9)
                    return;
                color(graphite);
                g.fillRect({mid - half + 3, bottom - height + 3, 2 * half - 6, height - 6});
                label(mid, bottom - height / 2, text, height >= 20 ? 2 : 1);
            };
            const int height = std::lround(17 * scale) + rise / (dual ? 3 : 2);
            trigger(right ? A::R : A::L, seam, height, dual ? (right ? "R1" : "L1") : (right ? "R" : "L"));
            if (dual)
                trigger(right ? A::R2 : A::L2, seam - height - 1, 4 + rise / 2, right ? "R2" : "L2");
        }
    }
    void grips(bool center) {
        for (int i = 0; i < 72; ++i) {
            const int width = 88 - 2 * i / 3;
            box(14, 78 + i, width, 1, silver);
            box(346 - width, 78 + i, width, 1, silver);
            if (center)
                box(138 + i / 4, 78 + i, 84 - 2 * (i / 4), 1, silver);
        }
        oval(36, 150, 22, 24, silver);
        oval(324, 150, 22, 24, silver);
        if (center)
            oval(180, 150, 24, 27, silver);
    }
    void diamond(bool ps) {
        oval(286, 84, 54, 54, 0x8791a1);
        key(A::X, 286, 51, ps ? "" : "X", ps ? ink : 0x3462ae);
        key(A::Y, 253, 84, ps ? "" : "Y", ps ? ink : 0x188169);
        key(A::B, 286, 117, ps ? "" : "B", ps ? ink : 0xb87d15);
        key(A::A, 319, 84, ps ? "" : "A", ps ? ink : ruby);
        if (!ps)
            return;
        color(0x71e4b0);
        g.drawLine(x(286), y(43), x(278), y(58));
        g.drawLine(x(278), y(58), x(294), y(58));
        g.drawLine(x(294), y(58), x(286), y(43));
        color(0xf1a3da);
        g.drawRect({x(246), y(77), x(260) - x(246), y(91) - y(77)});
        color(0x78baff);
        g.drawLine(x(279), y(110), x(293), y(124));
        g.drawLine(x(293), y(110), x(279), y(124));
        oval(319, 84, 9, 9, 0xef7186);
        oval(319, 84, 7, 7, ink);
    }
    void handheld(bool colorModel) {
        const unsigned shell = colorModel ? violet : silver;
        box(121, 3, 118, 149, shell);
        oval(180, 151, 59, 26, shell);
        box(130, 12, 100, 73, ink);
        box(141, 18, 78, 59, colorModel ? 0x92cec8 : 0x9eaf78);
        dpad(148, 114, 12);
        key(A::B, 193, 119, "B", ruby, 10);
        key(A::A, 219, 107, "A", ruby, 10);
        pill(A::Select, 158, 148, "SEL");
        pill(A::Start, 202, 148, "ST");
    }

public:
    Pad(kit2d::Graphics &graphics, kit2d::Rect bounds, std::optional<A> action, float tilt)
        : g(graphics), active(action), cx(bounds.x + bounds.width / 2), cy(bounds.y + bounds.height / 2),
          scale(std::min(bounds.width / 360.f, bounds.height / 180.f)) {
        const float angle = tilt * tilt * (3 - 2 * tilt) * 0.78539816f;
        vertical = std::cos(angle);
        depth = 62 * std::sin(angle);
    }
    void draw(C console) {
        switch (console) {
        case C::Nes:
            box(4, 14, 352, 152, silver);
            box(19, 32, 322, 116, ink);
            for (int v : {39, 54, 69})
                box(126, v, 94, 9, graphite);
            dpad(74, 97);
            pill(A::Select, 150, 110, "SEL");
            pill(A::Start, 196, 110, "ST");
            pill(A::TurboB, 257, 63, "TB");
            pill(A::TurboA, 308, 63, "TA");
            key(A::B, 257, 109, "B", ruby, 20);
            key(A::A, 308, 109, "A", ruby, 20);
            break;
        case C::Genesis:
            oval(180, 76, 165, 64, ink);
            for (int u : {69, 291}) {
                oval(u, 99, 65, 70, ink);
                oval(u, 88, 60, 56, graphite);
            }
            dpad(69, 88, 22);
            pill(A::Select, 151, 40, "MODE");
            pill(A::Start, 178, 85, "START");
            key(A::X, 242, 72, "X", 0x667285, 12);
            key(A::Y, 279, 60, "Y", 0x667285, 12);
            key(A::Z, 316, 54, "Z", 0x667285, 12);
            key(A::A, 249, 112, "A");
            key(A::B, 286, 100, "B");
            key(A::R, 323, 94, "C");
            break;
        case C::N64:
            grips(true);
            box(55, 33, 250, 77, silver);
            oval(62, 78, 55, 46, silver);
            oval(298, 78, 55, 46, silver);
            shoulders();
            dpad(65, 78, 16);
            key(A::Start, 180, 66, "S", ruby, 12);
            pill(A::Z, 180, 134, "Z");
            key(A::B, 226, 70, "B", 0x188169, 13);
            key(A::A, 246, 101, "A", 0x3462ae, 14);
            key(A::CameraUp, 299, 50, "U", 0xbe8c12, 11);
            key(A::CameraDown, 299, 104, "D", 0xbe8c12, 11);
            key(A::CameraLeft, 272, 77, "L", 0xbe8c12, 11);
            key(A::CameraRight, 326, 77, "R", 0xbe8c12, 11);
            break;
        case C::PlayStation:
        case C::Snes: {
            const bool ps = console == C::PlayStation;
            if (ps)
                grips(false);
            box(73, 33, 214, ps ? 78 : 90, silver);
            for (int u : {74, 286})
                oval(u, 89, 67, ps ? 56 : 60, silver);
            shoulders(ps);
            dpad(74, 84);
            pill(A::Select, 156, 91, "SEL");
            pill(A::Start, 204, 91, "ST");
            diamond(ps);
            break;
        }
        case C::Gba:
            oval(180, 89, 176, 71, violet);
            box(74, 26, 212, 126, violet);
            shoulders();
            box(104, 35, 152, 108, ink);
            box(115, 44, 130, 85, 0x92cec8);
            dpad(57, 84, 16);
            key(A::B, 284, 96, "B");
            key(A::A, 322, 76, "A");
            pill(A::Select, 70, 132, "SEL");
            pill(A::Start, 290, 132, "ST");
            break;
        case C::GameBoy:
        case C::GameBoyColor:
            handheld(console == C::GameBoyColor);
            break;
        }
    }
};
} // namespace

void ControllerDiagram::drawKeyboard(kit2d::Graphics& g, const kit2d::Rect& bounds) {
    const int width = std::min(bounds.width, bounds.height * 3);
    const int height = std::max(1, width / 3);
    const int x = bounds.x + (bounds.width - width) / 2;
    const int y = bounds.y + (bounds.height - height) / 2;
    g.setColor(71, 85, 105, 255);
    g.fillRect({x, y, width, height});
    const int unit = std::max(1, width / 16);
    g.setColor(203, 213, 225, 255);
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 12; ++column)
            g.fillRect({x + unit + column * (width - 2 * unit) / 12,
                        y + unit / 2 + row * height / 4,
                        std::max(1, (width - 2 * unit) / 12 - 2), std::max(1, height / 4 - 2)});
    g.fillRect({x + width / 4, y + height * 3 / 4, width / 2, std::max(1, height / 5)});
}

float ControllerDiagram::advanceTilt(float tilt, float seconds, C console, std::optional<A> action) {
    const bool shoulders =
        console == C::Snes || console == C::N64 || console == C::PlayStation || console == C::Gba;
    const bool trigger = action == A::L || action == A::R || action == A::L2 || action == A::R2;
    return std::clamp(tilt + seconds * (shoulders && trigger ? 4.f : -4.f), 0.f, 1.f);
}

void ControllerDiagram::drawController(kit2d::Graphics &g, const kit2d::Rect &bounds,
                                       const adapters::ConsoleAdapter &adapter, std::optional<A> highlighted,
                                       float tilt) {
    Pad(g, bounds, highlighted, tilt).draw(adapter.profile().id);
}

void ControllerDiagram::drawNesController(kit2d::Graphics &g, const kit2d::Rect &bounds,
                                          std::optional<A> highlighted) {
    Pad(g, bounds, highlighted, 0).draw(C::Nes);
}

void ControllerDiagram::drawAnalogSticks(kit2d::Graphics &g, const kit2d::Rect &bounds, unsigned stickCount,
                                         std::optional<A> highlighted) {
    stickCount = std::clamp(stickCount, 1u, 2u);
    const int radius = std::min(bounds.height / 3, stickCount == 2 ? bounds.width / 7 : bounds.width / 5);
    const int cy = bounds.y + bounds.height / 2 - 12;
    for (unsigned stick = 0; stick < stickCount; ++stick) {
        const int cx = bounds.x + bounds.width * (stickCount == 1 ? 2 : (stick == 0 ? 1 : 3)) / 4;
        const A first = stick == 0 ? A::AnalogUp : A::RightAnalogUp;
        const auto value = highlighted ? static_cast<int>(*highlighted) - static_cast<int>(first) : -1;
        g.setColor(214, 212, 204, 255);
        ellipse(g, cx, cy, radius, radius);
        g.setColor(49, 60, 78, 255);
        ellipse(g, cx, cy, radius - 5, radius - 5);
        g.setColor(105, 116, 135, 255);
        ellipse(g, cx, cy, radius / 2, radius / 2);
        if (value >= 0 && value < 4) {
            const int dx = value == 2 ? -1 : value == 3 ? 1 : 0;
            const int dy = value == 0 ? -1 : value == 1 ? 1 : 0;
            const int tipX = cx + dx * (radius - 6), tipY = cy + dy * (radius - 6);
            g.setColor(245, 196, 81, 255);
            for (int line = -2; line <= 2; ++line)
                g.drawLine(cx + (dy ? line : 0), cy + (dx ? line : 0), tipX + (dy ? line : 0),
                           tipY + (dx ? line : 0));
            const int tailX = tipX - dx * 14, tailY = tipY - dy * 14;
            g.drawLine(tipX, tipY, tailX + dy * 10, tailY + dx * 10);
            g.drawLine(tipX, tipY, tailX - dy * 10, tailY - dx * 10);
        }
        BitmapFont::drawTextCentered(g,
                                     stickCount == 1 ? "STICK"
                                     : stick == 0    ? "LEFT"
                                                     : "RIGHT",
                                     cx, cy + radius + 8, 225, 232, 240);
    }
}
} // namespace retroblast::frontend
