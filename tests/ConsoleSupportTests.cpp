#include "TestHarness.hpp"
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

using namespace retroblast;

void testConsoleProfilesAndAnalog() {
    auto registry = adapters::CoreRegistry::createDefaultPhase0();
    RB_REQUIRE(registry.registeredConsoles().size() == 8, "Eight console families registered");
    for (const auto console : registry.registeredConsoles()) {
        const auto* adapter = registry.findAdapter(console);
        const auto* core = registry.defaultCoreForConsole(console);
        RB_REQUIRE(adapter && core && core->console == console, "Every console has its own default core");
        RB_REQUIRE(adapters::consoleFromKey(adapter->profile().key) == console, "Console storage key roundtrip");
        std::set<std::string> keys;
        for (const auto& action : adapter->actions()) {
            RB_REQUIRE(keys.insert(action.key).second && action.key != "unknown", "Unique persisted action keys");
            RB_REQUIRE(adapters::actionFromKey(action.key) == action.id, "Action persistence roundtrip");
        }
        if (console != adapters::ConsoleId::Nes) RB_REQUIRE(adapter->actions().back().id == adapters::ActionId::Start, "Start is configured last");
    }
    RB_REQUIRE(registry.defaultCoreForConsole(adapters::ConsoleId::PlayStation)->coreId == "swanstation", "PS1 uses SwanStation");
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
        RB_REQUIRE(axes == expectedSticks * 4, "Analog wizard contains only the console's stick directions and clicks");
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
        RB_REQUIRE(!buttons.resultProfile().analogDpadEnabled, "Button setup preserves the analog navigation preference");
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
        bytes[0x200] = 0x46; bytes[0x201] = 0xFC; bytes[0x202] = 0x27;
        bytes[0x204] = 0x60; bytes[0x205] = 0xFE; // MOVE #$2700,SR; BRA to self.
        return {"idle.md", std::move(bytes)};
    }
    if (console == C::N64) {
        std::vector<std::uint8_t> bytes(1024 * 1024, 0);
        auto word = [&](unsigned offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i) bytes[offset+i] = static_cast<std::uint8_t>(value >> (24-8*i));
        };
        word(0, 0x80371240); word(4, 0xF); word(8, 0x80000400);
        // Original DMEM boot loop: configure NTSC VI timing, then idle.
        word(0x40, 0x3C0AA440); word(0x44, 0x34090002); word(0x48, 0xAD49000C);
        word(0x4C, 0x3409020D); word(0x50, 0xAD490018);
        word(0x54, 0x1000FFFF); word(0x58, 0);
        bytes[0x3E] = 'E';
        return {"idle.z64", std::move(bytes)};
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

void testBundledCoresInitialize() {
#ifdef RETROBLAST_TEST_CORE_DIRECTORY
    auto registry = adapters::CoreRegistry::createDefaultPhase0();
    const auto root = std::filesystem::temp_directory_path() / "retroblast_multicore_init";
    std::filesystem::create_directories(root / "bios");
    std::filesystem::create_directories(root / "saves");
    for (const auto console : registry.registeredConsoles()) {
        if (console == adapters::ConsoleId::Nes) continue;
        const auto* descriptor = registry.defaultCoreForConsole(console);
        const auto path = std::filesystem::path(RETROBLAST_TEST_CORE_DIRECTORY) / (descriptor->libraryBaseName + RETROBLAST_TEST_CORE_SUFFIX);
        std::string error;
        auto backend = host::DynamicLibraryCoreBackend::load(path.string(), &error);
        RB_REQUIRE(backend != nullptr, "Bundled " + descriptor->displayName + " opens: " + error);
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
                RB_REQUIRE(virtualPath.has_value(), "SwanStation negotiates frontend VFS");
                loadPath = *virtualPath;
            }
            RB_REQUIRE(host.loadRom(loadPath, rom, &error), "Load synthetic " + filename + ": " + error);
            host.setControllerPortDevice(0, registry.findAdapter(console)->profile().libretroControllerDevice);
            for (int frame = 0; frame < 3; ++frame) RB_REQUIRE(host.stepSingleFrame(), "Run synthetic " + filename);
            RB_REQUIRE(host.emulatedFrameCount() == 3, "Emulated frames produced for " + filename);
            auto state = host.serializeState(&error);
            RB_REQUIRE(!state.empty(), "Save synthetic " + filename + ": " + error);
            RB_REQUIRE(host.unserializeState(state, &error), "Restore synthetic " + filename + ": " + error);
        }
        host.unloadCore();
    }
    std::filesystem::remove_all(root);
#endif
}

int main() {
    return test::runTestSuite("ConsoleSupportTests", [] {
        testConsoleProfilesAndAnalog();
        testAnalogDpadToggleForEveryConsole();
        testSeparateMappingSections();
        testDiscFileSystemAndIdentity();
        testBundledCoresInitialize();
    });
}
