#include "TestHarness.hpp"
#include "N64TestRom.hpp"
#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/host/CoreFileSystem.hpp"
#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingWizard.hpp"
#include "retroblast/storage/RomContent.hpp"
#include "retroblast/storage/RomIdentity.hpp"
#include <cmath>
#include <fstream>
#include <set>
#include <thread>

using namespace retroblast;

void testConsoleProfilesAndAnalog() {
    auto registry = adapters::CoreRegistry::createDefaultPhase0();
    RB_REQUIRE(!registry.findCore("clownmdemu") &&
        registry.defaultCoreForConsole(adapters::ConsoleId::Genesis)->coreId == "ares_md",
        "Ordinary and Apple builds retain ares without the uncleared prototype");
    const auto prototype = adapters::CoreRegistry::createDefaultPhase0(true);
    RB_REQUIRE(prototype.defaultCoreForConsole(adapters::ConsoleId::Genesis)->coreId == "clownmdemu" &&
        prototype.findCore("ares_md"), "The explicit private registry selects the faster core and retains ares");
    RB_REQUIRE(registry.registeredConsoles().size() == 8, "Eight console families registered");
    for (const auto console : registry.registeredConsoles()) {
        const auto* adapter = registry.findAdapter(console);
        const auto* core = registry.defaultCoreForConsole(console);
        RB_REQUIRE(adapter && core && core->console == console, "Each console has a default core");
        RB_REQUIRE(adapters::consoleFromKey(adapter->profile().key) == console, "Console storage key roundtrip");
        std::set<std::string> keys;
        for (const auto& action : adapter->actions()) {
            RB_REQUIRE(keys.insert(action.key).second && action.key != "unknown", "Unique persisted action keys");
            RB_REQUIRE(adapters::actionFromKey(action.key) == action.id, "Action persistence roundtrip");
        }
        if (console != adapters::ConsoleId::Nes) RB_REQUIRE(adapter->actions().back().id == adapters::ActionId::Start, "Start is configured last");
    }
    RB_REQUIRE(registry.defaultCoreForConsole(adapters::ConsoleId::PlayStation)->coreId == "mednafen_psx", "PS1 defaults to Beetle PSX");
    RB_REQUIRE(registry.findAdapter(adapters::ConsoleId::GameBoy)->supportsExtension("GB"), "Case insensitive cartridge filter");
    RB_REQUIRE(!registry.findAdapter(adapters::ConsoleId::PlayStation)->supportsExtension("zip"), "Disc archives cannot lose companion tracks");

    input::DeviceRegistry devices;
    input::DeviceIdentity identity;
    identity.runtimeId = 987; identity.controllerTypeKey = "dualshock4";
    identity.individualDeviceKey = "analog-test"; identity.baseName = "Test controller";
    identity = devices.registerDevice(identity);
    input::PortAssigner ports;
    ports.configure(2, false, devices.connectedDevices());
    ports.assignToPort(identity.runtimeId, 0);
    input::ProfileStoreMemory profiles;
    input::InputRouter router;
    const auto* ps1 = registry.findAdapter(adapters::ConsoleId::PlayStation);
    router.configureSession(*ps1, "analog");
    devices.setAxisState(identity.runtimeId, input::PhysicalAxis::LeftX, 0.6f);
    devices.setAxisState(identity.runtimeId, input::PhysicalAxis::RightY, -1.0f);
    devices.setButtonState(identity.runtimeId, input::PhysicalButton::LeftStick, true);
    devices.setButtonState(identity.runtimeId, input::PhysicalButton::South, true);
    router.updateFrame(devices, ports, profiles);
    const auto x = router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X);
    RB_REQUIRE(x > 10000 && x < 25000, "Left analog preserves proportional motion");
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y) == -32767, "Independent right analog Y");
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3) == 1, "Stick click reaches PS1");
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B) == 1, "Cross reaches PS1");
    devices.setButtonState(identity.runtimeId, input::PhysicalButton::Guide, true);
    router.updateFrame(devices, ports, profiles);
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, 0, 0) == 0 && router.portBitmask(0) == 0, "Menu shortcut suppresses analog and buttons");
    devices.clearAllStates();
    devices.setAxisState(identity.runtimeId, input::PhysicalAxis::LeftX, 0.1f);
    router.updateFrame(devices, ports, profiles);
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, 0, 0) == 0, "Stick drift filtered");
    router.configureSession(*registry.findAdapter(adapters::ConsoleId::N64), "n64");
    devices.setAxisState(identity.runtimeId, input::PhysicalAxis::RightX, 1.0f);
    router.updateFrame(devices, ports, profiles);
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R) == 1, "N64 right stick drives independent C-Right");
}

