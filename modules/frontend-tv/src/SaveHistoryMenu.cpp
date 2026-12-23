#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/frontend/MenuListLayout.hpp"
#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace retroblast::frontend {
namespace {
std::string savedAt(const storage::SaveStateSlotMetadata& entry) {
    const auto time = static_cast<std::time_t>(entry.timestampUnix);
    std::ostringstream result;
    if (const auto* local = std::localtime(&time)) result << std::put_time(local, "%Y-%m-%d %H:%M:%S");
    return result.str();
}
std::string defaultName(const storage::SaveStateSlotMetadata& entry) {
    return "Save " + std::to_string(entry.slotIndex + 1) + " - " + savedAt(entry);
}
void card(kit2d::Graphics& g, kit2d::Rect rect, bool focus) {
    g.setColor(focus ? 22 : 27, focus ? 90 : 45, focus ? 96 : 66, 255); g.fillRect(rect);
    g.setColor(focus ? 45 : 49, focus ? 212 : 73, focus ? 191 : 98, 255); g.drawRect(rect);
}
std::vector<std::vector<std::string>> nameKeys(bool uppercase) {
    std::vector<std::vector<std::string>> rows {{"Level Start", "Before Boss", "Checkpoint"}, {"Secret Area", "Clean Run", "Use Default"}};
    for (const auto& text : kitfs::ui::BrowserController::oskRows(uppercase)) {
        std::vector<std::string> keys;
        for (const char ch : text) keys.emplace_back(1, ch);
        rows.push_back(std::move(keys));
    }
    rows.push_back({"SHIFT", "SPACE", "BACKSPACE", "SAVE"});
    return rows;
}
}

void TvFrontendApp::resumeGameplay() {
    inputRouter_.suppressPauseUntilReleased();
    setRootScreen(TvScreen::Playing);
    emulationHost_.resume();
    platform_.setAudioPaused(false);
}

void TvFrontendApp::refreshLoadHistory() {
    if (!activeGame_) return;
    const auto focusedId = [](const auto& entries, int index) -> std::optional<int> {
        return index >= 0 && index < static_cast<int>(entries.size()) ? std::optional<int>{entries[static_cast<std::size_t>(index)].slotIndex} : std::nullopt;
    };
    const auto recentFocus = focusedId(loadEntries_, loadSelectionIndex_);
    const auto archiveFocus = focusedId(archivedEntries_, archiveSelectionIndex_);
    loadEntries_ = savesForCore(activeCoreId_).listSaveStateSlots(selectedConsole_, activeGame_->identity.gameId);
    std::string error;
    archivedEntries_ = savesForCore(activeCoreId_).listArchivedSaveStates(selectedConsole_, activeGame_->identity.gameId, &error);
    if (!error.empty()) statusBanner_ = error;
    if (selectedConsole_ == adapters::ConsoleId::PlayStation || selectedConsole_ == adapters::ConsoleId::N64) {
        const auto incompatible = [&](const auto& entry) { return entry.coreId != activeCoreId_; };
        std::erase_if(loadEntries_, incompatible); std::erase_if(archivedEntries_, incompatible);
    }
    const auto restoreFocus = [](const auto& entries, const auto& id, int& selection) {
        if (!id) return;
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.slotIndex == *id; });
        if (found != entries.end()) selection = static_cast<int>(found - entries.begin());
    };
    restoreFocus(loadEntries_, recentFocus, loadSelectionIndex_);
    restoreFocus(archivedEntries_, archiveFocus, archiveSelectionIndex_);
    loadSelectionIndex_ = std::clamp(loadSelectionIndex_, 0, std::max(0, static_cast<int>(loadEntries_.size()) - 1));
    archiveSelectionIndex_ = std::clamp(archiveSelectionIndex_, 0, std::max(0, static_cast<int>(archivedEntries_.size()) - 1));
    if (archivedEntries_.empty()) loadArchivePane_ = false;
}

void TvFrontendApp::openLoadHistory() {
    if (!activeGame_) return;
    loadSelectionIndex_ = archiveSelectionIndex_ = 0;
    loadArchivePane_ = false;
    loadEntries_.clear(); archivedEntries_.clear();
    refreshLoadHistory();
    pushScreen(TvScreen::LoadHistory);
}

