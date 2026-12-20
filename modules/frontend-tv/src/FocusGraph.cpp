#include "retroblast/frontend/FocusGraph.hpp"

#include <cmath>
#include <limits>

namespace retroblast::frontend {

void FocusGraph::clear() {
    nodes_.clear();
    focusedId_.clear();
}

void FocusGraph::addNode(FocusNode node) {
    const bool firstEnabled = focusedId_.empty() && node.enabled;
    nodes_.push_back(std::move(node));
    if (firstEnabled) {
        focusedId_ = nodes_.back().id;
    }
}

bool FocusGraph::setFocusedId(const std::string& id) {
    for (const auto& node : nodes_) {
        if (node.id == id && node.enabled) {
            focusedId_ = id;
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> FocusGraph::focusedIndex() const noexcept {
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (nodes_[i].id == focusedId_) {
            return i;
        }
    }
    return std::nullopt;
}

bool FocusGraph::move(FocusDirection direction) {
    const auto idxOpt = focusedIndex();
    if (!idxOpt.has_value()) {
        for (const auto& node : nodes_) {
            if (node.enabled) {
                focusedId_ = node.id;
                return true;
            }
        }
        return false;
    }

    const FocusNode& current = nodes_[*idxOpt];
    const double curCx = current.x + current.width * 0.5;
    const double curCy = current.y + current.height * 0.5;

    std::optional<std::size_t> bestIdx;
    double bestScore = std::numeric_limits<double>::max();

    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (i == *idxOpt || !nodes_[i].enabled) {
            continue;
        }
        const FocusNode& cand = nodes_[i];
        const double cx = cand.x + cand.width * 0.5;
        const double cy = cand.y + cand.height * 0.5;
        const double dx = cx - curCx;
        const double dy = cy - curCy;

        double primary = 0.0;
        double secondary = 0.0;
        switch (direction) {
        case FocusDirection::Up:
            if (dy >= -1.0) continue;
            primary = -dy;
            secondary = std::fabs(dx);
            break;
        case FocusDirection::Down:
            if (dy <= 1.0) continue;
            primary = dy;
            secondary = std::fabs(dx);
            break;
        case FocusDirection::Left:
            if (dx >= -1.0) continue;
            primary = -dx;
            secondary = std::fabs(dy);
            break;
        case FocusDirection::Right:
            if (dx <= 1.0) continue;
            primary = dx;
            secondary = std::fabs(dy);
            break;
        }

        // Strongly prefer aligned neighbors along the primary travel axis.
        const double score = primary + secondary * 2.5;
        if (score < bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }

    if (bestIdx.has_value()) {
        focusedId_ = nodes_[*bestIdx].id;
        return true;
    }
    return false;
}

} // namespace retroblast::frontend
