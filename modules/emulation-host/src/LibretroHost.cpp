#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/host/CoreFileSystem.hpp"
#include "HardwareVideo.hpp"
#include <kit2d/core/Log.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>

namespace retroblast::host {
namespace {

std::mutex gActiveHostMutex;
LibretroHost* gActiveHost = nullptr;

} // namespace

LibretroHost::LibretroHost() = default;

LibretroHost::~LibretroHost() {
    unloadCore();
}

void LibretroHost::setInputCallbacks(InputCallbacks callbacks) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    inputCallbacks_ = std::move(callbacks);
}

void LibretroHost::setLogCallback(std::function<void(int level, const std::string& message)> logger) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    logger_ = std::move(logger);
}

bool LibretroHost::loadCore(
    std::unique_ptr<CoreBackend> backend,
    const adapters::ConsoleAdapter& adapter,
    const adapters::CoreDescriptor& coreDescriptor,
    const HostConfig& config,
    std::string* errorOut
) {
    unloadCore();

    if (!backend || !backend->api().isComplete()) {
        if (errorOut) {
            *errorOut = "Invalid or incomplete libretro core backend.";
        }
        return false;
    }
    for (const auto& option : config.optionOverrides) {
        if (coreDescriptor.coreId == "mupen64plus_next" &&
            option.key == "mupen64plus-ThreadedRenderer" && option.value != "False") {
            if (errorOut) *errorOut = "Next's extra renderer thread is unsupported; use the emulation-thread renderer.";
            return false;
        }
    }

    {
        std::lock_guard<std::mutex> activeLock(gActiveHostMutex);
        if (gActiveHost != nullptr && gActiveHost != this) {
            if (errorOut) {
                *errorOut = "Another LibretroHost instance already owns the active core slot.";
            }
            return false;
        }
        gActiveHost = this;
    }

    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    backend_ = std::move(backend);
    adapter_ = &adapter;
    coreDescriptor_ = coreDescriptor;
    config_ = config;
    fileSystemBridge_ = std::make_unique<CoreFileSystem>(config.fileSystem);
    vfsNegotiated_ = false;
    diskControl_ = {};
    controllerTypes_.clear();
    audioBuffer_.resetCapacity(config_.audioRingCapacityFrames);
    videoBuffer_.clear();
    coreOptions_.clear();
    optionDefinitions_.clear();
    contentFileOverrides_.clear();
    activeCheatGroups_.clear();
    shutdownRequested_.store(false);
    emulatedFrames_.store(0);
    pixelFormat_ = RETRO_PIXEL_FORMAT_0RGB1555;

    for (const auto& opt : adapter_->defaultCoreOptions(config_.preferredRegion)) {
        coreOptions_[opt.key] = opt.value;
    }
    for (const auto& opt : config_.optionOverrides) {
        coreOptions_[opt.key] = opt.value;
    }
    optionsDirty_ = true;

    const auto& api = backend_->api();
    if (api.retro_api_version() != RETRO_API_VERSION) {
        if (errorOut) {
            *errorOut = "Unsupported libretro API version: " + std::to_string(api.retro_api_version());
        }
        backend_.reset();
        fileSystemBridge_.reset();
        adapter_ = nullptr;
        std::lock_guard<std::mutex> activeLock(gActiveHostMutex);
        if (gActiveHost == this) {
            gActiveHost = nullptr;
        }
        return false;
    }

    api.retro_set_environment(&LibretroHost::environmentThunk);
    api.retro_set_video_refresh(&LibretroHost::videoRefreshThunk);
    api.retro_set_audio_sample(&LibretroHost::audioSampleThunk);
    api.retro_set_audio_sample_batch(&LibretroHost::audioSampleBatchThunk);
    api.retro_set_input_poll(&LibretroHost::inputPollThunk);
    api.retro_set_input_state(&LibretroHost::inputStateThunk);

    std::memset(&systemInfo_, 0, sizeof(systemInfo_));
    api.retro_get_system_info(&systemInfo_);
    api.retro_init();

    state_.store(HostState::CoreLoaded);
    return true;
}

std::optional<std::string> LibretroHost::resourcePath(const kitfs::Resource& resource) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!vfsNegotiated_ || !fileSystemBridge_ || !config_.fileSystem) return {};
    return fileSystemBridge_->mount(resource);
}

