#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace retroblast::frontend {
void TvFrontendApp::resumeGameplay() {
    inputRouter_.suppressPauseUntilReleased();
    setRootScreen(TvScreen::Playing);
    emulationHost_.resume();
    platform_.setAudioPaused(false);
}

void TvFrontendApp::openLoadHistory() {
    if (!activeGame_) return;
    loadEntries_ = saveManager_->listSaveStateSlots(selectedConsole_, activeGame_->identity.gameId);
    loadSelectionIndex_ = 0;
    pushScreen(TvScreen::LoadHistory);
}

void TvFrontendApp::handleLoadHistoryInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    if (loadEntries_.empty()) return;
    const int count = static_cast<int>(loadEntries_.size());
    const auto size = platform_.outputSize();
    const auto layout = MenuListLayout::forHeight(size.y > 0 ? size.y : 720);
    if (ev.command == UiCommand::Up) loadSelectionIndex_ = (loadSelectionIndex_ + count - 1) % count;
    if (ev.command == UiCommand::Down) loadSelectionIndex_ = (loadSelectionIndex_ + 1) % count;
    if (ev.command == UiCommand::Left) loadSelectionIndex_ = std::max(0, loadSelectionIndex_ - layout.visibleRows);
    if (ev.command == UiCommand::Right && layout.pageStart(loadSelectionIndex_) + layout.visibleRows < count) {
        loadSelectionIndex_ = std::min(count - 1, loadSelectionIndex_ + layout.visibleRows);
    }
    if (ev.command == UiCommand::Select) {
        const auto id = loadEntries_[static_cast<std::size_t>(loadSelectionIndex_)].slotIndex;
        if (loadQuickStateSlot(id)) {
            statusBanner_ = "LOADED SAVE " + std::to_string(id + 1) + " - PREVIOUS SESSION SAVED AS A NEW ENTRY";
            resumeGameplay();
        } else if (activeGame_) {
            loadEntries_ = saveManager_->listSaveStateSlots(selectedConsole_, activeGame_->identity.gameId);
            loadSelectionIndex_ = std::clamp(loadSelectionIndex_, 0, std::max(0, static_cast<int>(loadEntries_.size()) - 1));
        }
    }
}

void TvFrontendApp::renderLoadHistory(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "LOAD / SAVE HISTORY", 64, 42, 241, 245, 249);
    BitmapFont::drawText(g, "NEWEST FIRST / LOAD CREATES A CHECKPOINT", 64, 88, 148, 163, 184);
    if (loadEntries_.empty()) {
        BitmapFont::drawTextCentered(g, "NO SAVES YET", w / 2, h / 2, 148, 163, 184);
    } else {
        const auto layout = MenuListLayout::forHeight(h);
        const int first = layout.pageStart(loadSelectionIndex_);
        for (int i = first; i < std::min(static_cast<int>(loadEntries_.size()), first + layout.visibleRows); ++i) {
            const auto& save = loadEntries_[static_cast<std::size_t>(i)];
            const int y = layout.rowY(i - first);
            const bool focus = i == loadSelectionIndex_;
            g.setColor(focus ? 22 : 27, focus ? 90 : 45, focus ? 96 : 66, 255);
            g.fillRect({64, y, w - 128, layout.rowHeight});
            g.setColor(focus ? 45 : 49, focus ? 212 : 73, focus ? 191 : 98, 255);
            g.drawRect({64, y, w - 128, layout.rowHeight});
            const std::time_t time = static_cast<std::time_t>(save.timestampUnix);
            std::ostringstream label;
            label << (i == 0 ? "LATEST  /  " : "SAVE  /  ");
            if (const auto* local = std::localtime(&time)) label << std::put_time(local, "%Y-%m-%d %H:%M:%S");
            label << "  /  ENTRY " << save.slotIndex + 1;
            BitmapFont::drawText(g, label.str(), 86, y + 15, 241, 245, 249);
        }
    }
    BitmapFont::drawText(g, "UP/DOWN: SAVE  LEFT/RIGHT: PAGE  OK: LOAD", 64, h - 82, 148, 163, 184);
}
} // namespace retroblast::frontend
