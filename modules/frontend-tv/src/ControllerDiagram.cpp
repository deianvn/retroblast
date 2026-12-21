#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include <algorithm>
#include <cmath>

namespace retroblast::frontend {
namespace {

void drawHighlightBorder(kit2d::Graphics& g, const kit2d::Rect& r, int thickness) {
    g.setColor(245, 196, 81, 255); // Warm gold focus highlight matching Page 3 mockup
    for (int t = 0; t < thickness; ++t) {
        g.drawRect({ r.x - t, r.y - t, r.width + t * 2, r.height + t * 2 });
    }
}

} // namespace

void ControllerDiagram::drawController(kit2d::Graphics& g, const kit2d::Rect& bounds,
    const adapters::ConsoleAdapter& adapter, std::optional<adapters::ActionId> highlighted) {
    if (adapter.profile().id == adapters::ConsoleId::Nes) {
        drawNesController(g, bounds, highlighted);
        return;
    }
    using A = adapters::ActionId;
    const int x = bounds.x, y = bounds.y, w = bounds.width, h = bounds.height;
    const auto console = adapter.profile().id;
    g.setColor(214, 212, 204, 255);
    g.fillRect({x, y + h / 8, w, h * 3 / 4});
    g.setColor(39, 43, 49, 255);
    g.fillRect({x + 8, y + h / 8 + 8, w - 16, h * 3 / 4 - 16});
    auto key = [&](A id, const kit2d::Rect& rect, const std::string& label, bool gold = false) {
        g.setColor(gold ? 190 : 105, gold ? 154 : 116, gold ? 52 : 135, 255);
        g.fillRect(rect);
        const bool psFace = console == adapters::ConsoleId::PlayStation &&
            (id == A::A || id == A::B || id == A::X || id == A::Y);
        if (psFace) {
            const int mx = rect.x + rect.width / 2, my = rect.y + rect.height / 2;
            const int r = rect.width / 3;
            g.setColor(id == A::X ? 90 : 230, id == A::X ? 220 : 160, id == A::X ? 160 : 210, 255);
            if (id == A::Y) g.drawRect({mx-r,my-r,r*2,r*2});
            else if (id == A::B) { g.drawLine(mx-r,my-r,mx+r,my+r); g.drawLine(mx-r,my+r,mx+r,my-r); }
            else if (id == A::X) { g.drawLine(mx,my-r,mx-r,my+r); g.drawLine(mx-r,my+r,mx+r,my+r); g.drawLine(mx+r,my+r,mx,my-r); }
            else for (int i = 0; i < 32; ++i) {
                const double a = i * 6.283185307 / 32, b = (i+1) * 6.283185307 / 32;
                g.drawLine(mx + static_cast<int>(r*std::cos(a)), my + static_cast<int>(r*std::sin(a)),
                    mx + static_cast<int>(r*std::cos(b)), my + static_cast<int>(r*std::sin(b)));
            }
        } else BitmapFont::drawTextCentered(g, label, rect.x + rect.width / 2,
            rect.y + (rect.height - BitmapFont::kLineHeight) / 2, 241, 245, 249);
        if (highlighted == id) drawHighlightBorder(g, rect, 3);
    };
    const int arm = std::clamp(h / 6, 18, 30);
    const int cx = x + w / 6, cy = y + h / 2;
    g.setColor(18, 20, 24, 255);
    g.fillRect({cx - arm / 2, cy - arm * 3 / 2, arm, arm * 3});
    g.fillRect({cx - arm * 3 / 2, cy - arm / 2, arm * 3, arm});
    const A directions[] {A::DPadUp, A::DPadDown, A::DPadLeft, A::DPadRight};
    const kit2d::Rect parts[] {{cx-arm/2,cy-arm*3/2,arm,arm}, {cx-arm/2,cy+arm/2,arm,arm},
        {cx-arm*3/2,cy-arm/2,arm,arm}, {cx+arm/2,cy-arm/2,arm,arm}};
    for (int i = 0; i < 4; ++i) if (highlighted == directions[i]) drawHighlightBorder(g, parts[i], 3);
    const int button = std::clamp(h / 4, 30, 42);
    const int faceX = x + w * 4 / 5, faceY = y + h / 2;
    if (console == adapters::ConsoleId::Genesis) {
        for (int i = 0; i < 3; ++i) {
            key(i == 0 ? A::X : i == 1 ? A::Y : A::Z,
                {x + w * 3 / 5 + i * (button + 6), faceY - button - 4, button, button}, std::string(1, "XYZ"[i]));
            key(i == 0 ? A::A : i == 1 ? A::B : A::R,
                {x + w * 3 / 5 + i * (button + 6), faceY + 4, button, button}, std::string(1, "ABC"[i]));
        }
    } else if (console == adapters::ConsoleId::N64) {
        key(A::B, {x+w/2, faceY-button, button, button}, "B");
        key(A::A, {x+w/2+button+4, faceY+4, button, button}, "A");
        const int small = std::max(22, button - 8);
        key(A::CameraUp, {faceX, faceY-small-5, small, small}, "U", true);
        key(A::CameraDown, {faceX, faceY+5, small, small}, "D", true);
        key(A::CameraLeft, {faceX-small-4, faceY-small/2, small, small}, "L", true);
        key(A::CameraRight, {faceX+small+4, faceY-small/2, small, small}, "R", true);
    } else if (console == adapters::ConsoleId::PlayStation || console == adapters::ConsoleId::Snes) {
        const bool ps = console == adapters::ConsoleId::PlayStation;
        key(A::X, {faceX-button/2,faceY-button-10,button,button}, ps ? "T" : "X");
        key(A::B, {faceX-button/2,faceY+10,button,button}, ps ? "+" : "B");
        key(A::Y, {faceX-button-10,faceY-button/2,button,button}, ps ? "S" : "Y");
        key(A::A, {faceX+10,faceY-button/2,button,button}, ps ? "O" : "A");
    } else {
        key(A::B, {faceX-button-8,faceY,button,button}, "B");
        key(A::A, {faceX+4,faceY-button/2,button,button}, "A");
    }
    if (console != adapters::ConsoleId::N64)
        key(A::Select, {x+w/3-14,y+h*2/3,52,30}, console == adapters::ConsoleId::Genesis ? "M" : "SE");
    key(A::Start, {x+w/2-12,y+h*2/3,52,30}, "ST");
    if (console == adapters::ConsoleId::N64) key(A::Z, {x+w/3-14,y+h*2/3,52,30}, "Z");
    if (console == adapters::ConsoleId::PlayStation) {
        key(A::L2, {x+4,y,65,30}, "L2"); key(A::R2, {x+w-69,y,65,30}, "R2");
        key(A::L, {x+76,y,65,30}, "L1"); key(A::R, {x+w-141,y,65,30}, "R1");
    } else if (adapter.retroPadIdForAction(A::L) >= 0 && console != adapters::ConsoleId::Genesis) {
        key(A::L, {x+4,y,65,30}, "L"); key(A::R, {x+w-69,y,65,30}, "R");
    }
}

namespace {
void disk(kit2d::Graphics& g, int x, int y, int radius) {
    for (int dy = -radius; dy <= radius; ++dy) {
        const int half = static_cast<int>(std::sqrt(radius * radius - dy * dy));
        g.fillRect({x-half, y+dy, half*2+1, 1});
    }
}
}

void ControllerDiagram::drawAnalogSticks(kit2d::Graphics& g, const kit2d::Rect& bounds,
    unsigned stickCount, std::optional<adapters::ActionId> highlighted) {
    using A = adapters::ActionId;
    stickCount = std::clamp(stickCount, 1u, 2u);
    const int radius = std::min(bounds.height / 3, stickCount == 2 ? bounds.width / 7 : bounds.width / 5);
    const int cy = bounds.y + bounds.height / 2 - 12;
    for (unsigned stick = 0; stick < stickCount; ++stick) {
        const int cx = bounds.x + bounds.width * (stickCount == 1 ? 2 : (stick == 0 ? 1 : 3)) / 4;
        const A first = stick == 0 ? A::AnalogUp : A::RightAnalogUp;
        const auto value = highlighted ? static_cast<int>(*highlighted) - static_cast<int>(first) : -1;
        const bool click = highlighted == (stick == 0 ? A::L3 : A::R3);
        g.setColor(214, 212, 204, 255); disk(g, cx, cy, radius);
        g.setColor(49, 60, 78, 255); disk(g, cx, cy, radius - 5);
        g.setColor(105, 116, 135, 255); disk(g, cx, cy, radius / 2);
        if (click) { g.setColor(245, 196, 81, 255); disk(g, cx, cy, radius / 2); }
        if (value >= 0 && value < 4) {
            const int dx = value == 2 ? -1 : value == 3 ? 1 : 0;
            const int dy = value == 0 ? -1 : value == 1 ? 1 : 0;
            const int tipX = cx + dx * (radius - 6), tipY = cy + dy * (radius - 6);
            g.setColor(245, 196, 81, 255);
            for (int line = -2; line <= 2; ++line)
                g.drawLine(cx + (dy ? line : 0), cy + (dx ? line : 0), tipX + (dy ? line : 0), tipY + (dx ? line : 0));
            const int tailX = tipX - dx * 14, tailY = tipY - dy * 14;
            g.drawLine(tipX, tipY, tailX + dy * 10, tailY + dx * 10);
            g.drawLine(tipX, tipY, tailX - dy * 10, tailY - dx * 10);
        }
        BitmapFont::drawTextCentered(g, stickCount == 1 ? "STICK" : stick == 0 ? "LEFT" : "RIGHT", cx, cy + radius + 8, 225, 232, 240);
    }
}

void ControllerDiagram::drawNesController(
    kit2d::Graphics& graphics,
    const kit2d::Rect& bounds,
    std::optional<adapters::ActionId> highlightedAction
) {
    const int x = bounds.x;
    const int y = bounds.y;
    const int w = bounds.width;
    const int h = bounds.height;

    // Outer light-gray NES shell
    graphics.setColor(214, 212, 204, 255);
    graphics.fillRect({ x, y, w, h });

    // Inner dark faceplate
    const int padX = w / 20;
    const int padY = h / 8;
    const kit2d::Rect plate { x + padX, y + padY, w - padX * 2, h - padY * 2 };
    graphics.setColor(39, 43, 49, 255);
    graphics.fillRect(plate);

    // Classic horizontal gray center stripes
    const int stripeX = plate.x + (plate.width * 34) / 100;
    const int stripeW = (plate.width * 24) / 100;
    graphics.setColor(115, 120, 128, 255);
    for (int i = 0; i < 3; ++i) {
        graphics.fillRect({ stripeX, plate.y + 10 + i * 16, stripeW, 10 });
    }

    // D-Pad geometry
    const int dpadCx = plate.x + (plate.width * 17) / 100;
    const int dpadCy = plate.y + (plate.height * 54) / 100;
    const int arm = std::max(14, h / 8);

    const kit2d::Rect upRect { dpadCx - arm / 2, dpadCy - arm - arm / 2, arm, arm };
    const kit2d::Rect downRect { dpadCx - arm / 2, dpadCy + arm / 2, arm, arm };
    const kit2d::Rect leftRect { dpadCx - arm - arm / 2, dpadCy - arm / 2, arm, arm };
    const kit2d::Rect rightRect { dpadCx + arm / 2, dpadCy - arm / 2, arm, arm };
    const kit2d::Rect centerRect { dpadCx - arm / 2, dpadCy - arm / 2, arm, arm };

    graphics.setColor(18, 20, 24, 255);
    graphics.fillRect(upRect);
    graphics.fillRect(downRect);
    graphics.fillRect(leftRect);
    graphics.fillRect(rightRect);
    graphics.fillRect(centerRect);

    // Select & Start pills
    const int pillW = std::min(std::max(28, w / 11), (stripeW - 24) / 2);
    const int pillH = std::max(12, h / 13);
    const int pillY = plate.y + (plate.height * 66) / 100;
    const kit2d::Rect selectRect { stripeX + 8, pillY, pillW, pillH };
    const kit2d::Rect startRect { stripeX + stripeW - pillW - 8, pillY, pillW, pillH };

    graphics.setColor(132, 138, 146, 255);
    graphics.fillRect(selectRect);
    graphics.fillRect(startRect);

    // B & A crimson action buttons
    const int btnSize = std::max(28, h / 4);
    const int btnY = plate.y + (plate.height * 52) / 100;
    const kit2d::Rect bRect { plate.x + (plate.width * 65) / 100, btnY, btnSize, btnSize };
    const kit2d::Rect aRect { plate.x + (plate.width * 80) / 100, btnY, btnSize, btnSize };

    // Light plastic bezels around B & A
    graphics.setColor(214, 212, 204, 255);
    graphics.fillRect({ bRect.x - 6, bRect.y - 6, bRect.width + 12, bRect.height + 12 });
    graphics.fillRect({ aRect.x - 6, aRect.y - 6, aRect.width + 12, aRect.height + 12 });

    graphics.setColor(186, 44, 52, 255);
    graphics.fillRect(bRect);
    graphics.fillRect(aRect);

    BitmapFont::drawTextCentered(graphics, "B", bRect.x + bRect.width / 2, bRect.y + bRect.height + 10, 225, 232, 240);
    BitmapFont::drawTextCentered(graphics, "A", aRect.x + aRect.width / 2, aRect.y + aRect.height + 10, 225, 232, 240);

    // Turbo B & Turbo A auxiliary badges above B & A
    const int turboH = std::max(36, h / 9);
    const kit2d::Rect turboBRect { bRect.x - 4, plate.y + (plate.height * 22) / 100, bRect.width + 8, turboH };
    const kit2d::Rect turboARect { aRect.x - 4, plate.y + (plate.height * 22) / 100, aRect.width + 8, turboH };
    graphics.setColor(49, 73, 98, 255);
    graphics.fillRect(turboBRect);
    graphics.fillRect(turboARect);
    BitmapFont::drawTextCentered(graphics, "TB", turboBRect.x + turboBRect.width / 2, turboBRect.y + 4, 180, 210, 230);
    BitmapFont::drawTextCentered(graphics, "TA", turboARect.x + turboARect.width / 2, turboARect.y + 4, 180, 210, 230);

    if (!highlightedAction.has_value()) {
        return;
    }

    switch (*highlightedAction) {
    case adapters::ActionId::DPadUp: drawHighlightBorder(graphics, upRect, 4); break;
    case adapters::ActionId::DPadDown: drawHighlightBorder(graphics, downRect, 4); break;
    case adapters::ActionId::DPadLeft: drawHighlightBorder(graphics, leftRect, 4); break;
    case adapters::ActionId::DPadRight: drawHighlightBorder(graphics, rightRect, 4); break;
    case adapters::ActionId::Select: drawHighlightBorder(graphics, selectRect, 4); break;
    case adapters::ActionId::Start: drawHighlightBorder(graphics, startRect, 4); break;
    case adapters::ActionId::B: drawHighlightBorder(graphics, bRect, 5); break;
    case adapters::ActionId::A: drawHighlightBorder(graphics, aRect, 5); break;
    case adapters::ActionId::TurboB: drawHighlightBorder(graphics, turboBRect, 4); break;
    case adapters::ActionId::TurboA: drawHighlightBorder(graphics, turboARect, 4); break;
    default: break;
    }
}

} // namespace retroblast::frontend
