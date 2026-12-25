#include "TestHarness.hpp"
#include "retroblast/platform/TvPlatform.hpp"
#include "retroblast/input/RemoteController.hpp"
#include <kit2d/testing/Runtime.hpp>
#include <algorithm>

using namespace retroblast;

void testExclusiveUsbInputRouting() {
    input::DeviceRegistry registry;
    platform::TvPlatform tv;
    platform::PlatformFrameEvents events;
    constexpr input::DeviceRuntimeId id = -1000042;
    tv.handleUsbControllerEvent({"connect", std::to_string(id), "Generic USB controller", "rawjoy:usb-hid:1234:5678:unit-0",
        "4660", "22136"}, registry, events);
    RB_REQUIRE(events.connectedDevices.size() == 1 && registry.isConnected(id) &&
        registry.findIdentity(id)->kind == input::ControllerKind::Gamepad,
        "Direct USB registers an ordinary configurable gamepad, independent of vendor ID");
    tv.handleUsbControllerEvent({"button", std::to_string(id), "1", "1.0", "", ""}, registry, events);
    RB_REQUIRE(events.wizardEvents.size() == 1 && events.wizardEvents[0].sourceDeviceId == id &&
        events.wizardEvents[0].control == input::PhysicalControl::fromRawButton(1) &&
        registry.stateOf(id).buttons[static_cast<std::size_t>(input::PhysicalButton::South)],
        "Direct USB buttons preserve raw identity and ordinary compatibility bindings without ID truncation");
    tv.handleUsbControllerEvent({"axis", std::to_string(id), "0", "-1.0", "", ""}, registry, events);
    RB_REQUIRE(events.uiEvents.back().command == platform::UiCommand::Left &&
        events.uiEvents.back().sourceDeviceId == id,
        "USB D-pad-as-axis can navigate before configuration without Android key translation");
    tv.handleUsbControllerEvent({"dpad", std::to_string(id), "0", "1.0", "", ""}, registry, events);
    RB_REQUIRE(events.uiEvents.back().command == platform::UiCommand::Up,
        "USB hats also feed normal controller navigation");
    events = {};
    tv.handleUsbControllerEvent({"disconnect", std::to_string(id), "", "", "", ""}, registry, events);
    RB_REQUIRE(!registry.isConnected(id) && events.disconnectedDevices == std::vector<input::DeviceRuntimeId>{id},
        "Pause/unplug disconnects direct USB and clears its held state");
    events = {};
    tv.handleUsbControllerEvent({"connect", std::to_string(id), "Generic USB controller", "rawjoy:usb-hid:1234:5678:unit-0",
        "4660", "22136"}, registry, events);
    tv.handleUsbControllerEvent({"button", std::to_string(id), "1", "1", "", ""}, registry, events);
    tv.handleUsbControllerEvent({"disconnect", std::to_string(id), "", "", "", ""}, registry, events);
    RB_REQUIRE(events.connectedDevices.empty() && events.wizardEvents.empty() && events.uiEvents.empty(),
        "An entire USB session within one poll cannot leave a phantom connected controller");
    bool rejected = false;
    try { tv.handleUsbControllerEvent({"axis", std::to_string(id), "0", "nan", "", ""}, registry, events); }
    catch (const std::invalid_argument&) { rejected = true; }
    RB_REQUIRE(rejected, "Invalid USB events fail explicitly instead of fabricating controller state");
}