void testAnalogGameplaySwitchForEveryConsole() {
    const auto cores = adapters::CoreRegistry::createDefaultPhase0();
    using A = adapters::ActionId;
    using namespace input;
    for (const auto console : cores.registeredConsoles()) {
        DeviceRegistry devices;
        DeviceIdentity first;
        first.runtimeId = 401; first.controllerTypeKey = "analog_switch"; first.individualDeviceKey = "first";
        first = devices.registerDevice(first);
        auto second = first;
        second.runtimeId = 402; second.individualDeviceKey = "second";
        second = devices.registerDevice(second);
        PortAssigner ports;
        ports.configure(2, false, devices.connectedDevices());
        ports.assignToPort(first.runtimeId, 0); ports.assignToPort(second.runtimeId, 1);
        auto profile = MappingProfile::createDefaultForConsole(console, first.controllerTypeKey);
        profile.analogDpadEnabled = true;
        profile.menuShortcut = {PhysicalButton::Guide};
        profile.bindings[A::AnalogUp] = PhysicalControl::fromAxis(PhysicalAxis::LeftY, false);
        profile.bindings[A::AnalogDown] = PhysicalControl::fromAxis(PhysicalAxis::LeftY, true);
        profile.bindings[A::AnalogLeft] = PhysicalControl::fromAxis(PhysicalAxis::LeftX, false);
        profile.bindings[A::AnalogRight] = PhysicalControl::fromAxis(PhysicalAxis::LeftX, true);
        profile.bindings[A::A] = PhysicalControl::fromButton(PhysicalButton::South);
        profile.bindings[A::B] = PhysicalControl::fromAxis(PhysicalAxis::RightY, false);
        profile.bindings[A::TurboB] = PhysicalControl::fromAxis(PhysicalAxis::RightX, true);
        ProfileStoreMemory profiles;
        profiles.upsert(profile); // Shared enabled mapping for both players.
        for (const auto& device : {first, second}) {
            devices.setAxisState(device.runtimeId, PhysicalAxis::LeftX, 1);
            devices.setAxisState(device.runtimeId, PhysicalAxis::RightX, 1);
            devices.setAxisState(device.runtimeId, PhysicalAxis::RightY, -1);
            devices.setAxisState(device.runtimeId, PhysicalAxis::LeftTrigger, 1);
            devices.setButtonState(device.runtimeId, PhysicalButton::DPadLeft, true);
            devices.setButtonState(device.runtimeId, PhysicalButton::South, true);
        }
        const auto* adapter = cores.findAdapter(console);
        const bool native = std::any_of(adapter->actions().begin(), adapter->actions().end(), [](const auto& action) { return action.isAnalog; });
        InputRouter router;
        router.configureSession(*adapter, "analog_switch_game");
        profile.individualDeviceKey = first.individualDeviceKey;
        for (const bool enabled : {true, false, true, false}) {
            profile.analogEnabled = enabled;
            profiles.upsert(profile);
            router.updateFrame(devices, ports, profiles);
            for (unsigned stick = 0; stick < 2; ++stick)
                for (unsigned axis = 0; axis < 2; ++axis)
                    if (!enabled) RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, stick, axis) == 0,
                        "Off clears both native sticks immediately");
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, 0, 0) == (native && enabled ? 32767 : 0),
                "Analog gameplay follows the switch on every console");
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT) == (enabled ? 1 : 0),
                "Off disables stick-to-D-pad movement");
            const int b = adapter->retroPadIdForAction(A::B);
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, b) == (enabled ? 1 : 0),
                "Off disables stick-bound game buttons and turbo");
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT) == 1 &&
                router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, adapter->retroPadIdForAction(A::A)) == 1,
                "Physical D-pad and face buttons remain usable");
            RB_REQUIRE(router.queryLibretroInput(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT) == 1 &&
                router.queryLibretroInput(1, RETRO_DEVICE_ANALOG, 0, 0) == (native ? 32767 : 0),
                "Another identical player's sticks stay enabled");
            if (console == adapters::ConsoleId::PlayStation)
                RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2) == 1,
                    "Off preserves analog triggers");
            if (console == adapters::ConsoleId::N64)
                RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, adapter->retroPadIdForAction(A::CameraUp)) == (enabled ? 1 : 0),
                    "Off also blocks the right stick's C-button mapping");
        }
    }
}

