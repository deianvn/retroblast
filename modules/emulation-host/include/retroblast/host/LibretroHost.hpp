#pragma once

#include "retroblast/adapters/ConsoleAdapter.hpp"
#include "retroblast/host/AudioRingBuffer.hpp"
#include "retroblast/host/CoreBackend.hpp"
#include "retroblast/host/VideoBuffer.hpp"
#include <kit2d/core/OffscreenGlContext.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace kitfs { class FileSystem; class Resource; }

namespace retroblast::host {
class CoreFileSystem;

struct HostConfig {
    kitfs::FileSystem* fileSystem { nullptr };
    std::string systemDirectory;
    std::string saveDirectory;
    adapters::Region preferredRegion { adapters::Region::Auto };
    std::vector<adapters::CoreOption> optionOverrides;
    std::size_t audioRingCapacityFrames { 16384 };
};

struct CoreTimingInfo {
    double fps { 60.0988138974405 };
    double sampleRateHz { 44100.0 };
    unsigned baseWidth { 256 };
    unsigned baseHeight { 240 };
    float aspectRatio { 4.0f / 3.0f };
    adapters::Region detectedRegion { adapters::Region::Ntsc };
};

struct CoreOptionInfo {
    std::string key;
    std::string label;
    std::string description;
    std::string category;
    std::vector<std::pair<std::string, std::string>> values; // value, display label
    std::string currentValue;
};

struct InputCallbacks {
    std::function<void()> onPoll;
    std::function<std::int16_t(unsigned port, unsigned device, unsigned index, unsigned id)> queryState;
};

enum class HostState : std::uint8_t {
    Idle = 0,
    CoreLoaded,
    GameLoadedPaused,
    Running,
};

class LibretroHost {
public:
    LibretroHost();
    ~LibretroHost();

    LibretroHost(const LibretroHost&) = delete;
    LibretroHost& operator=(const LibretroHost&) = delete;

    void setInputCallbacks(InputCallbacks callbacks);
    void setLogCallback(std::function<void(int level, const std::string& message)> logger);

    bool loadCore(
        std::unique_ptr<CoreBackend> backend,
        const adapters::ConsoleAdapter& adapter,
        const adapters::CoreDescriptor& coreDescriptor,
        const HostConfig& config,
        std::string* errorOut = nullptr
    );

    std::optional<std::string> resourcePath(const kitfs::Resource& resource);
    bool requiresContentFile(const std::string& filename) const;
    bool loadRom(
        const std::string& romPath,
        const std::vector<std::uint8_t>& romBytes,
        std::string* errorOut = nullptr
    );

    void unloadRom();
    void unloadCore();

    // Execution lifecycle on a dedicated controlled thread (decoupled from UI/kit2d loop).
    bool start();
    void pause();
    void resume();
    void stop();

    // Deterministic single-frame execution (for unit tests or frame advance when paused).
    bool stepSingleFrame();

    bool reset();
    unsigned discCount() const;
    unsigned currentDisc() const;
    std::string discLabel(unsigned index) const;
    bool selectDisc(unsigned index);
    unsigned preferredControllerDevice(unsigned port, unsigned fallback) const;

    bool applyCheatGroups(
        const std::vector<adapters::CheatGroup>& groups,
        std::vector<std::string>* errors = nullptr
    );

    std::vector<std::uint8_t> serializeState(std::string* errorOut = nullptr);
    bool unserializeState(const std::vector<std::uint8_t>& state, std::string* errorOut = nullptr);

    std::vector<std::uint8_t> readSaveRam() const;
    bool writeSaveRam(const std::vector<std::uint8_t>& ram);

    std::vector<CoreOptionInfo> coreOptionDefinitions() const;
    void setCoreOption(const std::string& key, const std::string& value);
    void setControllerPortDevice(unsigned port, unsigned device);

    HostState state() const noexcept;
    CoreTimingInfo timingInfo() const;
    std::string coreVersion() const;
    bool isShutdownRequested() const noexcept;
    std::uint64_t emulatedFrameCount() const noexcept;

