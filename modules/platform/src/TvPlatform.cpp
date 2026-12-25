#include "retroblast/platform/TvPlatform.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace retroblast::platform {
TvPlatform::TvPlatform() = default;

TvPlatform::~TvPlatform() {
    shutdown();
}

bool TvPlatform::initialize(
    const TvPlatformConfig& config,
    input::DeviceRegistry& registry,
    std::string* errorOut
) {
    shutdown();

    try {
        kit_ = std::make_unique<kit2d::Kit>(kit2d::Flags::INIT_VIDEO | kit2d::Flags::INIT_AUDIO |
            kit2d::Flags::INIT_GAMECONTROLLER | kit2d::Flags::INIT_EVENTS | kit2d::Flags::INIT_BACKGROUND_GAMEPADS);
        window_ = std::make_unique<kit2d::Window>(kit2d::WindowConfig {
            config.windowTitle, config.initialWidth, config.initialHeight, config.fullscreen, config.hidden
        });
    } catch (const std::exception& ex) {
        if (errorOut) {
            *errorOut = ex.what();
        }
        shutdown();
        return false;
    }

    PlatformFrameEvents initial;
    for (const auto& info : window_->controllers()) connectController(info, registry, initial);
    syncKeyboards(registry, initial, kit2d::hasKeyboard());
    return true;
}

void TvPlatform::shutdown() {
    closeAudio();
    emulatorTexture_ = {};
    axisHighState_.clear();
    lastHatState_.clear();
    navigationOnlyDevices_.clear();
    controllerVisibilityChanged_ = false;
    sentRemoteNavigationEnabled_.reset();
    remoteNavigationState_ = {};
    nextKeyboardCheck_ = 0;
    window_.reset();
    kit_.reset();
}

PlatformFrameEvents TvPlatform::pollEvents(input::DeviceRegistry& registry, bool editing, KeyboardInputMode mode) {
    PlatformFrameEvents events;
    events.input = window_->pollEvents();
    pollRemoteKeys(events);
    synchronizeControllerVisibility(registry, events);
#ifdef __ANDROID__
    const auto now = kit2d::ticks();
    if (now >= nextKeyboardCheck_) {
        syncKeyboards(registry, events, kit2d::hasKeyboard());
        nextKeyboardCheck_ = now + 500;
    }
#endif
    for (const auto& event : events.input.controls) {
        if (const auto* window = std::get_if<kit2d::WindowEvent>(&event)) {
            if (*window == kit2d::WindowEvent::FocusLost) {
                releaseKeys(registry, events);
                for (auto& [id, directions] : navigationOnlyDevices_) {
                    directions.fill(false);
                    axisHighState_[id].fill(false);
                    lastHatState_.erase(id);
                }
                for (unsigned key = 0; key < 256; ++key)
                    handleRemoteKey(static_cast<std::uint8_t>(key), false, events);
            }
            else if (*window == kit2d::WindowEvent::KeyboardChanged)
                syncKeyboards(registry, events, kit2d::hasKeyboard());
        } else if (const auto* key = std::get_if<kit2d::KeyEvent>(&event)) {
            routeKey(*key, mode, editing, registry, events);
        } else {
            routeController(event, registry, events);
        }
    }
    pollUsbControllers(registry, events);
    if (events.input.focused) collectHeldDirections(registry, events);
    return events;
}

kit2d::Point TvPlatform::outputSize() const {
    return window_ ? graphics_.getOutputSize() : kit2d::Point {1280, 720};
}

void TvPlatform::uploadEmulatorFrame(const host::VideoFrame& frame) {
    if (!frame.width || !frame.height || frame.rgbaPixels.empty()) return;
    if (frame.rgbaPixels.size() / 4 / frame.width < frame.height)
        throw std::invalid_argument("Incomplete emulator frame");
    const int width = static_cast<int>(frame.width);
    const int height = static_cast<int>(frame.height);
    const auto size = emulatorTexture_.getSize();
    if (size.x != width || size.y != height) {
        const auto filter = linearFiltering_ ? kit2d::TextureFilter::Linear : kit2d::TextureFilter::Nearest;
        emulatorTexture_ = kit2d::Texture::streaming(width, height, filter);
    }
    emulatorTexture_.updateRgba(frame.rgbaPixels.data(), static_cast<std::size_t>(width) * 4);
}

void TvPlatform::setVideoFiltering(bool linear) {
    linearFiltering_ = linear;
    if (emulatorTexture_)
        emulatorTexture_.setFilter(linear ? kit2d::TextureFilter::Linear : kit2d::TextureFilter::Nearest);
}

void TvPlatform::renderEmulatorFrame(int x, int y, int width, int height) {
    graphics_.draw(emulatorTexture_, {x, y, width, height});
}

bool TvPlatform::configureAudio(double sampleRateHz, std::string* errorOut) {
    if (!std::isfinite(sampleRateHz) || sampleRateHz < 1 ||
        sampleRateHz > static_cast<double>(std::numeric_limits<int>::max()) - 1) {
        const std::string error = "Invalid emulator PCM sample rate";
        if (errorOut) *errorOut = error;
        kit2d::logError(error.c_str());
        return false;
    }
    const int rate = static_cast<int>(std::lround(sampleRateHz));
    if (audioStream_ && audioStream_->sampleRate() == rate) return true;
    closeAudio();
    try {
        audioStream_ = std::make_unique<kit2d::PcmStream>(rate);
        return true;
    } catch (const kit2d::Err& error) {
        if (errorOut) *errorOut = error.what();
        kit2d::logError(error.what());
        return false;
    }
}

void TvPlatform::pumpAudio(host::AudioRingBuffer& ringBuffer) {
    if (!audioStream_ || audioPaused_) return;
    // Limit queued latency to 90 ms on both 50 and 60 Hz displays.
    const auto limit = static_cast<std::size_t>(audioStream_->sampleRate() * 0.090);
    const auto queued = audioStream_->queuedFrames();
    if (queued >= limit) return;
    audioScratch_.resize((limit - queued) * 2);
    const auto frames = ringBuffer.popFrames(audioScratch_.data(), limit - queued);
    if (frames) audioStream_->write(audioScratch_.data(), frames);
}

void TvPlatform::setAudioPaused(bool paused) {
    audioPaused_ = paused;
    if (audioStream_) {
        audioStream_->setPaused(paused);
        if (paused) audioStream_->clear();
    }
}

void TvPlatform::closeAudio() {
    audioStream_.reset();
    audioPaused_ = false;
}

} // namespace retroblast::platform