void testAnalogDpadToggleForEveryConsole() {
    auto cores = adapters::CoreRegistry::createDefaultPhase0();
    input::DeviceRegistry devices;
    input::DeviceIdentity device;
    device.runtimeId = 199; device.controllerTypeKey = "toggle_test";
    device.individualDeviceKey = "toggle_unique"; device.baseName = "Toggle test controller";
    device = devices.registerDevice(device);
    input::PortAssigner ports;
    ports.configure(1, false, devices.connectedDevices());
    ports.assignToPort(device.runtimeId, 0);
    devices.setAxisState(device.runtimeId, input::PhysicalAxis::LeftX, 1.0f);
    for (const auto console : cores.registeredConsoles()) {
        input::ProfileStoreMemory profiles;
        RB_REQUIRE(profiles.findConfigured(console, device) == nullptr, "Unsaved defaults do not count as configured");
        auto profile = input::MappingProfile::createDefaultForConsole(console, device.controllerTypeKey);
        using A = adapters::ActionId;
        profile.bindings[A::AnalogUp] = input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftY, false);
        profile.bindings[A::AnalogDown] = input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftY, true);
        profile.bindings[A::AnalogLeft] = input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftX, false);
        profile.bindings[A::AnalogRight] = input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftX, true);
        RB_REQUIRE(profile.hasAnalogDpadBindings(), "Complete stick can supplement every console D-pad");
        auto partial = profile;
        partial.bindings.erase(A::AnalogDown);
        RB_REQUIRE(!partial.hasAnalogDpadBindings(), "Partial stick configuration is unavailable");
        partial = profile;
        partial.bindings[A::AnalogDown] = input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftTrigger, true);
        RB_REQUIRE(!partial.hasAnalogDpadBindings(), "Trigger cannot complete stick configuration");
        const auto* adapter = cores.findAdapter(console);
        const bool nativeAnalog = std::any_of(adapter->actions().begin(), adapter->actions().end(), [](const auto& action) { return action.isAnalog; });
        input::InputRouter router;
        router.configureSession(*adapter, "toggle_game");
        for (const bool enabled : {false, true, false}) {
            profile.analogDpadEnabled = enabled;
            profiles.upsert(profile);
            router.updateFrame(devices, ports, profiles);
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT) == (enabled ? 1 : 0),
                "Analog-to-D-pad switches immediately without replacing bindings");
            RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, 0, 0) == (nativeAnalog ? 32767 : 0),
                "Native analog movement remains independent of the D-pad toggle");
        }
        partial.analogDpadEnabled = true;
        profiles.upsert(partial);
        router.updateFrame(devices, ports, profiles);
        RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT) == 0,
            "Incomplete mapping cannot emit an accidental D-pad direction");
    }
}