    VideoBuffer& videoBuffer() noexcept { return videoBuffer_; }
    const VideoBuffer& videoBuffer() const noexcept { return videoBuffer_; }
    AudioRingBuffer& audioBuffer() noexcept { return audioBuffer_; }
    const AudioRingBuffer& audioBuffer() const noexcept { return audioBuffer_; }

private:
    static bool environmentThunk(unsigned cmd, void* data);
    static void videoRefreshThunk(const void* data, unsigned width, unsigned height, std::size_t pitch);
    static void audioSampleThunk(std::int16_t left, std::int16_t right);
    static std::size_t audioSampleBatchThunk(const std::int16_t* data, std::size_t frames);
    static void inputPollThunk();
    static std::int16_t inputStateThunk(unsigned port, unsigned device, unsigned index, unsigned id);
    static void logPrintfThunk(enum retro_log_level level, const char* fmt, ...);
    static std::uintptr_t hardwareFramebufferThunk();
    static retro_proc_address_t hardwareProcThunk(const char* name);
    bool configureHardware(retro_hw_render_callback* callback);
    bool initializeHardware(std::string* errorOut);
    bool resizeHardware(unsigned width, unsigned height);
    void captureHardwareFrame(unsigned width, unsigned height);
    std::unique_ptr<kit2d::OffscreenGlContext::Binding> bindHardware();
    void unloadGameLocked();
    struct HardwareVideo;
    std::unique_ptr<HardwareVideo> hardware_;
    std::string hardwareError_;

    bool handleEnvironment(unsigned cmd, void* data);
    void handleVideoRefresh(const void* data, unsigned width, unsigned height, std::size_t pitch);
    void handleAudioBatch(const std::int16_t* data, std::size_t frames);
    void handleInputPoll();
    std::int16_t handleInputState(unsigned port, unsigned device, unsigned index, unsigned id);
    void emitLog(int level, const std::string& message);

    void applyStoredCheatsLocked(std::vector<std::string>* errors);
    void executionThreadLoop();
    void stopThreadLocked();

    mutable std::recursive_mutex coreMutex_;
    std::mutex threadStateMutex_;
    std::condition_variable threadCv_;
    std::thread executionThread_;
    bool threadStopRequested_ { false };
    bool threadPaused_ { true };
    bool threadAlive_ { false };

    std::unique_ptr<CoreBackend> backend_;
    const adapters::ConsoleAdapter* adapter_ { nullptr };
    adapters::CoreDescriptor coreDescriptor_ {};
    HostConfig config_ {};
    std::unique_ptr<CoreFileSystem> fileSystemBridge_;
    bool vfsNegotiated_ { false };
    retro_disk_control_ext_callback diskControl_ {};
    std::vector<std::vector<std::pair<std::string, unsigned>>> controllerTypes_;
    std::unordered_map<std::string, std::string> coreOptions_;
    std::vector<CoreOptionInfo> optionDefinitions_;
    std::unordered_map<std::string, bool> contentFileOverrides_;
    bool optionsDirty_ { false };

    retro_system_info systemInfo_ {};
    retro_system_av_info avInfo_ {};
    retro_pixel_format pixelFormat_ { RETRO_PIXEL_FORMAT_0RGB1555 };
    CoreTimingInfo timingInfo_ {};
    // UI reads must not wait for retro_run(), which can exceed a frame budget.
    mutable std::mutex timingMutex_;
    CoreTimingInfo publishedTimingInfo_ {};
    void publishTimingInfo();

    std::vector<std::uint8_t> loadedRomBuffer_;
    std::string loadedRomFullPath_;
    std::string loadedRomDir_;
    std::string loadedRomName_;
    std::string loadedRomExt_;
    retro_game_info_ext gameInfoExt_ {};
    bool hasGameInfoExt_ { false };

    std::atomic<HostState> state_ { HostState::Idle };
    std::atomic<bool> shutdownRequested_ { false };
    std::atomic<std::uint64_t> emulatedFrames_ { 0 };

    std::vector<adapters::CheatGroup> activeCheatGroups_;
    InputCallbacks inputCallbacks_ {};
    std::function<void(int, const std::string&)> logger_;

    VideoBuffer videoBuffer_;
    AudioRingBuffer audioBuffer_;
};

} // namespace retroblast::host