unsigned LibretroHost::preferredControllerDevice(unsigned port, unsigned fallback) const {
    std::lock_guard lock(coreMutex_);
    if (coreDescriptor_.console == adapters::ConsoleId::PlayStation && port < controllerTypes_.size()) {
        for (const auto& [name, id] : controllerTypes_[port]) {
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) { return std::tolower(ch); });
            if (lower.find("dualshock") != std::string::npos) return id;
        }
    }
    return fallback;
}
unsigned LibretroHost::discCount() const {
    std::lock_guard lock(coreMutex_);
    return backend_ && diskControl_.get_num_images ? diskControl_.get_num_images() : 0;
}
unsigned LibretroHost::currentDisc() const {
    std::lock_guard lock(coreMutex_);
    return backend_ && diskControl_.get_image_index ? diskControl_.get_image_index() : 0;
}
std::string LibretroHost::discLabel(unsigned index) const {
    std::lock_guard lock(coreMutex_);
    char label[1024] {};
    if (backend_ && diskControl_.get_image_label && diskControl_.get_image_label(index, label, sizeof(label)) && label[0]) return label;
    return "DISC " + std::to_string(index + 1);
}
bool LibretroHost::selectDisc(unsigned index) {
    std::lock_guard lock(coreMutex_);
    if (state_ != HostState::GameLoadedPaused || index >= discCount() || !diskControl_.set_eject_state || !diskControl_.set_image_index) return false;
    const auto previous = currentDisc();
    if (!diskControl_.set_eject_state(true)) return false;
    if (!diskControl_.set_image_index(index)) {
        diskControl_.set_image_index(previous);
        diskControl_.set_eject_state(false);
        return false;
    }
    return diskControl_.set_eject_state(false);
}

bool LibretroHost::requiresContentFile(const std::string& filename) const {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    auto ext = std::filesystem::path(filename).extension().string();
    if (!ext.empty()) ext.erase(0, 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    const auto found = contentFileOverrides_.find(ext);
    return found == contentFileOverrides_.end() ? systemInfo_.need_fullpath : found->second;
}

bool LibretroHost::loadRom(
    const std::string& romPath,
    const std::vector<std::uint8_t>& romBytes,
    std::string* errorOut
) {
    stop();

    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || state_.load() == HostState::Idle) {
        if (errorOut) {
            *errorOut = "Cannot load ROM before loading a core.";
        }
        return false;
    }

    if (state_.load() == HostState::GameLoadedPaused || state_.load() == HostState::Running) {
        unloadGameLocked();
    }

    if (romPath.empty() && romBytes.empty()) {
        if (errorOut) {
            *errorOut = "ROM path and ROM buffer are both empty.";
        }
        return false;
    }

    loadedRomBuffer_ = requiresContentFile(romPath) ? std::vector<std::uint8_t> {} : romBytes;
    loadedRomFullPath_ = romPath;
    {
        const std::filesystem::path fsPath { romPath };
        loadedRomDir_ = fsPath.has_parent_path() ? fsPath.parent_path().string() : "";
        loadedRomName_ = fsPath.stem().string();
        std::string ext = fsPath.extension().string();
        if (!ext.empty() && ext.front() == '.') {
            ext.erase(ext.begin());
        }
        loadedRomExt_ = std::move(ext);
    }

    std::memset(&gameInfoExt_, 0, sizeof(gameInfoExt_));
    gameInfoExt_.full_path = loadedRomFullPath_.empty() ? nullptr : loadedRomFullPath_.c_str();
    gameInfoExt_.archive_path = nullptr;
    gameInfoExt_.archive_file = nullptr;
    gameInfoExt_.dir = loadedRomDir_.c_str();
    gameInfoExt_.name = loadedRomName_.c_str();
    gameInfoExt_.ext = loadedRomExt_.c_str();
    gameInfoExt_.meta = nullptr;
    gameInfoExt_.data = loadedRomBuffer_.empty() ? nullptr : loadedRomBuffer_.data();
    gameInfoExt_.size = loadedRomBuffer_.size();
    gameInfoExt_.file_in_archive = false;
    gameInfoExt_.persistent_data = true;
    hasGameInfoExt_ = !loadedRomBuffer_.empty();

    retro_game_info gameInfo {};
    gameInfo.path = loadedRomFullPath_.empty() ? nullptr : loadedRomFullPath_.c_str();
    if (!loadedRomBuffer_.empty()) {
        gameInfo.data = loadedRomBuffer_.data();
        gameInfo.size = loadedRomBuffer_.size();
    }
    gameInfo.meta = nullptr;

    videoBuffer_.clear();
    audioBuffer_.clear();
    emulatedFrames_.store(0);
    shutdownRequested_.store(false);
    hardwareError_.clear();

    if (!backend_->api().retro_load_game(&gameInfo)) {
        hardware_.reset();
        if (errorOut) {
            *errorOut = hardwareError_.empty() ? "Core rejected ROM: " + romPath : hardwareError_;
        }
        return false;
    }

    std::memset(&avInfo_, 0, sizeof(avInfo_));
    backend_->api().retro_get_system_av_info(&avInfo_);
    if (!initializeHardware(errorOut)) {
        auto binding = bindHardware();
        backend_->api().retro_unload_game();
        binding.reset();
        hardware_.reset();
        return false;
    }

    const unsigned region = backend_->api().retro_get_region();
    timingInfo_.detectedRegion = (region == RETRO_REGION_PAL) ? adapters::Region::Pal : adapters::Region::Ntsc;
    timingInfo_.fps = avInfo_.timing.fps > 1.0
        ? avInfo_.timing.fps
        : (timingInfo_.detectedRegion == adapters::Region::Pal ? coreDescriptor_.palFps : coreDescriptor_.ntscFps);
    timingInfo_.sampleRateHz = avInfo_.timing.sample_rate > 1000.0 ? avInfo_.timing.sample_rate : 44100.0;
    timingInfo_.baseWidth = avInfo_.geometry.base_width > 0 ? avInfo_.geometry.base_width : 256;
    timingInfo_.baseHeight = avInfo_.geometry.base_height > 0 ? avInfo_.geometry.base_height : 240;
    timingInfo_.aspectRatio = avInfo_.geometry.aspect_ratio > 0.0f
        ? avInfo_.geometry.aspect_ratio
        : (static_cast<float>(timingInfo_.baseWidth) / static_cast<float>(timingInfo_.baseHeight));
    publishTimingInfo();

    const std::uint8_t ports = adapter_ ? adapter_->profile().maxPorts : 2;
    for (unsigned port = 0; port < ports; ++port) {
        backend_->api().retro_set_controller_port_device(port, RETRO_DEVICE_JOYPAD);
    }

    state_.store(HostState::GameLoadedPaused);
    return true;
}