void testSeparateMappingSections() {
    auto cores = adapters::CoreRegistry::createDefaultPhase0();
    input::DeviceIdentity device;
    device.runtimeId = 337; device.controllerTypeKey = "section_test"; device.individualDeviceKey = "sections";
    using A = adapters::ActionId;
    for (const auto console : cores.registeredConsoles()) {
        const auto* adapter = cores.findAdapter(console);
        auto original = input::MappingProfile::createDefaultForConsole(console, device.controllerTypeKey);
        input::MappingWizard analog;
        analog.begin(*adapter, device, original, true, false, {}, {}, input::MappingSection::Analog);
        const unsigned expectedSticks = console == adapters::ConsoleId::PlayStation ? 2 : 1;
        RB_REQUIRE(adapter->profile().analogStickCount == expectedSticks, "Correct one/two-stick diagram for the console");
        const auto axes = std::count_if(analog.actions().begin(), analog.actions().end(), [](const auto& action) { return action.isAnalog; });
        RB_REQUIRE(axes == expectedSticks * 4 && analog.totalSteps() == expectedSticks * 4,
            "Analog wizard contains only directions, with no L3/R3 steps");
        input::MappingWizard all;
        all.begin(*adapter, device, original, true, true);
        RB_REQUIRE(std::none_of(all.actions().begin(), all.actions().end(), [](const auto& action) {
            return action.id == A::L3 || action.id == A::R3;
        }), "Combined setup also omits L3/R3 recording");
        auto time = input::MappingWizard::Clock::now();
        while (analog.state() != input::WizardState::Review) {
            const auto action = *analog.currentAction();
            input::PhysicalControl control;
            if (action.isAnalog) {
                const bool right = action.id >= A::RightAnalogUp && action.id <= A::RightAnalogRight;
                const auto offset = static_cast<unsigned>(action.id) - static_cast<unsigned>(right ? A::RightAnalogUp : A::AnalogUp);
                const auto axis = right ? (offset < 2 ? input::PhysicalAxis::RightY : input::PhysicalAxis::RightX)
                    : (offset < 2 ? input::PhysicalAxis::LeftY : input::PhysicalAxis::LeftX);
                control = input::PhysicalControl::fromAxis(axis, offset % 2 == 1);
            } else control = input::PhysicalControl::fromButton(action.id == A::L3 ? input::PhysicalButton::LeftStick : input::PhysicalButton::RightStick);
            if (action.id == A::AnalogDown) {
                RB_REQUIRE(!analog.handleEvent({device.runtimeId, input::PhysicalControl::fromAxis(input::PhysicalAxis::RightY, true), true, 1}, time),
                    "Down cannot come from a different physical stick");
                RB_REQUIRE(!analog.handleEvent({device.runtimeId, input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftY, false), true, 1}, time),
                    "Down cannot repeat the Up direction");
            }
            if (action.id == A::RightAnalogUp)
                RB_REQUIRE(!analog.handleEvent({device.runtimeId, input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftY, false), true, 1}, time),
                    "Two-stick setup cannot overwrite the first stick with the second");
            RB_REQUIRE(analog.handleEvent({device.runtimeId, control, true, 1}, time), "Start analog-only capture");
            RB_REQUIRE(analog.tick(time + std::chrono::seconds(2)), "Keep the existing two-second hold");
            analog.handleEvent({device.runtimeId, control, false, 0}, time + std::chrono::seconds(2));
            time += std::chrono::seconds(3);
        }
        RB_REQUIRE(analog.confirm(), "Confirm the analog section independently");
        auto result = analog.resultProfile();
        for (const auto& action : adapter->actions())
            if (!action.isAnalog && action.id != A::L3 && action.id != A::R3)
                RB_REQUIRE(result.bindingFor(action.id) == original.bindingFor(action.id), "Analog setup preserves every digital mapping");
        result.analogEnabled = false;
        result.analogDpadEnabled = false; // Preserve a pause-menu opt-out when buttons are reconfigured.
        input::MappingWizard buttons;
        buttons.begin(*adapter, device, result, true, false, {}, {}, input::MappingSection::Buttons);
        RB_REQUIRE(buttons.actions().back().id == A::Start, "Select/Start remain last in the buttons section");
        RB_REQUIRE(!buttons.handleEvent({device.runtimeId, input::PhysicalControl::fromAxis(input::PhysicalAxis::LeftY, false), true, 1}),
            "Stick motion cannot become a digital wizard step");
        while (buttons.state() != input::WizardState::Review) {
            if (console == adapters::ConsoleId::N64 && buttons.currentAction()->id == A::CameraUp) {
                const auto cUp = input::PhysicalControl::fromAxis(input::PhysicalAxis::RightY, false);
                RB_REQUIRE(buttons.handleEvent({device.runtimeId, cUp, true, 1}, time), "N64 digital C-buttons can still use the physical right stick");
                RB_REQUIRE(buttons.tick(time + std::chrono::seconds(2)), "Capture C-Up without entering native stick setup");
                buttons.handleEvent({device.runtimeId, cUp, false, 0}, time + std::chrono::seconds(2));
            } else RB_REQUIRE(buttons.skipCurrent(), "Keep existing digital mapping");
        }
        RB_REQUIRE(buttons.confirm(), "Confirm buttons independently");
        for (const auto& action : analog.actions())
            RB_REQUIRE(buttons.resultProfile().bindingFor(action.id) == result.bindingFor(action.id), "Button setup preserves analog directions and clicks");
        RB_REQUIRE(!buttons.resultProfile().analogDpadEnabled && !buttons.resultProfile().analogEnabled,
            "Button setup preserves the disabled analog preference");
    }
}