void runAll() {
    testExclusiveUsbInputRouting();
    kit2d::ControllerInfo info;
    info.name = "virtual-search";
    RB_REQUIRE(platform::TvPlatform::isVirtualController(info), "Synthetic search controller is recognized");
    info.name = "VIRTUAL-REMOTE";
    RB_REQUIRE(platform::TvPlatform::isVirtualController(info), "Virtual-name matching ignores case");
    info.name = "Virtual";
    RB_REQUIRE(platform::TvPlatform::isVirtualController(info), "Anonymous virtual input is recognized");
    info.vendor = 0x054c;
    info.product = 0x09cc;
    RB_REQUIRE(platform::TvPlatform::isVirtualController(info), "Visibility follows the name, not vendor IDs");
    info.name = "Wireless Controller Touchpad";
    info.path = "/sys/devices/virtual/misc/uhid";
    RB_REQUIRE(!platform::TvPlatform::isVirtualController(info), "A virtual kernel path does not hide a genuine controller");
    info = {};
    info.name = "Unbranded gamepad";
    RB_REQUIRE(!platform::TvPlatform::isVirtualController(info), "Missing vendor IDs do not hide genuine generic pads");
    info.name = "My VIRTUAL Controller";
    RB_REQUIRE(platform::TvPlatform::isVirtualController(info), "Virtual can appear anywhere in the name");

    input::DeviceRegistry devices;
    platform::TvPlatform tv;
    platform::TvPlatformConfig config;
    config.hidden = true;
    std::string error;
    RB_REQUIRE(tv.initialize(config, devices, &error), "Initialize controller routing: " + error);
    const auto selectKey = static_cast<std::uint8_t>(input::RemoteKey::Select);
    platform::PlatformFrameEvents remoteKeys;
    tv.handleRemoteKey(selectKey, true, remoteKeys);
    RB_REQUIRE(remoteKeys.wizardEvents.size() == 1 && remoteKeys.wizardEvents[0].pressed &&
        remoteKeys.wizardEvents[0].sourceDeviceId == input::kTvRemoteController &&
        remoteKeys.uiEvents.size() == 1 && remoteKeys.uiEvents[0].command == platform::UiCommand::Select,
        "IR keys supply hold-capture input as well as default menu navigation");
    tv.handleRemoteKey(selectKey, true, remoteKeys);
    RB_REQUIRE(remoteKeys.wizardEvents.size() == 1, "IR repeats do not restart hold capture");
    tv.handleRemoteKey(selectKey, false, remoteKeys);
    RB_REQUIRE(remoteKeys.wizardEvents.size() == 2 && !remoteKeys.wizardEvents[1].pressed &&
        !devices.isConnected(input::kTvRemoteController), "IR release completes capture without adding a player controller");
    tv.setNavigationControlResolver([](input::DeviceRuntimeId id, const input::PhysicalControl& control) -> std::optional<platform::UiCommand> {
        if (id == input::kTvRemoteController && control == input::PhysicalControl::fromRawButton(165))
            return platform::UiCommand::Menu;
        return std::nullopt;
    });
    platform::PlatformFrameEvents customRemote;
    tv.handleRemoteKey(165, true, customRemote);
    RB_REQUIRE(customRemote.uiEvents.size() == 1 && customRemote.uiEvents[0].command == platform::UiCommand::Menu,
        "A captured remote key can invoke its saved custom navigation command");
    tv.handleRemoteKey(165, false, customRemote);
    tv.setNavigationControlResolver({});
    constexpr int highRate = 223722;
    RB_REQUIRE(tv.configureAudio(highRate, &error), "Accept the new core's high-rate PCM source: " + error);
    host::AudioRingBuffer audio(30000);
    std::vector<std::int16_t> samples(60000);
    audio.pushFrames(samples.data(), 30000);
    tv.setAudioPaused(false);
    tv.pumpAudio(audio);
    RB_REQUIRE(audio.availableFrames() == 30000 - static_cast<std::size_t>(highRate * 0.090),
        "Queue duration uses the actual source rate instead of slowing PCM down to 192 kHz");
    {
        kit2d::testing::VirtualController remote("virtual-remote", 16, 2, 0);
        kit2d::testing::VirtualController search("virtual-search", 16, 2, 0);
        kit2d::testing::VirtualController pad("User gamepad", 16, 2, 0);
        tv.pollEvents(devices);
        RB_REQUIRE(!devices.isConnected(remote.id()) && !devices.isConnected(search.id()) &&
            devices.isConnected(pad.id()), "Hotplug excludes synthetic controllers but retains real gamepad entries");
        remote.axis(0, 32767);
        remote.button(1, true);
        const auto events = tv.pollEvents(devices);
        RB_REQUIRE(std::any_of(events.uiEvents.begin(), events.uiEvents.end(), [&](const auto& event) {
            return event.sourceDeviceId == remote.id() && event.command == platform::UiCommand::Right &&
                event.fromRemoteOrKeyboard;
        }), "Filtered virtual remote still navigates menus");
        RB_REQUIRE(events.wizardEvents.empty(), "Virtual remote never supplies gameplay mapping input");
        pad.button(1, true);
        const auto real = tv.pollEvents(devices);
        RB_REQUIRE(std::any_of(real.wizardEvents.begin(), real.wizardEvents.end(), [&](const auto& event) {
            return event.sourceDeviceId == pad.id() && event.pressed;
        }), "Genuine controller mapping continues to receive input");
        tv.setHideVirtualControllers(false);
        tv.pollEvents(devices);
        RB_REQUIRE(devices.isConnected(remote.id()) && devices.isConnected(search.id()) &&
            devices.isConnected(pad.id()), "Turning filtering off shows virtual controllers without losing real pads");
        tv.setHideVirtualControllers(true);
        tv.pollEvents(devices);
        RB_REQUIRE(!devices.isConnected(remote.id()) && !devices.isConnected(search.id()) &&
            devices.isConnected(pad.id()), "Turning filtering on removes virtual controllers immediately");
        const auto remoteId = remote.id();
        remote.disconnect();
        const auto removed = tv.pollEvents(devices);
        RB_REQUIRE(std::find(removed.disconnectedDevices.begin(), removed.disconnectedDevices.end(), remoteId) ==
            removed.disconnectedDevices.end(), "Removing navigation-only input does not produce a controller disconnect");
    }
}

int main() {
    return test::runTestSuite("TvPlatformInputTests", &runAll);
}