void LibretroHost::unloadRom() {
    stop();

    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_) {
        return;
    }
    unloadGameLocked();
    activeCheatGroups_.clear();
    loadedRomBuffer_.clear();
    hasGameInfoExt_ = false;
    videoBuffer_.clear();
    audioBuffer_.clear();
}

void LibretroHost::unloadCore() {
    unloadRom();

    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (backend_) {
        if (state_.load() != HostState::Idle) {
            backend_->api().retro_deinit();
        }
        backend_.reset();
    }
    fileSystemBridge_.reset();
    vfsNegotiated_ = false;
    diskControl_ = {};
    controllerTypes_.clear();
    adapter_ = nullptr;
    state_.store(HostState::Idle);

    std::lock_guard<std::mutex> activeLock(gActiveHostMutex);
    if (gActiveHost == this) {
        gActiveHost = nullptr;
    }
}

bool LibretroHost::start() {
    if (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running) {
        return false;
    }

    std::lock_guard<std::mutex> lock(threadStateMutex_);
    threadStopRequested_ = false;
    threadPaused_ = false;
    if (!threadAlive_) {
        threadAlive_ = true;
        executionThread_ = std::thread(&LibretroHost::executionThreadLoop, this);
    }
    state_.store(HostState::Running);
    threadCv_.notify_all();
    return true;
}

void LibretroHost::pause() {
    {
        std::lock_guard<std::mutex> lock(threadStateMutex_);
        threadPaused_ = true;
    }
    threadCv_.notify_all();
    // Synchronize with any in-flight retro_run() call so pause is immediate and deterministic.
    std::lock_guard<std::recursive_mutex> coreLock(coreMutex_);
    if (state_.load() == HostState::Running) {
        state_.store(HostState::GameLoadedPaused);
    }
}

void LibretroHost::resume() {
    if (state_.load() != HostState::GameLoadedPaused) {
        return;
    }
    start();
}