void TvFrontendApp::loadHistoryEntry(const storage::SaveStateSlotMetadata& entry, bool archived, bool versionApproved) {
    if (archived && !versionApproved && !entry.coreVersion.empty() && entry.coreVersion != emulationHost_.coreVersion()) {
        saveDialog_ = {};
        saveDialog_.mode = SaveDialogState::Mode::VersionWarning;
        saveDialog_.entry = entry;
        saveDialog_.archived = true;
        menuNavigationRepeat_.reset();
        return;
    }
    // Keep an independent metadata copy: resuming closes any version-warning dialog.
    const auto label = archived ? entry.archiveName : "SAVE " + std::to_string(entry.slotIndex + 1);
    if (loadQuickStateSlot(entry.slotIndex)) {
        statusBanner_ = "LOADED " + label + " / PREVIOUS PROGRESS SAVED TO RECENT";
        resumeGameplay();
    } else refreshLoadHistory();
}

void TvFrontendApp::handleLoadHistoryInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    if (ev.command == UiCommand::Back) { popScreen(); return; }
    if (ev.command == UiCommand::Right && !archivedEntries_.empty()) { loadArchivePane_ = true; return; }
    if (ev.command == UiCommand::Left) { loadArchivePane_ = false; return; }
    const auto& entries = loadArchivePane_ ? archivedEntries_ : loadEntries_;
    if (entries.empty()) return;
    auto& selection = loadArchivePane_ ? archiveSelectionIndex_ : loadSelectionIndex_;
    const int count = static_cast<int>(entries.size());
    if (ev.command == UiCommand::Up) selection = (selection + count - 1) % count;
    if (ev.command == UiCommand::Down) selection = (selection + 1) % count;
    const auto entry = entries[static_cast<std::size_t>(selection)];
    if (ev.command == UiCommand::Select) loadHistoryEntry(entry, loadArchivePane_);
    if (ev.command == UiCommand::Menu || ev.command == UiCommand::Start) openSaveActions(entry, loadArchivePane_);
}

void TvFrontendApp::openSaveActions(const storage::SaveStateSlotMetadata& entry, bool archived) {
    saveDialog_ = {};
    saveDialog_.entry = entry;
    saveDialog_.archived = archived;
    saveDialog_.mode = SaveDialogState::Mode::Actions;
    menuNavigationRepeat_.reset();
    statusBanner_.clear();
}

void TvFrontendApp::closeSaveDialog() {
    saveDialog_ = {};
    menuNavigationRepeat_.reset();
}

void TvFrontendApp::typeSaveName(char ch) {
    if (saveDialog_.mode != SaveDialogState::Mode::Name || static_cast<unsigned char>(ch) < 32 || ch == 127) return;
    if (saveDialog_.replaceName) { saveDialog_.name.clear(); saveDialog_.replaceName = false; }
    if (saveDialog_.name.size() < 192) saveDialog_.name += ch;
}

void TvFrontendApp::backspaceSaveName() {
    if (saveDialog_.replaceName) saveDialog_.name.clear();
    else if (!saveDialog_.name.empty()) {
        // Remove a whole UTF-8 character, rather than leaving a dangling continuation byte.
        while (!saveDialog_.name.empty() && (static_cast<unsigned char>(saveDialog_.name.back()) & 0xC0) == 0x80) saveDialog_.name.pop_back();
        if (!saveDialog_.name.empty()) saveDialog_.name.pop_back();
    }
    saveDialog_.replaceName = false;
}

void TvFrontendApp::commitSaveName() {
    if (!activeGame_) return;
    std::string error;
    const bool success = saveDialog_.archived
        ? savesForCore(activeCoreId_).renameArchivedSaveState(selectedConsole_, activeGame_->identity.gameId, saveDialog_.entry.slotIndex, saveDialog_.name, &error)
        : savesForCore(activeCoreId_).archiveSaveState(selectedConsole_, activeGame_->identity.gameId, saveDialog_.entry.slotIndex, saveDialog_.name, &error);
    if (!success) { statusBanner_ = error; return; }
    if (lastSavedEntry_ && lastSavedEntry_->gameId == saveDialog_.entry.gameId && lastSavedEntry_->slotIndex == saveDialog_.entry.slotIndex)
        lastSavedEntry_->archiveName = saveDialog_.name;
    statusBanner_ = saveDialog_.archived ? "ARCHIVED SAVE RENAMED" : "SAVE ADDED TO ARCHIVE / KEPT OUT OF ROTATION";
    closeSaveDialog();
    refreshLoadHistory();
}

