#include "retroblast/frontend/TvFrontendApp.hpp"
#include "retroblast/frontend/BitmapFont.hpp"
#include "retroblast/adapters/ConsoleGroups.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/platform/PlatformPaths.hpp"
#include "retroblast/storage/AtomicFile.hpp"
#include <kit2d/core/Log.hpp>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace retroblast::frontend {

TvFrontendApp::CoreLoadResult TvFrontendApp::openCoreForLaunch(const adapters::CoreDescriptor& core, bool reuse) {
    CoreLoadResult result;
    result.core = core;
    std::string text;
    bool hasVideoConfig = storage::readFileText(storageLayout_.profilesDir() / ("video_" + core.coreId + ".rbcfg"), text);
    if (!hasVideoConfig && core.coreId == "mupen64plus_next")
        hasVideoConfig = storage::readFileText(storageLayout_.profilesDir() / "video_parallel_n64.rbcfg", text);
    if (hasVideoConfig) {
        std::istringstream in(text);
        std::string key, value;
        while (in >> std::quoted(key) >> std::quoted(value)) {
            if (key == "_frontend.aspect") result.aspect = value == "1" ? 1 : value == "2" ? 2 : 0;
            else if (key == "_frontend.integer") result.integer = value == "1";
            else if (key == "_frontend.linear") result.linear = value == "1";
            else if (core.coreId != "mupen64plus_next" || key.starts_with("mupen64plus-"))
                result.options.push_back({key,value});
        }
    }
    if (reuse && emulationHost_.state() == host::HostState::CoreLoaded) return result;
    const auto* adapter = registry_.findAdapter(core.console);
    if (!adapter) { result.error = "NO CONSOLE ADAPTER"; return result; }
    std::unique_ptr<host::CoreBackend> backend;
#if defined(RETROBLAST_HAS_STATIC_FCEUMM)
    if (core.coreId == "fceumm") backend = host::StaticCoreBackend::createStaticFceumm(&result.error);
#endif
    if (!backend) backend = host::DynamicLibraryCoreBackend::load(platform::resolveBundledCorePath(core,
        core.console == adapters::ConsoleId::Nes ? options_.corePathOverride : std::filesystem::path{}).string(), &result.error);
    if (!backend && options_.headlessFrames > 0 && core.console == adapters::ConsoleId::Nes) backend = host::MockNesCore::create();
    if (!backend) { result.error = "CORE LOAD FAILED: " + result.error; return result; }
    host::HostConfig config;
    config.fileSystem = &fileSystem_;
    config.systemDirectory = storageLayout_.biosDir().string();
    config.saveDirectory = storageForCore(core.coreId).batterySavesDir(core.console).string();
    std::error_code directoryError;
    std::filesystem::create_directories(config.saveDirectory, directoryError);
    if (directoryError) {
        result.error = "SAVE DIRECTORY ERROR: " + directoryError.message();
        return result;
    }
    config.optionOverrides = result.options;
    result.error.clear();
    if (!emulationHost_.loadCore(std::move(backend), *adapter, core, config, &result.error))
        result.error = "CORE INIT FAILED: " + result.error;
    return result;
}

void TvFrontendApp::applyCoreLoad(const CoreLoadResult& result) {
    activeCoreId_ = result.core.coreId;
    savedCoreOptions_ = result.options;
    aspectMode_ = result.aspect;
    integerScaling_ = result.integer;
    linearFiltering_ = result.linear;
    platform_.setVideoFiltering(linearFiltering_);
}