void LibretroHost::stop() {
    {
        std::lock_guard<std::mutex> lock(threadStateMutex_);
        if (!threadAlive_) {
            if (state_.load() == HostState::Running) {
                state_.store(HostState::GameLoadedPaused);
            }
            return;
        }
        threadStopRequested_ = true;
        threadPaused_ = true;
    }
    threadCv_.notify_all();

    if (executionThread_.joinable()) {
        executionThread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(threadStateMutex_);
        threadAlive_ = false;
        threadStopRequested_ = false;
    }
    if (state_.load() == HostState::Running) {
        state_.store(HostState::GameLoadedPaused);
    }
}

bool LibretroHost::stepSingleFrame() {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        return false;
    }
    auto binding = bindHardware();
    if (hardware_ && !binding) return false;
    backend_->api().retro_run();
    emulatedFrames_.fetch_add(1);
    return true;
}

bool LibretroHost::reset() {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        return false;
    }
    auto binding = bindHardware();
    if (hardware_ && !binding) return false;
    backend_->api().retro_reset();
    // Automatically reapply active cheats after restart.
    applyStoredCheatsLocked(nullptr);
    return true;
}

bool LibretroHost::applyCheatGroups(
    const std::vector<adapters::CheatGroup>& groups,
    std::vector<std::string>* errors
) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    activeCheatGroups_ = groups;
    if (!backend_ || !adapter_ ||
        (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        if (errors) {
            errors->push_back("Cannot apply cheats before a game is loaded.");
        }
        return false;
    }
    applyStoredCheatsLocked(errors);
    return true;
}

void LibretroHost::applyStoredCheatsLocked(std::vector<std::string>* errors) {
    if (!backend_ || !adapter_) {
        return;
    }
    // Always reset first because cores like FCEUmm ignore the `enabled` flag in retro_cheat_set.
    backend_->api().retro_cheat_reset();
    const auto commands = adapter_->translateCheatGroups(activeCheatGroups_, errors);
    for (const auto& cmd : commands) {
        if (cmd.enabled) {
            backend_->api().retro_cheat_set(cmd.index, true, cmd.coreCode.c_str());
        }
    }
}

std::vector<std::uint8_t> LibretroHost::serializeState(std::string* errorOut) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        if (errorOut) {
            *errorOut = "No game loaded for state serialization.";
        }
        return {};
    }

    auto binding = bindHardware();
    if (hardware_ && !binding) {
        if (errorOut) *errorOut = hardwareError_;
        return {};
    }
    const std::size_t size = backend_->api().retro_serialize_size();
    if (size == 0) {
        if (errorOut) {
            *errorOut = "Core reported zero save state size.";
        }
        return {};
    }

    std::vector<std::uint8_t> buffer(size, 0);
    if (!backend_->api().retro_serialize(buffer.data(), buffer.size())) {
        if (errorOut) {
            *errorOut = "Core failed to serialize save state.";
        }
        return {};
    }
    return buffer;
}

bool LibretroHost::unserializeState(const std::vector<std::uint8_t>& state, std::string* errorOut) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        if (errorOut) {
            *errorOut = "No game loaded for state deserialization.";
        }
        return false;
    }
    if (state.empty()) {
        if (errorOut) {
            *errorOut = "Save state buffer is empty.";
        }
        return false;
    }
    auto binding = bindHardware();
    if (hardware_ && !binding) {
        if (errorOut) *errorOut = hardwareError_;
        return false;
    }
    if (!backend_->api().retro_unserialize(state.data(), state.size())) {
        if (errorOut) {
            *errorOut = "Core rejected save state (incompatible size or version).";
        }
        return false;
    }
    // Reapply enabled cheats after loading a state.
    applyStoredCheatsLocked(nullptr);
    return true;
}

std::vector<std::uint8_t> LibretroHost::readSaveRam() const {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        return {};
    }
    const std::size_t size = backend_->api().retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    const void* data = backend_->api().retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!data || size == 0) {
        return {};
    }
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return std::vector<std::uint8_t>(bytes, bytes + size);
}

bool LibretroHost::writeSaveRam(const std::vector<std::uint8_t>& ram) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (!backend_ || (state_.load() != HostState::GameLoadedPaused && state_.load() != HostState::Running)) {
        return false;
    }
    const std::size_t size = backend_->api().retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    void* data = backend_->api().retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!data || size == 0 || ram.empty()) {
        return false;
    }
    const std::size_t copySize = std::min(size, ram.size());
    std::memcpy(data, ram.data(), copySize);
    return true;
}