void TvFrontendApp::handleSaveDialogInput(const platform::PlatformUiEvent& ev) {
    using platform::UiCommand;
    using Mode = SaveDialogState::Mode;
    if (ev.command == UiCommand::Back) { closeSaveDialog(); return; }
    if (saveDialog_.mode == Mode::Name) {
        const auto keys = nameKeys(saveDialog_.uppercase);
        const int rows = static_cast<int>(keys.size());
        if (ev.command == UiCommand::Up) saveDialog_.row = (saveDialog_.row + rows - 1) % rows;
        if (ev.command == UiCommand::Down) saveDialog_.row = (saveDialog_.row + 1) % rows;
        const int columns = static_cast<int>(keys[static_cast<std::size_t>(saveDialog_.row)].size());
        saveDialog_.column = std::min(saveDialog_.column, columns - 1);
        if (ev.command == UiCommand::Left) saveDialog_.column = (saveDialog_.column + columns - 1) % columns;
        if (ev.command == UiCommand::Right) saveDialog_.column = (saveDialog_.column + 1) % columns;
        if (ev.command == UiCommand::Start || ev.command == UiCommand::Menu) { commitSaveName(); return; }
        if (ev.command != UiCommand::Select) return;
        const auto label = keys[static_cast<std::size_t>(saveDialog_.row)][static_cast<std::size_t>(saveDialog_.column)];
        if (saveDialog_.row < 2) {
            saveDialog_.name = label == "Use Default" ? defaultName(saveDialog_.entry) : label;
            saveDialog_.replaceName = true;
        } else if (label == "SAVE") commitSaveName();
        else if (label == "SHIFT") saveDialog_.uppercase = !saveDialog_.uppercase;
        else if (label == "SPACE") typeSaveName(' ');
        else if (label == "BACKSPACE") backspaceSaveName();
        else typeSaveName(label.front());
        return;
    }
    const int count = saveDialog_.mode == Mode::Actions ? 3 : 2;
    if (ev.command == UiCommand::Up || ev.command == UiCommand::Left) saveDialog_.action = (saveDialog_.action + count - 1) % count;
    if (ev.command == UiCommand::Down || ev.command == UiCommand::Right) saveDialog_.action = (saveDialog_.action + 1) % count;
    if (ev.command != UiCommand::Select) return;
    if (saveDialog_.mode == Mode::Actions) {
        if (saveDialog_.action == 2) { closeSaveDialog(); return; }
        if (saveDialog_.action == 1) {
            saveDialog_.mode = Mode::Delete;
            saveDialog_.action = 0; // Keep is selected, never Delete.
        } else {
            saveDialog_.mode = Mode::Name;
            saveDialog_.name = saveDialog_.archived ? saveDialog_.entry.archiveName : defaultName(saveDialog_.entry);
            saveDialog_.row = static_cast<int>(nameKeys(false).size()) - 1;
            saveDialog_.column = 3; // Confirm the suggested name with a single press.
        }
        menuNavigationRepeat_.reset();
    } else if (saveDialog_.mode == Mode::VersionWarning) {
        const auto entry = saveDialog_.entry;
        const bool load = saveDialog_.action == 1;
        closeSaveDialog();
        if (load) loadHistoryEntry(entry, true, true);
    } else if (saveDialog_.mode == Mode::Delete) {
        if (saveDialog_.action == 0) { closeSaveDialog(); return; }
        std::string error;
        if (!savesForCore(activeCoreId_).deleteSaveState(selectedConsole_, saveDialog_.entry.gameId, saveDialog_.entry.slotIndex, &error)) {
            statusBanner_ = error; return;
        }
        if (lastSavedEntry_ && lastSavedEntry_->gameId == saveDialog_.entry.gameId && lastSavedEntry_->slotIndex == saveDialog_.entry.slotIndex) lastSavedEntry_.reset();
        statusBanner_ = "SAVE DELETED";
        closeSaveDialog();
        refreshLoadHistory();
        if (activeGame_) {
            const bool available = savesForCore(activeCoreId_).hasAnySaveState(selectedConsole_, activeGame_->identity.gameId);
            for (auto game : libraryIndex_->gamesForConsole(selectedConsole_)) {
                if (game.identity.gameId != activeGame_->identity.gameId) continue;
                game.resumeAvailable = available;
                libraryIndex_->upsertGame(std::move(game));
            }
            activeGame_->resumeAvailable = available;
            libraryIndex_->saveIndex();
        }
    }
}

