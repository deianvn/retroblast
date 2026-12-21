#pragma once

#include "retroblast/host/AudioRingBuffer.hpp"
#include "retroblast/host/VideoBuffer.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/MappingWizard.hpp"

#include <SDL3/SDL.h>
#include <kit2d/core.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace retroblast::platform {

enum class UiCommand : std::uint8_t {
    None = 0,
    Up,
    Down,
    Left,
    Right,
    Select,
    Back,
    Menu,
    Start,
    Quit,
};

struct PlatformUiEvent {
    UiCommand command { UiCommand::None };
    input::DeviceRuntimeId sourceDeviceId { 0 };
    bool fromRemoteOrKeyboard { false };
};

struct PlatformPointerEvent {
    float x { 0.0f };
    float y { 0.0f };
    bool leftClick { false };
    bool rightClick { false };
    int scrollY { 0 };
};

enum class PlatformTouchPhase : std::uint8_t {
    Down = 0,
    Move,
    Up,
    Cancel,
};

struct PlatformTouchEvent {
    PlatformTouchPhase phase { PlatformTouchPhase::Down };
    float x { 0.0f };
    float y { 0.0f };
};

struct PlatformFrameEvents {
    bool quitRequested { false };
    bool enteredBackground { false };
    bool enteredForeground { false };
    int verticalNavigation { 0 };
    std::vector<PlatformUiEvent> uiEvents;
    std::vector<input::WizardCaptureEvent> wizardEvents;
    std::vector<input::DeviceIdentity> connectedDevices;
    std::vector<input::DeviceRuntimeId> disconnectedDevices;
    std::vector<char> typedChars;
    bool backspacePressed { false };
    std::vector<PlatformPointerEvent> pointerEvents;
    std::vector<PlatformTouchEvent> touchEvents;
};

struct TvPlatformConfig {
    std::string windowTitle { "RetroBlast TV" };
    int initialWidth { 1280 };
    int initialHeight { 720 };
    bool fullscreen { false };
    bool hidden { false };
};

// Owns SDL3 + kit2d runtime, streaming emulator framebuffer texture, SDL3 AudioStream
// pacing, raw gamepad/TV-remote discovery, and OS lifecycle signals.
class TvPlatform {
public:
    TvPlatform();
    ~TvPlatform();

    TvPlatform(const TvPlatform&) = delete;
    TvPlatform& operator=(const TvPlatform&) = delete;

    bool initialize(
        const TvPlatformConfig& config,
        input::DeviceRegistry& registry,
        std::string* errorOut = nullptr
    );
    void shutdown();

    using NavigationResolver = std::function<std::optional<UiCommand>(input::DeviceRuntimeId, input::PhysicalButton)>;
    void setNavigationResolver(NavigationResolver resolver) { navigationResolver_ = std::move(resolver); }
    PlatformFrameEvents pollEvents(input::DeviceRegistry& registry, bool textEntryActive = false);

    // Emulator streaming video texture upload and presentation on the active SDL_Renderer.
    void uploadEmulatorFrame(const host::VideoFrame& frame);
    void setVideoFiltering(bool linear);
    void renderEmulatorFrame(int dstX, int dstY, int dstW, int dstH);
    bool hasEmulatorTexture() const noexcept { return emulatorTexture_ != nullptr; }

    // SDL3 AudioStream real-time PCM pacing decoupled from kit2d's WAV sound mixer.
    bool configureAudio(double sampleRateHz, std::string* errorOut = nullptr);
    void pumpAudio(host::AudioRingBuffer& ringBuffer);
    void setAudioPaused(bool paused);
    void closeAudio();

    kit2d::Point outputSize() const;
    kit2d::Graphics& graphics() noexcept { return graphics_; }
    SDL_Renderer* sdlRenderer() const noexcept;
    SDL_Window* sdlWindow() const noexcept;

private:
    UiCommand navigationCommand(input::DeviceRuntimeId device, input::PhysicalButton button, UiCommand fallback) const;
    NavigationResolver navigationResolver_;
    void openGamepad(SDL_JoystickID id, input::DeviceRegistry& registry, PlatformFrameEvents& out);
    void closeGamepad(SDL_JoystickID id, input::DeviceRegistry& registry, PlatformFrameEvents& out);
    void openRawJoystick(SDL_JoystickID id, input::DeviceRegistry& registry, PlatformFrameEvents& out);
    void closeRawJoystick(SDL_JoystickID id, input::DeviceRegistry& registry, PlatformFrameEvents& out);
    input::DeviceIdentity buildDeviceIdentity(SDL_Gamepad* pad, SDL_JoystickID id) const;
    input::DeviceIdentity buildRawJoystickIdentity(SDL_Joystick* joy, SDL_JoystickID id) const;

    std::unique_ptr<kit2d::Kit> kit_;
    std::unique_ptr<kit2d::Window> window_;
    kit2d::Graphics graphics_;

    bool linearFiltering_ { false };
    SDL_Texture* emulatorTexture_ { nullptr };
    std::uint32_t textureWidth_ { 0 };
    std::uint32_t textureHeight_ { 0 };

    SDL_AudioStream* audioStream_ { nullptr };
    double currentSampleRateHz_ { 0.0 };
    bool audioPaused_ { false };
    std::vector<std::int16_t> audioScratch_;

    std::unordered_map<SDL_JoystickID, SDL_Gamepad*> openGamepads_;
    std::unordered_map<SDL_JoystickID, SDL_Joystick*> openRawJoysticks_;
    std::unordered_map<SDL_JoystickID, std::array<bool, 6>> axisHighState_;
    std::unordered_map<SDL_JoystickID, Uint8> lastHatState_;
    bool hasActiveFinger_ { false };
    SDL_FingerID activeFingerId_ { 0 };
};

} // namespace retroblast::platform
