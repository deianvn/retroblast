#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace retroblast::frontend {

enum class FocusDirection {
    Up,
    Down,
    Left,
    Right,
};

struct FocusNode {
    std::string id;
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
    bool enabled { true };
};

// Directional 2D TV focus navigation graph usable from both gamepads and TV remotes.
class FocusGraph {
public:
    void clear();
    void addNode(FocusNode node);
    bool setFocusedId(const std::string& id);
    const std::string& focusedId() const noexcept { return focusedId_; }
    std::optional<std::size_t> focusedIndex() const noexcept;

    bool move(FocusDirection direction);
    const std::vector<FocusNode>& nodes() const noexcept { return nodes_; }

private:
    std::vector<FocusNode> nodes_;
    std::string focusedId_;
};

} // namespace retroblast::frontend