void TvFrontendApp::renderLoadHistory(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawText(g, "LOAD / RECENT AND ARCHIVE", 64, 32, 241, 245, 249);
    BitmapFont::drawText(g, "UP/DOWN: SAVE  LEFT/RIGHT: PANE  OK: LOAD  MENU: ACTIONS", 64, 76, 148, 163, 184);
    const int paneW = (w - 148) / 2;
    const auto layout = MenuListLayout::forHeight(h, 148, 256, 76, 8);
    for (int pane = 0; pane < 2; ++pane) {
        const bool archived = pane == 1;
        const auto& entries = archived ? archivedEntries_ : loadEntries_;
        const int selected = archived ? archiveSelectionIndex_ : loadSelectionIndex_;
        const int x = 64 + pane * (paneW + 20);
        BitmapFont::drawText(g, archived ? "ARCHIVE / BY NAME" : "RECENT / NEWEST FIRST", x, 114, loadArchivePane_ == archived ? 45 : 148, loadArchivePane_ == archived ? 212 : 163, loadArchivePane_ == archived ? 191 : 184);
        if (entries.empty()) {
            card(g, {x, 148, paneW, 160}, false);
            BitmapFont::drawParagraph(g, archived ? "NO ARCHIVED SAVES YET. USE MENU ON A RECENT SAVE TO NAME ONE." : "NO RECENT SAVES YET.", x + 20, 172, paneW - 40, 4, 148, 163, 184);
            continue;
        }
        const int first = layout.pageStart(selected);
        for (int i = first; i < std::min(static_cast<int>(entries.size()), first + layout.visibleRows); ++i) {
            const auto& entry = entries[static_cast<std::size_t>(i)];
            const int y = layout.rowY(i - first);
            card(g, {x, y, paneW, 76}, loadArchivePane_ == archived && i == selected);
            const auto label = archived ? entry.archiveName : std::string(i == 0 ? "LATEST / " : "SAVE / ") + std::to_string(entry.slotIndex + 1);
            BitmapFont::drawText(g, BitmapFont::fitText(label, paneW - 40), x + 20, y + 8, 241, 245, 249);
            BitmapFont::drawText(g, BitmapFont::fitText(savedAt(entry), paneW - 40), x + 20, y + 42, 148, 163, 184);
        }
    }
    const auto& entries = loadArchivePane_ ? archivedEntries_ : loadEntries_;
    const int selection = loadArchivePane_ ? archiveSelectionIndex_ : loadSelectionIndex_;
    if (!entries.empty()) {
        const auto& entry = entries[static_cast<std::size_t>(selection)];
        const auto id = entry.gameId + ":" + std::to_string(entry.slotIndex) + ":" + entry.saveId;
        if (savePreviewId_ != id) {
            savePreview_ = {};
            savePreviewId_ = id;
            if (entry.screenshotWidth && entry.screenshotHeight && entry.screenshotWidth <= 8192 && entry.screenshotHeight <= 8192 &&
                static_cast<std::uint64_t>(entry.screenshotWidth) * entry.screenshotHeight * 4 == entry.screenshotRgba.size()) {
                savePreview_ = kit2d::Texture::fromRgba(entry.screenshotWidth, entry.screenshotHeight,
                                                       entry.screenshotRgba.data(), entry.screenshotWidth * 4);
            }
        }
        const int y = h - 224;
        card(g, {64, y, 240, 136}, false);
        if (savePreview_) {
            const float scale = std::min(236.0f / entry.screenshotWidth, 132.0f / entry.screenshotHeight);
            const int width = std::max(1, static_cast<int>(entry.screenshotWidth * scale));
            const int height = std::max(1, static_cast<int>(entry.screenshotHeight * scale));
            g.draw(savePreview_, {64 + (240 - width) / 2, y + (136 - height) / 2, width, height});
        } else BitmapFont::drawTextCentered(g, "NO PREVIEW", 184, y + 52, 148, 163, 184);
        BitmapFont::drawText(g, BitmapFont::fitText(loadArchivePane_ ? entry.archiveName : "LAST SAVED: " + savedAt(entry), w - 452), 332, y + 6, 241, 245, 249);
        BitmapFont::drawText(g, BitmapFont::fitText("CORE: " + entry.coreId + " / " + (entry.coreVersion.empty() ? "VERSION UNKNOWN" : entry.coreVersion), w - 452), 332, y + 46, 148, 163, 184);
        BitmapFont::drawParagraph(g, "LOADING SAVES CURRENT PROGRESS TO RECENT. ARCHIVED SAVES STAY UNCHANGED.", 332, y + 86, w - 396, 2, 148, 163, 184);
    }
    BitmapFont::drawText(g, "BACK: RETURN  /  ARCHIVE IS NEVER PRUNED BY THE SAVE LIMIT", 64, h - 76, 148, 163, 184);
}