std::vector<CoreOptionInfo> LibretroHost::coreOptionDefinitions() const {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    auto result = optionDefinitions_;
    for (auto& option : result) {
        const auto it = coreOptions_.find(option.key);
        if (it != coreOptions_.end()) option.currentValue = it->second;
    }
    return result;
}

void LibretroHost::setCoreOption(const std::string& key, const std::string& value) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (coreDescriptor_.coreId == "mupen64plus_next" && key == "mupen64plus-ThreadedRenderer" && value != "False") {
        emitLog(RETRO_LOG_ERROR, "Next's extra renderer thread is unavailable with the offscreen context");
        return;
    }
    coreOptions_[key] = value;
    optionsDirty_ = true;
}

void LibretroHost::setControllerPortDevice(unsigned port, unsigned device) {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    if (backend_ && state_.load() != HostState::Idle) {
        backend_->api().retro_set_controller_port_device(port, device);
    }
}

HostState LibretroHost::state() const noexcept {
    return state_.load();
}

CoreTimingInfo LibretroHost::timingInfo() const {
    std::lock_guard<std::mutex> lock(timingMutex_);
    return publishedTimingInfo_;
}

void LibretroHost::publishTimingInfo() {
    std::lock_guard<std::mutex> lock(timingMutex_);
    publishedTimingInfo_ = timingInfo_;
}

std::string LibretroHost::coreVersion() const {
    std::lock_guard<std::recursive_mutex> lock(coreMutex_);
    return backend_ && systemInfo_.library_version ? systemInfo_.library_version : "";
}

bool LibretroHost::isShutdownRequested() const noexcept {
    return shutdownRequested_.load();
}

std::uint64_t LibretroHost::emulatedFrameCount() const noexcept {
    return emulatedFrames_.load();
}

void LibretroHost::executionThreadLoop() {
    using Clock = std::chrono::steady_clock;
    auto nextDeadline = Clock::now();

    for (;;) {
        {
            std::unique_lock<std::mutex> lock(threadStateMutex_);
            threadCv_.wait(lock, [this] { return threadStopRequested_ || !threadPaused_; });
            if (threadStopRequested_) {
                return;
            }
        }

        double targetFps = 60.0988138974405;
        {
            std::lock_guard<std::recursive_mutex> coreLock(coreMutex_);
            if (backend_ && state_.load() == HostState::Running) {
                targetFps = timingInfo_.fps > 1.0 ? timingInfo_.fps : 60.0;
                auto binding = bindHardware();
                if (hardware_ && !binding) return;
                backend_->api().retro_run();
                if (shutdownRequested_.load()) return;
                emulatedFrames_.fetch_add(1);
            } else {
                continue;
            }
        }

        const auto frameDuration = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / targetFps)
        );
        const auto now = Clock::now();
        nextDeadline += frameDuration;
        if (nextDeadline < now - frameDuration * 4) {
            // Avoid catch-up bursts after OS suspend or debugger pause.
            nextDeadline = now;
        }
        if (nextDeadline > now) {
            std::unique_lock<std::mutex> lock(threadStateMutex_);
            threadCv_.wait_until(lock, nextDeadline, [this] {
                return threadStopRequested_ || threadPaused_;
            });
            if (threadStopRequested_) {
                return;
            }
            if (threadPaused_) {
                nextDeadline = Clock::now();
            }
        }
    }
}

bool LibretroHost::environmentThunk(unsigned cmd, void* data) {
    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }

    return host ? host->handleEnvironment(cmd, data) : false;
}

std::uintptr_t LibretroHost::hardwareFramebufferThunk() {
    std::lock_guard<std::mutex> lock(gActiveHostMutex);
    return gActiveHost && gActiveHost->hardware_ ? gActiveHost->hardware_->context.framebuffer() : 0;
}

retro_proc_address_t LibretroHost::hardwareProcThunk(const char* name) {
    std::lock_guard<std::mutex> lock(gActiveHostMutex);
    return gActiveHost && gActiveHost->hardware_ ? gActiveHost->hardware_->context.getProcAddress(name) : nullptr;
}

void LibretroHost::videoRefreshThunk(
    const void* data,
    unsigned width,
    unsigned height,
    std::size_t pitch
) {
    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }
    if (host) {
        host->handleVideoRefresh(data, width, height, pitch);
    }
}

