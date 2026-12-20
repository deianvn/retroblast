#include "retroblast/frontend/ControllerDiagram.hpp"
#include "retroblast/frontend/BitmapFont.hpp"

namespace retroblast::frontend {
namespace {

void drawHighlightBorder(kit2d::Graphics& g, const kit2d::Rect& r, int thickness) {
    g.setColor(245, 196, 81, 255); // Warm gold focus highlight matching Page 3 mockup
    for (int t = 0; t < thickness; ++t) {
        g.drawRect({ r.x - t, r.y - t, r.width + t * 2, r.height + t * 2 });
    }
}

} // namespace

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
    const int pillW = std::max(28, w / 11);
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

    BitmapFont::drawTextCentered(graphics, "B", bRect.x + bRect.width / 2, bRect.y + bRect.height + 10, 2, 225, 232, 240);
    BitmapFont::drawTextCentered(graphics, "A", aRect.x + aRect.width / 2, aRect.y + aRect.height + 10, 2, 225, 232, 240);

    // Turbo B & Turbo A auxiliary badges above B & A
    const int turboH = std::max(18, h / 9);
    const kit2d::Rect turboBRect { bRect.x - 4, plate.y + (plate.height * 22) / 100, bRect.width + 8, turboH };
    const kit2d::Rect turboARect { aRect.x - 4, plate.y + (plate.height * 22) / 100, aRect.width + 8, turboH };
    graphics.setColor(49, 73, 98, 255);
    graphics.fillRect(turboBRect);
    graphics.fillRect(turboARect);
    BitmapFont::drawTextCentered(graphics, "TB", turboBRect.x + turboBRect.width / 2, turboBRect.y + 4, 2, 180, 210, 230);
    BitmapFont::drawTextCentered(graphics, "TA", turboARect.x + turboARect.width / 2, turboARect.y + 4, 2, 180, 210, 230);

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
