#pragma once

#include "retroblast/adapters/Types.hpp"

#include <kit2d/core/Graphics.hpp>

#include <optional>

namespace retroblast::frontend {

// Draws the original console controller diagram via kit2d::Graphics and highlights
// the currently active action during Controls review or the guided mapping wizard.
class ControllerDiagram {
public:
    static void drawNesController(
        kit2d::Graphics& graphics,
        const kit2d::Rect& bounds,
        std::optional<adapters::ActionId> highlightedAction
    );
};

} // namespace retroblast::frontend