TvFrontendApp::LoadingResult TvFrontendApp::prepareRomInBackground(storage::LibraryGameEntry game,
    bool inferArchiveConsole, std::shared_ptr<storage::RomArchive> archive,
    std::string archiveUri, std::string previousCore) {
    LoadingResult result;
    result.game = game;
    auto resource = fileSystem_.resolve(game.identity.effectiveUri());
    if (!resource) { result.error = resource.error().message; return result; }
    auto console = game.identity.console;
    std::string member = game.identity.archiveMember;
    if (storage::isZipRom(resource->name())) {
        loadingStage_.store(LoadStage::Archive);
        if (inferArchiveConsole) {
            const adapters::ConsoleAdapter* found = nullptr;
            auto entries = resource->listArchiveEntries();
            if (!entries) {
                result.error = entries.error().message;
                if (entries.error().isAuthError()) result.authUri = resource->uri();
                return result;
            }
            for (const auto& entry : *entries) {
                if (storage::isZipRom(entry.path)) continue;
                const auto* candidate = registry_.findAdapterByExtension(std::filesystem::path(entry.path).extension().string());
                if (!candidate) continue;
                if (found && found != candidate && !(adapters::isGameBoyFamily(found->profile().id) &&
                    adapters::isGameBoyFamily(candidate->profile().id))) { result.error = "ZIP CONTAINS DIFFERENT CONSOLES"; return result; }
                found = candidate;
            }
            if (found) { console = found->profile().id; game.coreId = found->profile().defaultCoreId; }
        }
        if (!archive || archiveUri != resource->uriString()) {
            auto opened = storage::openRomArchive(*resource, console);
            if (!opened) {
                result.error = "ZIP OPEN FAILED: " + opened.error().message;
                if (opened.error().isAuthError()) result.authUri = resource->uri();
                return result;
            }
            archive = std::move(*opened);
        }
        result.archive = archive;
        result.archiveUri = resource->uriString();
        if (cancelLoading_.load()) { result.outcome = LoadOutcome::Cancelled; return result; }
        if (member.empty() && archive->members.size() > 1) {
            for (const auto& path : archive->members) {
                const auto model = adapters::isGameBoyFamily(console) ? adapters::gameBoyConsoleForFilename(path).value_or(console) : console;
                storage::LibraryGameEntry entry;
                entry.identity = storage::describeRomResource(*resource, model, 0, path);
                if (const auto* core = registry_.defaultCoreForConsole(model)) entry.coreId = core->coreId;
                result.choices.push_back(std::move(entry));
            }
            result.outcome = LoadOutcome::Archive;
            return result;
        }
        if (member.empty()) member = archive->members.front();
    }
    if (adapters::isGameBoyFamily(console)) console = adapters::gameBoyConsoleForFilename(member.empty() ? resource->name() : member).value_or(console);
    const auto* core = game.coreId.empty() ? nullptr : registry_.findCore(game.coreId);
    if (!core || core->console != console) core = registry_.defaultCoreForConsole(console);
    if (!core) { result.error = "NO CONSOLE CORE CONFIGURED"; return result; }
    if (cancelLoading_.load()) { result.outcome = LoadOutcome::Cancelled; return result; }
    loadingStage_.store(LoadStage::Core);
    result.core = openCoreForLaunch(*core, previousCore == core->coreId);
    if (!result.core->error.empty() && console == adapters::ConsoleId::PlayStation && core->coreId != "pcsx_rearmed") {
        core = registry_.findCore("pcsx_rearmed");
        if (core) result.core = openCoreForLaunch(*core, false);
    }
    if (!core || !result.core->error.empty()) { result.error = result.core->error; return result; }
    const bool needsFile = emulationHost_.requiresContentFile(member.empty() ? resource->name() : member);
    const auto virtualPath = needsFile && !resource->uri().isLocal() && !storage::isZipRom(resource->name())
        ? emulationHost_.resourcePath(*resource) : std::optional<std::string>{};
    if (needsFile && !resource->uri().isLocal() && console == adapters::ConsoleId::PlayStation && !virtualPath) {
        result.error = "PS1 CORE DOES NOT SUPPORT STREAMING VFS"; return result;
    }
    loadingStage_.store(LoadStage::Reading);
    auto prepared = virtualPath ? kitfs::Result<storage::PreparedRom>(storage::PreparedRom{})
        : storage::prepareRomResource(*resource, console, member, needsFile, archive, core->coreId == "clownmdemu");
    if (virtualPath) { prepared->streamPath = *virtualPath; prepared->playablePath = *virtualPath; }
    if (!prepared) {
        result.error = "ROM READ FAILED: " + prepared.error().message;
        if (prepared.error().isAuthError()) result.authUri = resource->uri();
        return result;
    }
    if (cancelLoading_.load()) { result.outcome = LoadOutcome::Cancelled; return result; }
    result.game.identity = storage::identifyPreparedRom(*prepared, *resource, console);
    result.game.coreId = core->coreId;
    result.prepared = std::move(*prepared);
    result.outcome = LoadOutcome::Prepared;
    return result;
}