void testDiscFileSystemAndIdentity() {
    const auto root = std::filesystem::temp_directory_path() / "retroblast_disc_vfs_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "Disc");
    { std::ofstream(root / "Disc/game.cue") << "FILE \"track.bin\" BINARY\n TRACK 01 MODE2/2352\n INDEX 01 00:00:00\n"; }
    { std::ofstream(root / "Disc/track.bin", std::ios::binary) << "0123456789"; }
    kitfs::FileSystem fs;
    auto resource = fs.resource(kitfs::Uri::fromLocalPath(root / "Disc/game.cue"));
    host::CoreFileSystem bridge(&fs);
    const auto path = bridge.mount(resource);
    auto* vfs = bridge.interface();
    auto* file = vfs->open((std::filesystem::path(path).parent_path() / "track.bin").c_str(), RETRO_VFS_FILE_ACCESS_READ, 0);
    RB_REQUIRE(file && vfs->size(file) == 10, "Virtual CUE companion resolves through KitFS");
    char bytes[4] {};
    RB_REQUIRE(vfs->seek(file, -3, RETRO_VFS_SEEK_POSITION_END) == 7 && vfs->read(file, bytes, 3) == 3 && std::string(bytes) == "789", "Disc random reads and end-relative seeking");
    RB_REQUIRE(vfs->seek(file, -99, RETRO_VFS_SEEK_POSITION_CURRENT) == -1, "Invalid negative seek rejected");
    RB_REQUIRE(vfs->close(file) == 0, "Close streamed disc");
    RB_REQUIRE(!vfs->open(path.c_str(), RETRO_VFS_FILE_ACCESS_WRITE, 0), "Remote mount is read-only");
    file = vfs->open((root / "card.mcd").c_str(), RETRO_VFS_FILE_ACCESS_READ_WRITE, 0);
    RB_REQUIRE(file && vfs->write(file, "card", 4) == 4 && vfs->truncate(file, 8) == 8 && vfs->size(file) == 8, "Local memory card writing and truncation");
    vfs->close(file);
    auto prepared = storage::prepareRomResource(resource, adapters::ConsoleId::PlayStation, {}, true);
    RB_REQUIRE(prepared && prepared->bytes.empty() && prepared->path() == root / "Disc/game.cue", "Local disc stays at its source");
    const auto first = storage::identifyPreparedRom(*prepared, resource, adapters::ConsoleId::PlayStation);
    auto other = fs.resource(kitfs::Uri::fromLocalPath(root / "Disc/track.bin"));
    const auto second = storage::identifyPreparedRom(*prepared, other, adapters::ConsoleId::PlayStation);
    RB_REQUIRE(first.gameId != second.gameId, "Path-based disc identities do not share the empty-buffer hash");
    { std::ofstream(root / "large.chd"); }
    std::filesystem::resize_file(root / "large.chd", 3ULL * 1024 * 1024 * 1024);
    int64_t length = 0;
    RB_REQUIRE(vfs->stat_64((root / "large.chd").c_str(), &length) && length == 3LL * 1024 * 1024 * 1024, "VFS v4 preserves large disc sizes");
    std::filesystem::remove_all(root);
}