void LibretroHost::audioSampleThunk(std::int16_t left, std::int16_t right) {
    const std::int16_t frame[2] = { left, right };
    audioSampleBatchThunk(frame, 1);
}

std::size_t LibretroHost::audioSampleBatchThunk(const std::int16_t* data, std::size_t frames) {
    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }
    if (host) {
        host->handleAudioBatch(data, frames);
    }
    return frames;
}

void LibretroHost::inputPollThunk() {
    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }
    if (host) {
        host->handleInputPoll();
    }
}

std::int16_t LibretroHost::inputStateThunk(
    unsigned port,
    unsigned device,
    unsigned index,
    unsigned id
) {
    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }
    return host ? host->handleInputState(port, device, index, id) : 0;
}

void LibretroHost::logPrintfThunk(enum retro_log_level level, const char* fmt, ...) {
    if (!fmt) {
        return;
    }
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    LibretroHost* host = nullptr;
    {
        std::lock_guard<std::mutex> lock(gActiveHostMutex);
        host = gActiveHost;
    }
    if (host) {
        host->emitLog(static_cast<int>(level), buffer);
    }
}

bool LibretroHost::handleEnvironment(unsigned cmd, void* data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_HW_RENDER:
        return configureHardware(static_cast<retro_hw_render_callback*>(data));
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        if (!data) return false;
        *static_cast<retro_hw_context_type*>(data) =
#if defined(__APPLE__) && !defined(__ENVIRONMENT_TV_OS_VERSION_MIN_REQUIRED__) && !defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
            RETRO_HW_CONTEXT_OPENGL_CORE;
#else
            RETRO_HW_CONTEXT_OPENGLES3;
#endif
        return KIT2D_HAS_OFFSCREEN_GL;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        if (!data) {
            return false;
        }
        const auto fmt = *static_cast<const retro_pixel_format*>(data);
        if (fmt == RETRO_PIXEL_FORMAT_0RGB1555 ||
            fmt == RETRO_PIXEL_FORMAT_XRGB8888 ||
            fmt == RETRO_PIXEL_FORMAT_RGB565) {
            pixelFormat_ = fmt;
            return true;
        }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: {
        if (!data) {
            return false;
        }
        *static_cast<const char**>(data) =
            config_.systemDirectory.empty() ? nullptr : config_.systemDirectory.c_str();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: {
        if (!data) {
            return false;
        }
        *static_cast<const char**>(data) =
            config_.saveDirectory.empty() ? nullptr : config_.saveDirectory.c_str();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY: {
        if (!data) {
            return false;
        }
        *static_cast<const char**>(data) =
            config_.systemDirectory.empty() ? nullptr : config_.systemDirectory.c_str();
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        if (!data) {
            return false;
        }
        auto* var = static_cast<retro_variable*>(data);
        if (!var->key) {
            return false;
        }
        const auto it = coreOptions_.find(var->key);
        if (it != coreOptions_.end()) {
            var->value = it->second.c_str();
            return true;
        }
        var->value = nullptr;
        return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: {
        if (!data) {
            return false;
        }
        *static_cast<bool*>(data) = optionsDirty_;
        optionsDirty_ = false;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        optionDefinitions_.clear();
        if (!data) return true;
        for (auto* var = static_cast<const retro_variable*>(data); var->key && var->value; ++var) {
            const std::string text = var->value;
            const auto semi = text.find(';');
            if (semi == std::string::npos) continue;
            CoreOptionInfo info;
            info.key = var->key;
            info.label = text.substr(0, semi);
            auto start = text.find_first_not_of(' ', semi + 1);
            while (start != std::string::npos && start < text.size()) {
                const auto end = text.find('|', start);
                const auto value = text.substr(start, end == std::string::npos ? end : end - start);
                info.values.emplace_back(value, value);
                start = end == std::string::npos ? end : end + 1;
            }
            if (!info.values.empty() && !coreOptions_.contains(info.key)) {
                coreOptions_[info.key] = info.values.front().first;
            }
            optionDefinitions_.push_back(std::move(info));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        if (!data) return false;
        *static_cast<unsigned*>(data) = 2;
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
        const retro_core_options_v2* opts = nullptr;
        if (data) {
            opts = cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2
                ? static_cast<const retro_core_options_v2*>(data)
                : static_cast<const retro_core_options_v2_intl*>(data)->us;
        }
        optionDefinitions_.clear();
        if (!opts || !opts->definitions) return true;
        for (auto* def = opts->definitions; def->key; ++def) {
            CoreOptionInfo info;
            info.key = def->key;
            info.label = def->desc ? def->desc : def->key;
            info.description = def->info ? def->info : "";
            if (def->category_key) info.category = def->category_key;
            for (const auto& value : def->values) {
                if (!value.value) break;
                info.values.emplace_back(value.value, value.label ? value.label : value.value);
            }
            if (!coreOptions_.contains(info.key)) {
                coreOptions_[info.key] = def->default_value ? def->default_value :
                    (info.values.empty() ? "" : info.values.front().first);
            }
            optionDefinitions_.push_back(std::move(info));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
        optionDefinitions_.clear();
        if (!data) return true;
        const auto* defs = cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS
            ? static_cast<const retro_core_option_definition*>(data)
            : static_cast<const retro_core_options_intl*>(data)->us;
        if (!defs) return true;
        for (; defs->key; ++defs) {
            CoreOptionInfo info;
            info.key = defs->key;
            info.label = defs->desc ? defs->desc : defs->key;
            info.description = defs->info ? defs->info : "";
            for (const auto& value : defs->values) {
                if (!value.value) break;
                info.values.emplace_back(value.value, value.label ? value.label : value.value);
            }
            if (!coreOptions_.contains(info.key)) {
                coreOptions_[info.key] = defs->default_value ? defs->default_value :
                    (info.values.empty() ? "" : info.values.front().first);
            }
            optionDefinitions_.push_back(std::move(info));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: {
        if (!data) {
            return false;
        }
        auto* cb = static_cast<retro_log_callback*>(data);
        cb->log = &LibretroHost::logPrintfThunk;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE: {
        contentFileOverrides_.clear();
        if (!data) return true;
        const auto* overrides = static_cast<const retro_system_content_info_override*>(data);
        for (; overrides->extensions; ++overrides) {
            std::istringstream extensions(overrides->extensions);
            std::string ext;
            while (std::getline(extensions, ext, '|')) {
                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                contentFileOverrides_[ext] = overrides->need_fullpath;
            }
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT: {
        if (!data || !hasGameInfoExt_) {
            return false;
        }
        *static_cast<const retro_game_info_ext**>(data) = &gameInfoExt_;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: {
        if (data) {
            *static_cast<bool*>(data) = true;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_OVERSCAN: {
        if (data) {
            *static_cast<bool*>(data) = false;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        if (!data) {
            return false;
        }
        const auto* geom = static_cast<const retro_game_geometry*>(data);
        if (!resizeHardware(geom->base_width, geom->base_height)) return false;
        avInfo_.geometry = *geom;
        timingInfo_.baseWidth = geom->base_width > 0 ? geom->base_width : timingInfo_.baseWidth;
        timingInfo_.baseHeight = geom->base_height > 0 ? geom->base_height : timingInfo_.baseHeight;
        if (geom->aspect_ratio > 0.0f) {
            timingInfo_.aspectRatio = geom->aspect_ratio;
        }
        publishTimingInfo();
        return true;
    }
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
        if (!data) {
            return false;
        }
        const auto* updated = static_cast<const retro_system_av_info*>(data);
        if (!resizeHardware(updated->geometry.max_width, updated->geometry.max_height)) return false;
        avInfo_ = *updated;
        if (avInfo_.timing.fps > 1.0) {
            timingInfo_.fps = avInfo_.timing.fps;
        }
        if (avInfo_.timing.sample_rate > 1000.0) {
            timingInfo_.sampleRateHz = avInfo_.timing.sample_rate;
        }
        if (avInfo_.geometry.base_width > 0) {
            timingInfo_.baseWidth = avInfo_.geometry.base_width;
        }
        if (avInfo_.geometry.base_height > 0) {
            timingInfo_.baseHeight = avInfo_.geometry.base_height;
        }
        if (avInfo_.geometry.aspect_ratio > 0.0f) {
            timingInfo_.aspectRatio = avInfo_.geometry.aspect_ratio;
        }
        publishTimingInfo();
        return true;
    }
    case RETRO_ENVIRONMENT_SHUTDOWN:
        emitLog(RETRO_LOG_WARN, "Core requested emulation shutdown");
        shutdownRequested_.store(true);
        return true;
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
        return true;
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        auto* info = static_cast<retro_vfs_interface_info*>(data);
        if (!info || info->required_interface_version > 4 || !fileSystemBridge_) return false;
        info->required_interface_version = 4;
        info->iface = fileSystemBridge_->interface();
        vfsNegotiated_ = true;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
        if (!data) return false;
        *static_cast<unsigned*>(data) = 1;
        return true;
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE: {
        if (!data) return false;
        const auto& d = *static_cast<retro_disk_control_callback*>(data);
        diskControl_ = {};
        diskControl_.set_eject_state = d.set_eject_state;
        diskControl_.get_eject_state = d.get_eject_state;
        diskControl_.get_image_index = d.get_image_index;
        diskControl_.set_image_index = d.set_image_index;
        diskControl_.get_num_images = d.get_num_images;
        diskControl_.replace_image_index = d.replace_image_index;
        diskControl_.add_image_index = d.add_image_index;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
        if (!data) return false;
        diskControl_ = *static_cast<retro_disk_control_ext_callback*>(data);
        return true;
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO: {
        controllerTypes_.clear();
        const auto* ports = static_cast<const retro_controller_info*>(data);
        if (!ports) return true;
        for (unsigned port = 0; port < 16 && ports[port].types; ++port) {
            auto& types = controllerTypes_.emplace_back();
            for (unsigned i = 0; i < ports[port].num_types; ++i)
                types.emplace_back(ports[port].types[i].desc ? ports[port].types[i].desc : "", ports[port].types[i].id);
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_ROTATION:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
        return true;
    default:
        return false;
    }
}

void LibretroHost::handleVideoRefresh(
    const void* data,
    unsigned width,
    unsigned height,
    std::size_t pitch
) {
    if (data == RETRO_HW_FRAME_BUFFER_VALID) {
        captureHardwareFrame(width, height);
        return;
    }
    videoBuffer_.submitLibretroFrame(
        data,
        width,
        height,
        pitch,
        pixelFormat_,
        timingInfo_.aspectRatio
    );
}

void LibretroHost::handleAudioBatch(const std::int16_t* data, std::size_t frames) {
    audioBuffer_.pushFrames(data, frames);
}

void LibretroHost::handleInputPoll() {
    if (inputCallbacks_.onPoll) {
        inputCallbacks_.onPoll();
    }
}

std::int16_t LibretroHost::handleInputState(
    unsigned port,
    unsigned device,
    unsigned index,
    unsigned id
) {
    if (inputCallbacks_.queryState) {
        if (coreDescriptor_.coreId == "clownmdemu" && device == RETRO_DEVICE_JOYPAD) {
            const auto canonical = [](unsigned button) {
                switch (button) {
                case RETRO_DEVICE_ID_JOYPAD_Y: return unsigned(RETRO_DEVICE_ID_JOYPAD_B);
                case RETRO_DEVICE_ID_JOYPAD_B: return unsigned(RETRO_DEVICE_ID_JOYPAD_A);
                case RETRO_DEVICE_ID_JOYPAD_A: return unsigned(RETRO_DEVICE_ID_JOYPAD_R);
                case RETRO_DEVICE_ID_JOYPAD_L: return unsigned(RETRO_DEVICE_ID_JOYPAD_Y);
                case RETRO_DEVICE_ID_JOYPAD_R: return unsigned(RETRO_DEVICE_ID_JOYPAD_L);
                default: return button;
                }
            };
            if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
                unsigned mask = 0;
                for (unsigned button = 0; button < 16; ++button)
                    if (inputCallbacks_.queryState(port, device, index, canonical(button)))
                        mask |= 1u << button;
                return static_cast<std::int16_t>(mask);
            }
            id = canonical(id);
        }
        return inputCallbacks_.queryState(port, device, index, id);
    }
    return 0;
}

void LibretroHost::emitLog(int level, const std::string& message) {
    if (logger_) {
        logger_(level, message);
        return;
    }
    const auto text = coreDescriptor_.coreId + ": " + message;
    if (level >= RETRO_LOG_ERROR) kit2d::logError(text.c_str());
    else if (level == RETRO_LOG_WARN) kit2d::logWarning(text.c_str());
    else if (level == RETRO_LOG_INFO) kit2d::logInfo(text.c_str());
}

} // namespace retroblast::host