bool TvFrontendApp::prepareGameLaunch(const storage::LibraryGameEntry& game, bool showAssignmentFirst, bool inferArchiveConsole) {
    if (isLoading()) return false;
    auto target = game;
    if (target.identity.console == adapters::ConsoleId::PlayStation ||
        target.identity.console == adapters::ConsoleId::Genesis) {
        // Core preference belongs to the UI; pass an immutable choice to the job.
        const auto previous = selectedConsole_;
        selectedConsole_ = target.identity.console;
        if (const auto* core = selectedCore()) target.coreId = core->coreId;
        selectedConsole_ = previous;
    }
    loadingTitle_ = game.title();
    loadingAssignment_ = showAssignmentFirst;
    loadingStartAfterPrepare_ = !showAssignmentFirst;
    loadingBackgrounded_ = false;
    cancelLoading_.store(false);
    loadingInProgress_.store(true);
    loadingStage_.store(LoadStage::Reading);
    loadingStarted_ = std::chrono::steady_clock::now();
    statusBanner_.clear();
    pushScreen(TvScreen::Loading);
    const auto archive = romArchive_;
    const auto archiveUri = romArchiveUri_;
    const auto previousCore = activeCoreId_;
    loadingFuture_ = std::async(std::launch::async, [this, target, inferArchiveConsole, archive, archiveUri, previousCore]() mutable {
        try { return prepareRomInBackground(std::move(target), inferArchiveConsole, archive, archiveUri, previousCore); }
        catch (const std::exception& e) { LoadingResult result; result.error = e.what(); return result; }
    });
    return true;
}

