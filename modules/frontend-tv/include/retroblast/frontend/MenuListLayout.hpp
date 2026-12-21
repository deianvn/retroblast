#pragma once

#include <algorithm>

namespace retroblast::frontend {

// Keep pagination and rendering on the same row geometry at every display size.
struct MenuListLayout {
    int top;
    int rowHeight;
    int rowGap;
    int visibleRows;

    static MenuListLayout forHeight(int height, int top = 132, int bottomReserve = 88,
        int rowHeight = 60, int rowGap = 8) noexcept {
        return {top, rowHeight, rowGap,
            std::max(1, (height - bottomReserve - top + rowGap) / (rowHeight + rowGap))};
    }

    int rowY(int row) const noexcept { return top + row * (rowHeight + rowGap); }
    int pageStart(int selected) const noexcept { return (selected / visibleRows) * visibleRows; }
};

} // namespace retroblast::frontend
