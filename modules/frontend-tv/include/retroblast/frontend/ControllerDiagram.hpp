#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"

#include <kit2d/core/Graphics.hpp>

#include <optional>

namespace retroblast::frontend {

// Draws the original console controller diagram via kit2d::Graphics and highlights
// the currently active action during Controls review or the guided mapping wizard.
class ControllerDiagram {
public:
    static void drawKeyboard(kit2d::Graphics& graphics, const kit2d::Rect& bounds);
    static void drawController(kit2d::Graphics& graphics, const kit2d::Rect& bounds,
        const adapters::ConsoleAdapter& adapter, std::optional<adapters::ActionId> highlightedAction,
        float tilt = 0);
    static float advanceTilt(float tilt, float seconds, adapters::ConsoleId console,
        std::optional<adapters::ActionId> action);
    static void drawAnalogSticks(kit2d::Graphics& graphics, const kit2d::Rect& bounds,
        unsigned stickCount, std::optional<adapters::ActionId> highlightedAction);
    static void drawNesController(
        kit2d::Graphics& graphics,
        const kit2d::Rect& bounds,
        std::optional<adapters::ActionId> highlightedAction
    );
};

} // namespace retroblast::frontend