bool TvFrontendApp::startLoadedGameSession() {
    if (!activeGame_ || isLoading()) return false;
    if (!preparedRom_) return prepareGameLaunch(*activeGame_, false);
    const auto* core = registry_.findCore(activeGame_->coreId);
    if (!core) { statusBanner_ = "CORE CONFIGURATION MISSING"; return false; }
    LoadingResult task;
    task.game = *activeGame_;
    task.prepared = std::move(preparedRom_);
    preparedRom_.reset();
    loadingTitle_ = task.game.title();
    cancelLoading_.store(false);
    loadingInProgress_.store(true);
    loadingStage_.store(LoadStage::Starting);
    loadingStarted_ = std::chrono::steady_clock::now();
    statusBanner_.clear();
    pushScreen(TvScreen::Loading);
    const auto cheats = activeGameCheats_;
    loadingFuture_ = std::async(std::launch::async, [this, task = std::move(task), core = *core, cheats]() mutable {
        try {
            std::string error;
            if (cancelLoading_.load()) { task.outcome = LoadOutcome::Cancelled; return std::move(task); }
            if (!emulationHost_.loadRom(task.prepared->corePath(), task.prepared->bytes, &error)) {
                const auto* fallback = core.console == adapters::ConsoleId::PlayStation && core.coreId != "pcsx_rearmed"
                    ? registry_.findCore("pcsx_rearmed") : nullptr;
                if (fallback) task.core = openCoreForLaunch(*fallback, false);
                if (!fallback || !task.core->error.empty() || !emulationHost_.loadRom(task.prepared->corePath(), task.prepared->bytes, &error)) {
                    task.error = "ROM LOAD FAILED: " + (task.core && !task.core->error.empty() ? task.core->error : error);
                    return std::move(task);
                }
                core = *fallback;
                task.game.coreId = core.coreId;
            }
            if (cancelLoading_.load()) {
                emulationHost_.unloadRom(); task.outcome = LoadOutcome::Cancelled; return std::move(task);
            }
            const auto* adapter = registry_.findAdapter(core.console);
            const auto ram = savesForCore(core.coreId).readBatterySave(core.console, task.game.identity.gameId);
            const auto initializeGame = [&]() {
                for (unsigned port = 0; port < adapter->profile().maxPorts; ++port)
                    emulationHost_.setControllerPortDevice(port, emulationHost_.preferredControllerDevice(port, adapter->profile().libretroControllerDevice));
                if (!ram.empty()) emulationHost_.writeSaveRam(ram);
            };
            initializeGame();
            std::string resumeError;
            const auto resume = savesForCore(core.coreId).readResumeState(core.console, task.game.identity.gameId,
                core.coreId, task.game.identity.contentSha256, emulationHost_.coreVersion(), &resumeError);
            if (resume && !emulationHost_.unserializeState(resume->coreState, &resumeError)) {
                // A failed unserialize may already have mutated the emulator. Recreate it,
                // then reload the original ROM and battery data before starting fresh.
                emulationHost_.unloadCore();
                task.core = openCoreForLaunch(core, false);
                if (!task.core->error.empty() ||
                    !emulationHost_.loadRom(task.prepared->corePath(), task.prepared->bytes, &error)) {
                    task.error = "RESUME FAILED: " + resumeError + "; FRESH START FAILED: " +
                        (!task.core->error.empty() ? task.core->error : error);
                    return std::move(task);
                }
                initializeGame();
            }
            if (!resumeError.empty()) task.error = "RESUME UNAVAILABLE; STARTED FRESH: " + resumeError;
            std::vector<std::string> errors;
            emulationHost_.applyCheatGroups(cheats, &errors);
            if (!errors.empty()) {
                if (!task.error.empty()) task.error += "; ";
                task.error += errors.front();
            }
            task.prepared->bytes.clear(); task.prepared->bytes.shrink_to_fit();
            task.outcome = LoadOutcome::Loaded;
            return std::move(task);
        } catch (const std::exception& e) { task.error = e.what(); return std::move(task); }
    });
    return true;
}