void TvFrontendApp::renderSaveDialog(kit2d::Graphics& g, int w, int h) {
    using Mode = SaveDialogState::Mode;
    const bool naming = saveDialog_.mode == Mode::Name;
    const int width = std::min(w - 96, naming ? 1000 : 780), height = naming ? 600 : 360;
    const int x = (w - width) / 2, y = (h - height) / 2;
    g.setColor(5, 12, 22, 235); g.fillRect({0, 0, w, h});
    card(g, {x, y, width, height}, false);
    if (naming) {
        BitmapFont::drawText(g, saveDialog_.archived ? "RENAME ARCHIVED SAVE" : "ADD TO ARCHIVE", x + 28, y + 22, 241, 245, 249);
        card(g, {x + 28, y + 66, width - 56, 48}, saveDialog_.replaceName);
        BitmapFont::drawText(g, BitmapFont::fitText(saveDialog_.name.empty() ? "ENTER A NAME" : saveDialog_.name, width - 80), x + 40, y + 76, 45, 212, 191);
        const auto rows = nameKeys(saveDialog_.uppercase);
        for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
            const auto& keys = rows[static_cast<std::size_t>(row)];
            const int count = static_cast<int>(keys.size()), gap = 6;
            const int keyW = (width - 56 - (count - 1) * gap) / count;
            for (int column = 0; column < count; ++column) {
                const int keyX = x + 28 + column * (keyW + gap), keyY = y + 132 + row * 52;
                card(g, {keyX, keyY, keyW, 44}, row == saveDialog_.row && column == saveDialog_.column);
                BitmapFont::drawTextCentered(g, BitmapFont::fitText(keys[static_cast<std::size_t>(column)], keyW - 8), keyX + keyW / 2, keyY + 8, 241, 245, 249);
            }
        }
        BitmapFont::drawText(g, "BACK: CANCEL  /  YOUR RECENT SAVE IS ALREADY SAFE", x + 28, y + height - 46, 148, 163, 184);
        return;
    }
    const auto title = saveDialog_.mode == Mode::Actions ? "SAVE ACTIONS" : saveDialog_.mode == Mode::Delete ? "DELETE THIS SAVE?" : "CORE VERSION CHANGED";
    BitmapFont::drawText(g, title, x + 28, y + 22, 241, 245, 249);
    BitmapFont::drawText(g, BitmapFont::fitText(saveDialog_.archived ? saveDialog_.entry.archiveName : defaultName(saveDialog_.entry), width - 56), x + 28, y + 68, 148, 163, 184);
    std::vector<std::string> actions;
    int start = y + 132;
    if (saveDialog_.mode == Mode::Actions) actions = {saveDialog_.archived ? "RENAME" : "ADD TO ARCHIVE", "DELETE SAVE", "CANCEL"};
    else if (saveDialog_.mode == Mode::Delete) actions = {"KEEP SAVE", "DELETE SAVE"};
    else {
        actions = {"CANCEL", "TRY LOADING"};
        BitmapFont::drawParagraph(g, "SAVED: " + saveDialog_.entry.coreVersion + " / INSTALLED: " + emulationHost_.coreVersion() +
            ". STATE COMPATIBILITY MAY DIFFER. KEEP REGULAR IN-GAME SAVES TOO.", x + 28, y + 112, width - 56, 3, 248, 191, 100);
        start = y + 222;
    }
    for (int i = 0; i < static_cast<int>(actions.size()); ++i) {
        card(g, {x + 28, start + i * 58, width - 56, 48}, saveDialog_.action == i);
        BitmapFont::drawText(g, actions[static_cast<std::size_t>(i)], x + 48, start + i * 58 + 10, 241, 245, 249);
    }
}

} // namespace retroblast::frontend