// Minimal original idle loops, with no commercial ROM or BIOS contents.
std::pair<std::string, std::vector<std::uint8_t>> syntheticRom(adapters::ConsoleId console) {
    using C = adapters::ConsoleId;
    if (console == C::GameBoy || console == C::GameBoyColor) {
        std::vector<std::uint8_t> bytes(32768, 0);
        bytes[0x100] = 0x18; bytes[0x101] = 0xFE; // JR to self.
        // Four-byte file signature used by mGBA, without the boot logo artwork.
        bytes[0x104] = 0xCE; bytes[0x105] = 0xED; bytes[0x106] = bytes[0x107] = 0x66;
        const std::string title = "RETROBLAST TEST";
        std::copy(title.begin(), title.end(), bytes.begin() + 0x134);
        if (console == C::GameBoyColor) bytes[0x143] = 0x80;
        unsigned checksum = 0;
        for (unsigned i = 0x134; i <= 0x14C; ++i) checksum = checksum - bytes[i] - 1;
        bytes[0x14D] = static_cast<std::uint8_t>(checksum);
        return {console == C::GameBoy ? "idle.gb" : "idle.gbc", std::move(bytes)};
    }
    if (console == C::Gba) {
        std::vector<std::uint8_t> bytes(256 * 1024, 0);
        bytes[0] = 0xFE; bytes[1] = 0xFF; bytes[2] = 0xFF; bytes[3] = 0xEA; // ARM B to self.
        bytes[0xB2] = 0x96;
        return {"idle.gba", std::move(bytes)};
    }
    if (console == C::Snes) {
        std::vector<std::uint8_t> bytes(32768, 0);
        bytes[0] = 0x78; bytes[1] = 0x80; bytes[2] = 0xFE; // SEI; BRA to self.
        const std::string title = "RETROBLAST IDLE TEST  ";
        std::copy(title.begin(), title.end(), bytes.begin() + 0x7FC0);
        bytes[0x7FD5] = 0x20; bytes[0x7FD7] = 5; bytes[0x7FD9] = 1;
        bytes[0x7FDC] = 0xFF; bytes[0x7FDD] = 0xFF;
        for (unsigned i = 0x7FFA; i < 0x8000; i += 2) { bytes[i] = 0; bytes[i+1] = 0x80; }
        return {"idle.sfc", std::move(bytes)};
    }
    if (console == C::Genesis) {
        std::vector<std::uint8_t> bytes(65536, 0);
        bytes[1] = 0xFF; bytes[2] = 0xE0; // Initial stack $FFE000.
        for (unsigned i = 4; i < 0x100; i += 4) bytes[i+2] = 2; // PC/vectors $200.
        const std::string header = "SEGA GENESIS    ";
        std::copy(header.begin(), header.end(), bytes.begin() + 0x100);
        bytes[0x1A2] = 0xFF; bytes[0x1A3] = 0xFF; // ROM end.
        bytes[0x1A5] = 0xFF; bytes[0x1A9] = 0xFF; bytes[0x1AA] = 0xFF; bytes[0x1AB] = 0xFF;
        bytes[0x1F0] = 'U';
        bytes[0x1B0] = 'R'; bytes[0x1B1] = 'A';
        bytes[0x1B5] = 0x20; bytes[0x1B7] = 1;
        bytes[0x1B9] = 0x20; bytes[0x1BA] = 0x3F; bytes[0x1BB] = 0xFF;
        bytes[0x200] = 0x46; bytes[0x201] = 0xFC; bytes[0x202] = 0x27;
        // MOVE.B #$5A,$200001; BRA to self. Check that the CPU executed our ROM.
        const std::uint8_t program[] {
            0x13,0xfc,0,0x5a,0,0x20,0,1,
            // Sample each physical port into consecutive bytes of odd-lane SRAM.
            0x13,0xf9,0,0xa1,0,3,0,0x20,0,3,
            0x13,0xf9,0,0xa1,0,5,0,0x20,0,5,
            0x60,0xfe
        };
        std::copy(std::begin(program), std::end(program), bytes.begin() + 0x204);
        return {"idle.md", std::move(bytes)};
    }
    if (console == C::N64) {
        return {"idle.z64", test::makeN64FramebufferRom()};
    }
    if (console == C::PlayStation) {
        std::vector<std::uint8_t> bytes(4096, 0);
        const std::string magic = "PS-X EXE";
        std::copy(magic.begin(), magic.end(), bytes.begin());
        auto word = [&](unsigned offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i) bytes[offset+i] = static_cast<std::uint8_t>(value >> (8*i));
        };
        word(0x10, 0x80010000); word(0x18, 0x80010000); word(0x1C, 0x800); word(0x30, 0x801FFF00);
        word(0x800, 0x1000FFFF); // BEQ zero,zero,to self; NOP delay slot.
        return {"idle.exe", std::move(bytes)};
    }
    return {};
}