void TvFrontendApp::updateLoading() {
    if (!loadingFuture_.valid() || loadingFuture_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    auto result = loadingFuture_.get();
    const bool cancelled = cancelLoading_.load() || result.outcome == LoadOutcome::Cancelled;
    loadingInProgress_.store(false);
    popScreen();
    if (result.core && result.core->error.empty()) applyCoreLoad(*result.core);
    else if (result.outcome == LoadOutcome::Failed) activeCoreId_.clear();
    if (cancelled) {
        // A cancellation arriving after the worker's final check is cleaned up
        // asynchronously too, so core disc teardown cannot freeze this frame.
        loadingInProgress_.store(true);
        loadingStage_.store(LoadStage::Cancelling);
        pushScreen(TvScreen::Loading);
        loadingFuture_ = std::async(std::launch::async, [this, prepared=std::move(result.prepared), archive=std::move(result.archive)]() mutable {
            emulationHost_.unloadRom();
            prepared.reset(); archive.reset();
            LoadingResult done; done.outcome = LoadOutcome::Failed; done.error = "LOADING CANCELLED"; return done;
        });
        cancelLoading_.store(false);
        return;
    }
    if (result.outcome == LoadOutcome::Failed) {
        statusBanner_ = result.error.empty() ? "ROM LOAD FAILED" : result.error;
        if (result.authUri) {
            activeGame_ = result.game;
            selectedConsole_ = result.game.identity.console;
            preparedRom_.reset();
            openFileBrowserForLaunchAuth(*result.authUri);
        }
        startNextNavigationSetup();
        return;
    }
    romArchive_ = std::move(result.archive);
    romArchiveUri_ = std::move(result.archiveUri);
    if (result.outcome == LoadOutcome::Archive) {
        archiveGames_ = std::move(result.choices);
        for (const auto& game : archiveGames_) libraryIndex_->upsertGame(game);
        libraryIndex_->saveIndex();
        gameListIndex_ = gameListScroll_ = 0;
        pushScreen(TvScreen::ArchiveGames);
    } else {
        activeGame_ = std::move(result.game);
        selectedConsole_ = activeGame_->identity.console;
        preparedRom_ = std::move(result.prepared);
        activeGame_->resumeAvailable = savesForCore(activeCoreId_).hasAnySaveState(selectedConsole_, activeGame_->identity.gameId);
        libraryIndex_->upsertGame(*activeGame_);
        libraryIndex_->saveIndex();
        if (result.outcome == LoadOutcome::Prepared) {
            const auto* adapter = registry_.findAdapter(selectedConsole_);
            portAssigner_.configure(adapter->portCountForGame(false), adapter->profile().supportsTvRemote, deviceRegistry_.connectedDevices());
            portAssigner_.prepopulatePreferences(profileStore_->loadPortPreferences(selectedConsole_, activeGame_->identity.gameId));
            activeGameCheats_ = cheatStore_->loadGameCheats(selectedConsole_, activeGame_->identity.gameId);
            if (loadingAssignment_) pushScreen(TvScreen::AssignControllers);
            else if (loadingStartAfterPrepare_) { startLoadedGameSession(); return; }
        } else {
            inputRouter_.configureSession(*registry_.findAdapter(selectedConsole_), activeGame_->identity.gameId);
            const auto timing = emulationHost_.timingInfo();
            platform_.configureAudio(timing.sampleRateHz);
            if (!emulationHost_.start()) {
                const std::string error = "GAME START FAILED; EXIT RESUME RETAINED";
                statusBanner_ = error;
                kit2d::logWarning(error.c_str());
                emulationHost_.unloadCore();
                return;
            }
            std::string consumeError;
            if (!savesForCore(activeCoreId_).deleteResumeState(selectedConsole_, activeGame_->identity.gameId, activeCoreId_, &consumeError)) {
                if (!result.error.empty()) result.error += "; ";
                result.error += consumeError;
            }
            platform_.setAudioPaused(false);
            libraryIndex_->recordPlayed(activeGame_->identity.gameId,
                std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(), activeGame_->resumeAvailable);
            libraryIndex_->saveIndex();
            lastPresentedFrame_ = 0;
            setRootScreen(TvScreen::Playing);
            statusBanner_ = result.error;
            if (!result.error.empty()) kit2d::logWarning(result.error.c_str());
            if (loadingBackgrounded_) {
                emulationHost_.pause(); platform_.setAudioPaused(true); pushScreen(TvScreen::PauseMenu);
            }
        }
    }
    startNextNavigationSetup();
}

void TvFrontendApp::renderLoading(kit2d::Graphics& g, int w, int h) {
    BitmapFont::drawTextCentered(g, (cancelLoading_.load() || loadingStage_.load() == LoadStage::Cancelling) ? "CANCELLING..." : "LOADING...", w/2, h/2-100, 241,245,249);
    BitmapFont::drawTextCentered(g, BitmapFont::fitText(loadingTitle_, w-160), w/2, h/2-46, 45,212,191);
    const char* stage = "READING ROM";
    switch (loadingStage_.load()) {
    case LoadStage::Reading: break;
    case LoadStage::Archive: stage = "OPENING ZIP ARCHIVE"; break;
    case LoadStage::Core: stage = "PREPARING EMULATOR"; break;
    case LoadStage::Starting: stage = "STARTING GAME"; break;
    case LoadStage::Cancelling: stage = "FINISHING CURRENT FILE OPERATION"; break;
    }
    BitmapFont::drawTextCentered(g, stage, w/2, h/2+12, 148,163,184);
    const int width = std::min(480,w-160), segment = width/4;
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-loadingStarted_).count();
    const int x = (w-width)/2 + static_cast<int>((width-segment)*(0.5+0.5*std::sin(seconds*3.0)));
    g.setColor(49,73,98,255); g.fillRect({(w-width)/2,h/2+64,width,10});
    g.setColor(45,212,191,255); g.fillRect({x,h/2+64,segment,10});
    BitmapFont::drawTextCentered(g, "BACK: CANCEL", w/2, h-90, 148,163,184);
}
}
