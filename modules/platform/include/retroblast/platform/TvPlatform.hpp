#pragma once

#include "retroblast/host/AudioRingBuffer.hpp"
#include "retroblast/host/VideoBuffer.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/MappingWizard.hpp"

#include <kit2d/core.hpp>

#include <array>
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

enum class KeyboardInputMode { Menus, Gameplay, Capture };

struct PlatformUiEvent {
    UiCommand command { UiCommand::None };
    input::DeviceRuntimeId sourceDeviceId { 0 };
    bool fromRemoteOrKeyboard { false };
};

struct PlatformFrameEvents {
    kit2d::EventFrame input;
    kit2d::TextInput text;
    std::vector<PlatformUiEvent> uiEvents;
    std::vector<PlatformUiEvent> heldDirections;
    std::vector<input::WizardCaptureEvent> wizardEvents;
    std::vector<input::DeviceIdentity> connectedDevices;
    std::vector<input::DeviceRuntimeId> disconnectedDevices;
    std::vector<std::string> inputNotices;
};

struct UsbControllerDevice {
    std::string path;
    std::string name;
    std::string status;
    bool supported {false};
};

struct TvPlatformConfig {
    std::string windowTitle { "RetroBlast TV" };
    int initialWidth { 1280 };
    int initialHeight { 720 };
    bool fullscreen { false };
    bool hidden { false };
};

// Maps Kit2D device events to RetroBlast controller profiles and menu commands.
class TvPlatform {
public:
    TvPlatform();
    ~TvPlatform();

    TvPlatform(const TvPlatform&) = delete;
    TvPlatform& operator=(const TvPlatform&) = delete;
    static bool isVirtualController(const kit2d::ControllerInfo& info);
    void setHideVirtualControllers(bool hide);
    void setRemoteNavigationEnabled(bool enabled) noexcept { remoteNavigationEnabled_ = enabled; }
    void handleRemoteKey(std::uint8_t key, bool pressed, PlatformFrameEvents& events);
    const input::DeviceLiveState& remoteNavigationState() const noexcept { return remoteNavigationState_; }
    static bool supportsExclusiveUsbControllers() noexcept;
    std::vector<UsbControllerDevice> usbControllerDevices() const;
    void toggleUsbController(const std::string& path);
    void handleUsbControllerEvent(const std::vector<std::string>& event,
        input::DeviceRegistry& registry, PlatformFrameEvents& events);

    bool initialize(
        const TvPlatformConfig& config,
        input::DeviceRegistry& registry,
        std::string* errorOut = nullptr
    );
    void shutdown();

    using NavigationResolver = std::function<std::optional<UiCommand>(input::DeviceRuntimeId, input::PhysicalButton)>;
    void setNavigationResolver(NavigationResolver resolver) { navigationResolver_ = std::move(resolver); }
    using NavigationControlResolver = std::function<std::optional<UiCommand>(input::DeviceRuntimeId, const input::PhysicalControl&)>;
    void setNavigationControlResolver(NavigationControlResolver resolver) { navigationControlResolver_ = std::move(resolver); }
    PlatformFrameEvents pollEvents(input::DeviceRegistry& registry, bool textEntryActive = false,
        KeyboardInputMode keyboardMode = KeyboardInputMode::Menus);

    void uploadEmulatorFrame(const host::VideoFrame& frame);
    void setVideoFiltering(bool linear);
    void renderEmulatorFrame(int dstX, int dstY, int dstW, int dstH);
    bool hasEmulatorTexture() const noexcept { return static_cast<bool>(emulatorTexture_); }

    bool configureAudio(double sampleRateHz, std::string* errorOut = nullptr);
    void pumpAudio(host::AudioRingBuffer& ringBuffer);
    void setAudioPaused(bool paused);
    void closeAudio();

    kit2d::Point outputSize() const;
    kit2d::Graphics& graphics() noexcept { return graphics_; }

private:
    void connectController(const kit2d::ControllerInfo& info, input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void synchronizeControllerVisibility(input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void pollRemoteKeys(PlatformFrameEvents& events);
    void pollUsbControllers(input::DeviceRegistry& registry, PlatformFrameEvents& events);
    static bool isAndroidKeyRemote(const kit2d::ControllerInfo& info);
    UiCommand remoteNavigationCommand(std::uint8_t key) const;
    UiCommand navigationCommand(input::DeviceRuntimeId device, input::PhysicalButton button, UiCommand fallback) const;
    NavigationResolver navigationResolver_;
    NavigationControlResolver navigationControlResolver_;
    UiCommand navigationControlCommand(input::DeviceRuntimeId device, const input::PhysicalControl& control, UiCommand fallback) const;
    void routeAxisNavigation(input::DeviceRuntimeId device, input::PhysicalAxis axis, float value, bool remote, PlatformFrameEvents& events);
    void syncKeyboards(input::DeviceRegistry& registry, PlatformFrameEvents& events, bool present);
    std::optional<PlatformUiEvent> keyboardDirection(input::DeviceRegistry& registry, std::uint16_t scancode) const;
    void routeKey(const kit2d::KeyEvent& key, KeyboardInputMode mode, bool editing,
                  input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void releaseKeys(input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void routeController(const kit2d::ControlEvent& event, input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void routeButton(input::DeviceRuntimeId device, input::PhysicalButton button, bool pressed,
                     input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void routeRawButton(input::DeviceRuntimeId device, std::uint8_t button, bool pressed, bool mappedDevice,
        input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void routeAxis(input::DeviceRuntimeId device, input::PhysicalAxis axis, float value, bool raw,
                   input::DeviceRegistry& registry, PlatformFrameEvents& events);
    void collectHeldDirections(input::DeviceRegistry& registry, PlatformFrameEvents& events) const;
    static input::DeviceIdentity buildDeviceIdentity(const kit2d::ControllerInfo& info);

    std::unique_ptr<kit2d::Kit> kit_;
    std::unique_ptr<kit2d::Window> window_;
    kit2d::Graphics graphics_;

    bool linearFiltering_ { false };
    kit2d::Texture emulatorTexture_;

    std::unique_ptr<kit2d::PcmStream> audioStream_;
    bool audioPaused_ { false };
    std::vector<std::int16_t> audioScratch_;

    std::unordered_map<input::DeviceRuntimeId, std::array<bool, 12>> axisHighState_;
    std::unordered_map<input::DeviceRuntimeId, std::array<bool, 4>> lastHatState_;
    std::unordered_map<input::DeviceRuntimeId, std::array<bool, 4>> navigationOnlyDevices_;
    bool hideVirtualControllers_ { true };
    bool controllerVisibilityChanged_ { false };
    bool remoteNavigationEnabled_ { false };
    std::optional<bool> sentRemoteNavigationEnabled_;
    input::DeviceLiveState remoteNavigationState_;
    std::uint64_t nextKeyboardCheck_ { 0 };
};

} // namespace retroblast::platform