void testGenesisReload(host::LibretroHost& host, std::vector<std::uint8_t> rom) {
    std::string error;
    host.unloadRom();
    rom[0x1F0] = 'E';
    std::vector<std::uint8_t> smd(512 + rom.size());
    for (std::size_t i = 0; i < rom.size(); ++i) {
        const auto block = i / 16384;
        smd[512 + block*16384 + (i%2 ? 0 : 8192) + i%16384/2] = rom[i];
    }
    RB_REQUIRE(host.loadRom("pal.smd", smd, &error), "Load interleaved SMD: " + error);
    RB_REQUIRE(host.timingInfo().detectedRegion == adapters::Region::Pal, "PAL cartridge timing");
    RB_REQUIRE(host.start(), "Run Genesis on the gameplay thread");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (host.emulatedFrameCount() < 3 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    host.pause();
    const auto ram = host.readSaveRam();
    RB_REQUIRE(host.emulatedFrameCount() >= 3 && !ram.empty() && ram.front() == 0x5a, "Run decoded SMD");
    const auto state = host.serializeState(&error);
    RB_REQUIRE(!state.empty() && host.reset() && host.unserializeState(state, &error), "Restore paused game: " + error);
    RB_REQUIRE(host.stepSingleFrame(), "Advance the restored game");
}

void testBundledCoresInitialize() {
#ifdef RETROBLAST_TEST_CORE_DIRECTORY
    auto registry = adapters::CoreRegistry::createDefaultPhase0();
    const auto root = std::filesystem::temp_directory_path() / "retroblast_multicore_init";
    std::filesystem::create_directories(root / "bios");
    std::filesystem::create_directories(root / "saves");
    for (const auto console : registry.registeredConsoles()) {
        if (console == adapters::ConsoleId::Nes) continue;
        for (const auto& descriptorValue : registry.coresForConsole(console)) {
        const auto* descriptor = &descriptorValue;
        const auto path = std::filesystem::path(RETROBLAST_TEST_CORE_DIRECTORY) / (descriptor->libraryBaseName + RETROBLAST_TEST_CORE_SUFFIX);
        std::string error;
        auto backend = host::DynamicLibraryCoreBackend::load(path.string(), &error);
        RB_REQUIRE(backend != nullptr, "Bundled " + descriptor->displayName + " opens: " + error);
        const auto coreApi = backend->api();
        host::LibretroHost host;
        host.setLogCallback([](int, const std::string& message) { std::cerr << message; });
        kitfs::FileSystem fileSystem;
        host::HostConfig config;
        config.fileSystem = &fileSystem;
        config.systemDirectory = (root / "bios").string();
        config.saveDirectory = (root / "saves").string();
        RB_REQUIRE(host.loadCore(std::move(backend), *registry.findAdapter(console), *descriptor, config, &error), "Initialize " + descriptor->displayName + ": " + error);
        auto [filename, rom] = syntheticRom(console);
        if (!rom.empty()) {
            const auto romPath = root / filename;
            { std::ofstream out(romPath, std::ios::binary); out.write(reinterpret_cast<const char*>(rom.data()), rom.size()); }
            std::string loadPath = romPath.string();
            if (console == adapters::ConsoleId::PlayStation) {
                const auto virtualPath = host.resourcePath(fileSystem.resource(kitfs::Uri::fromLocalPath(romPath)));
                RB_REQUIRE(virtualPath.has_value(), "PS1 core negotiates frontend VFS");
                loadPath = *virtualPath;
            }
            RB_REQUIRE(host.loadRom(loadPath, rom, &error), "Load synthetic " + filename + ": " + error);
            host.setControllerPortDevice(0, registry.findAdapter(console)->profile().libretroControllerDevice);
            if (console == adapters::ConsoleId::Genesis) {
                host.setControllerPortDevice(1, RETRO_DEVICE_JOYPAD);
                host.setInputCallbacks({{}, [](unsigned port, unsigned, unsigned, unsigned id) {
                    return id == (port == 0 ? RETRO_DEVICE_ID_JOYPAD_A : RETRO_DEVICE_ID_JOYPAD_R);
                }});
            }
            for (int frame = 0; frame < 3; ++frame) RB_REQUIRE(host.stepSingleFrame(), "Run synthetic " + filename);
            RB_REQUIRE(host.emulatedFrameCount() == 3, "Emulated frames produced for " + filename);
            if (console == adapters::ConsoleId::Genesis) {
                const auto ram = host.readSaveRam();
                RB_REQUIRE(ram.size() == 8192 && ram.front() == 0x5a, "68000 writes cartridge SRAM");
                RB_REQUIRE((ram[1] & 0x30) == 0x20 && (ram[2] & 0x30) == 0x10,
                           "Active-low Genesis B and C reach distinct controller ports");
                RB_REQUIRE(!host.videoBuffer().snapshot().rgbaPixels.empty(), "Genesis produces video");
                const auto picture = host.videoBuffer().snapshot();
                RB_REQUIRE(picture.width == 1280 && picture.height == 224,
                           "Genesis presents the active picture without overscan palette artifacts");
                RB_REQUIRE(host.audioBuffer().availableFrames() > 0, "Genesis mixes FM and PSG");
            }
            if (console == adapters::ConsoleId::N64) {
                const auto frame = host.videoBuffer().snapshot();
                RB_REQUIRE(!frame.rgbaPixels.empty() && !host.isShutdownRequested(), "GLideN64 produces a GPU frame");
                bool red = false;
                for (std::size_t i = 0; i + 3 < frame.rgbaPixels.size(); i += 4)
                    red |= frame.rgbaPixels[i] > 180 && frame.rgbaPixels[i+1] < 60 && frame.rgbaPixels[i+2] < 60;
                const auto* ram = static_cast<const std::uint32_t*>(coreApi.retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
                RB_REQUIRE(ram && ram[0x10000/4] == 0xf801f801, "N64 CPU executes the original framebuffer program");
                RB_REQUIRE(red, "Original N64 framebuffer passes through GLideN64 and Kit2D readback");
            }
            auto state = host.serializeState(&error);
            RB_REQUIRE(!state.empty(), "Save synthetic " + filename + ": " + error);
            RB_REQUIRE(host.unserializeState(state, &error), "Restore synthetic " + filename + ": " + error);
            if (console == adapters::ConsoleId::N64) {
                auto battery = host.readSaveRam();
                RB_REQUIRE(battery.size() == 0x48800, "Next exposes the compatible cartridge/controller-pak save prefix");
                battery.front() = 0xa5;
                RB_REQUIRE(host.writeSaveRam(battery) && host.readSaveRam() == battery, "N64 battery save round-trip");
                const auto beforeStart = host.emulatedFrameCount();
                const auto startTime = std::chrono::steady_clock::now();
                const auto targetFps = host.timingInfo().fps;
                RB_REQUIRE(host.start(), "Start N64 on the actual gameplay thread");
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (host.emulatedFrameCount() < 6 && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                host.pause();
                RB_REQUIRE(host.emulatedFrameCount() >= 6 && !host.isShutdownRequested(), "GPU context migrates to gameplay");
                const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
                RB_REQUIRE(host.emulatedFrameCount() - beforeStart <= elapsed * targetFps + 2,
                           "N64 coroutine preserves the host frame limiter on the gameplay thread");
                host.setCoreOption("mupen64plus-43screensize", "960x720");
                host.unloadRom();
                RB_REQUIRE(host.loadRom(loadPath, rom, &error), "Reload N64 at its selected resolution: " + error);
                for (int i = 0; i < 3; ++i) RB_REQUIRE(host.stepSingleFrame(), "Resize N64 GPU output");
                const auto resized = host.videoBuffer().snapshot();
                RB_REQUIRE(resized.width == 960 && resized.height == 720 && !host.isShutdownRequested(),
                           "Restart applies the core resolution to its new offscreen framebuffer");
                RB_REQUIRE(host.reset() && host.stepSingleFrame() && !host.isShutdownRequested(), "Paused GPU reset/frame advance");
                host.unloadRom();
                RB_REQUIRE(host.loadRom(loadPath, test::makeN64RdpReadbackRom(), &error),
                           "Load original GPU-to-RDRAM readback fixture: " + error);
                for (int i = 0; i < 8; ++i)
                    RB_REQUIRE(host.stepSingleFrame() && !host.isShutdownRequested(),
                               "One-cycle RDP drawing and framebuffer readback do not produce GL errors");
                const auto readback = host.videoBuffer().snapshot();
                bool green = false;
                for (std::size_t i = 0; i + 3 < readback.rgbaPixels.size(); i += 4)
                    green |= readback.rgbaPixels[i] < 60 && readback.rgbaPixels[i+1] > 180 &&
                        readback.rgbaPixels[i+2] < 60;
                RB_REQUIRE(green, "GPU-only primitive rectangle survives framebuffer-to-RDRAM copying");
                host.unloadRom();
                host.setCoreOption("mupen64plus-rdp-plugin", "angrylion");
                host.setCoreOption("mupen64plus-rsp-plugin", "cxd4");
                RB_REQUIRE(host.loadRom(loadPath, rom, &error), "Next's explicit software renderer loads: " + error);
                for (int i = 0; i < 3; ++i) RB_REQUIRE(host.stepSingleFrame(), "Software N64 frame");
                const auto software = host.videoBuffer().snapshot();
                RB_REQUIRE(!software.rgbaPixels.empty() && !host.isShutdownRequested(), "Angrylion software fallback produces video");
            }
            if (console == adapters::ConsoleId::Genesis) testGenesisReload(host, rom);
        }
        host.unloadCore();
        }
    }
    std::filesystem::remove_all(root);
#endif
}

int main() {
    return test::runTestSuite("ConsoleSupportTests", [] {
        testConsoleProfilesAndAnalog();
        testAnalogDpadToggleForEveryConsole();
        testAnalogGameplaySwitchForEveryConsole();
        testSeparateMappingSections();
        testDiscFileSystemAndIdentity();
        testBundledCoresInitialize();
    });
}
