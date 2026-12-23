#include "TestHarness.hpp"

#include "retroblast/adapters/CoreRegistry.hpp"
#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/host/CoreBackend.hpp"
#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/host/MockNesCore.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/PortAssigner.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <future>
#include <thread>
#include <vector>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::host;

std::vector<std::uint8_t> makeBootableSyntheticNesRom() {
    // 100% synthetic minimal NROM-128 iNES ROM: 16-byte header + 16KB PRG + 8KB CHR.
    // 6502 program at $8000: SEI; CLD; JMP $8000 (clean idle loop, zero copyrighted data).
    std::vector<std::uint8_t> rom(16 + 16384 + 8192, 0);
    rom[0] = 'N';
    rom[1] = 'E';
    rom[2] = 'S';
    rom[3] = 0x1A;
    rom[4] = 1; // 1x 16KB PRG-ROM
    rom[5] = 1; // 1x 8KB CHR-ROM
    rom[6] = 0x00;
    rom[7] = 0x00;

    // Code at $8000
    rom[16 + 0] = 0x78; // SEI
    rom[16 + 1] = 0xD8; // CLD
    rom[16 + 2] = 0x4C; // JMP $8000
    rom[16 + 3] = 0x00;
    rom[16 + 4] = 0x80;

    // NMI / RESET / IRQ vectors at $FFFA-$FFFF -> $8000
    rom[16 + 0x3FFA] = 0x00; rom[16 + 0x3FFB] = 0x80;
    rom[16 + 0x3FFC] = 0x00; rom[16 + 0x3FFD] = 0x80;
    rom[16 + 0x3FFE] = 0x00; rom[16 + 0x3FFF] = 0x80;
    return rom;
}

void testMockCoreLifecycleCheatsSavesAndThreading() {
    MockNesCore::resetState();
    auto registry = CoreRegistry::createDefaultPhase0();
    const auto* nes = registry.findAdapter(ConsoleId::Nes);
    const auto* coreDesc = registry.defaultCoreForConsole(ConsoleId::Nes);
    RB_REQUIRE(nes != nullptr && coreDesc != nullptr, "Phase 0 NES adapter and core registered");

    LibretroHost host;
    host.setInputCallbacks({
        []() {},
        [](unsigned port, unsigned device, unsigned, unsigned id) -> std::int16_t {
            if (port == 0 && device == RETRO_DEVICE_JOYPAD && id == RETRO_DEVICE_ID_JOYPAD_MASK) {
                return static_cast<std::int16_t>(1u << RETRO_DEVICE_ID_JOYPAD_A);
            }
            return 0;
        }
    });

    HostConfig cfg;
    cfg.preferredRegion = Region::Pal;
    std::string err;
    RB_REQUIRE(host.loadCore(MockNesCore::create(), *nes, *coreDesc, cfg, &err), "Load mock core: " + err);
    RB_REQUIRE(MockNesCore::state().initCount == 1, "retro_init called once");

    RB_REQUIRE(!host.requiresContentFile("NoFile.NES") && !host.requiresContentFile("NoFile.unif"),
        "FCEUmm content override accepts raw ROM bytes despite its default full-path requirement");
    const auto rom = makeBootableSyntheticNesRom();
    RB_REQUIRE(host.loadRom("synthetic_pal.nes", rom, &err), "Load ROM: " + err);
    RB_REQUIRE(host.timingInfo().detectedRegion == Region::Pal, "PAL region option honored");
    RB_REQUIRE(host.timingInfo().fps < 51.0 && host.timingInfo().fps > 49.0, "PAL 50 Hz timing detected");

    // Step frames synchronously and verify RGB565 -> RGBA32 + audio ring buffer.
    RB_REQUIRE(host.stepSingleFrame(), "Step frame 1");
    RB_REQUIRE(MockNesCore::state().lastPortMask[0] == (1u << RETRO_DEVICE_ID_JOYPAD_A), "Input reached core");
    VideoFrame frame;
    std::uint64_t seen = 0;
    RB_REQUIRE(host.videoBuffer().copyLatest(frame, seen), "Video frame published");
    RB_REQUIRE(frame.width == 256 && frame.height == 240 && frame.rgbaPixels.size() == 256u * 240u * 4u,
        "RGBA32 frame dimensions valid");
    RB_REQUIRE(host.audioBuffer().availableFrames() == 800, "Audio frames pushed into ring buffer");

    // Apply grouped NES Game Genie regression cheat and verify automatic reapplication on reset & load state.
    CheatGroup keepPowerUps;
    keepPowerUps.id = "keep_powerups";
    keepPowerUps.name = "Keep power-ups when hit";
    keepPowerUps.enabled = true;
    keepPowerUps.format = CheatFormat::NesGameGenie;
    keepPowerUps.codes = { "OZTLLX", "AATLGZ", "SZLIVO" };

    std::vector<std::string> cheatErrors;
    RB_REQUIRE(host.applyCheatGroups({ keepPowerUps }, &cheatErrors), "Apply grouped cheats");
    RB_REQUIRE(cheatErrors.empty(), "No cheat translation errors");
    RB_REQUIRE(MockNesCore::state().appliedCheats.size() == 1 &&
        MockNesCore::state().appliedCheats[0].code == "OZTLLX+AATLGZ+SZLIVO",
        "Grouped cheat sent to core");

    // Serialize state, step forward, unserialize, and verify state & cheats restored.
    const auto stateData = host.serializeState(&err);
    RB_REQUIRE(!stateData.empty(), "State serialized");
    host.stepSingleFrame();
    host.stepSingleFrame();
    const int resetBefore = MockNesCore::state().cheatResetCount;
    RB_REQUIRE(host.unserializeState(stateData, &err), "State unserialized");
    RB_REQUIRE(MockNesCore::state().frameCounter == 1, "Frame counter restored from state");
    RB_REQUIRE(MockNesCore::state().cheatResetCount == resetBefore + 1, "Cheats reapplied after state load");

    RB_REQUIRE(host.reset(), "Core reset");
    RB_REQUIRE(MockNesCore::state().cheatResetCount == resetBefore + 2, "Cheats reapplied after reset");

    // Run on controlled execution thread briefly, then cleanly pause & unload.
    RB_REQUIRE(host.start(), "Start controlled execution thread");
    std::this_thread::sleep_for(std::chrono::milliseconds(55));
    host.pause();
    const auto countAfterPause = host.emulatedFrameCount();
    RB_REQUIRE(countAfterPause > 3, "Execution thread advanced emulated frames");
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    RB_REQUIRE(host.emulatedFrameCount() == countAfterPause, "Paused thread does not advance frames");

    host.unloadCore();
    RB_REQUIRE(MockNesCore::state().unloadCount == 1 && MockNesCore::state().deinitCount == 1,
        "Core cleanly unloaded and deinitialized");
}

void testClownGenesisControllerMapping() {
    MockNesCore::resetState();
    const auto registry = CoreRegistry::createDefaultPhase0(true);
    LibretroHost host;
    unsigned pressed = RETRO_DEVICE_ID_JOYPAD_B;
    host.setInputCallbacks({[] {}, [&](unsigned port, unsigned, unsigned, unsigned id) -> std::int16_t {
        return port == 0 && id == pressed;
    }});
    std::string error;
    RB_REQUIRE(host.loadCore(MockNesCore::create(), *registry.findAdapter(ConsoleId::Genesis),
        *registry.findCore("clownmdemu"), {}, &error), "Load mock core with ClownMDEmu input layout: " + error);
    RB_REQUIRE(host.loadRom("input.nes", makeBootableSyntheticNesRom(), &error), "Load controller fixture");
    const std::pair<unsigned, unsigned> buttons[] {
        {RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_Y},
        {RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B},
        {RETRO_DEVICE_ID_JOYPAD_R, RETRO_DEVICE_ID_JOYPAD_A},
        {RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_L},
        {RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_X},
        {RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R},
        {RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_START},
    };
    for (const auto& [canonical, core] : buttons) {
        pressed = canonical;
        RB_REQUIRE(host.stepSingleFrame() &&
            MockNesCore::state().lastPortMask[0] == (1u << core) &&
            MockNesCore::state().lastPortMask[1] == 0, "Persisted Genesis bindings reach the correct button and player");
    }
}

void testRealFceummCoreIntegration() {
#if defined(RETROBLAST_TEST_FCEUMM_PATH)
    const std::filesystem::path corePath { RETROBLAST_TEST_FCEUMM_PATH };
    RB_REQUIRE(std::filesystem::exists(corePath), "Bundled fceumm_libretro library must exist");

    auto registry = CoreRegistry::createDefaultPhase0();
    const auto* nes = registry.findAdapter(ConsoleId::Nes);
    const auto* coreDesc = registry.defaultCoreForConsole(ConsoleId::Nes);

    std::string err;
    auto backend = DynamicLibraryCoreBackend::load(corePath.string(), &err);
    RB_REQUIRE(backend != nullptr, "Failed to dlopen real fceumm_libretro: " + err);

    LibretroHost host;
    HostConfig cfg;
    cfg.preferredRegion = Region::Ntsc;
    RB_REQUIRE(host.loadCore(std::move(backend), *nes, *coreDesc, cfg, &err), "Init real FCEUmm: " + err);

    auto definitions = host.coreOptionDefinitions();
    const auto palette = std::find_if(definitions.begin(), definitions.end(), [](const auto& option) {
        return option.key == "fceumm_palette";
    });
    RB_REQUIRE(palette != definitions.end() && palette->category == "video" && palette->values.size() > 2,
        "Real core advertises video categories, labels and allowed palette values before ROM load");
    RB_REQUIRE(!palette->label.empty() && !palette->description.empty(), "Core option descriptions retained");
    host.setCoreOption(palette->key, palette->values[1].first);
    const auto updated = host.coreOptionDefinitions();
    const auto selected = std::find_if(updated.begin(), updated.end(), [](const auto& option) { return option.key == "fceumm_palette"; });
    RB_REQUIRE(selected->currentValue == palette->values[1].first, "Updated palette value reported to frontend");
    RB_REQUIRE(!host.requiresContentFile("NoFile.NES") && !host.requiresContentFile("NoFile.unif"),
        "FCEUmm content override accepts raw ROM bytes despite its default full-path requirement");
    const auto rom = makeBootableSyntheticNesRom();
    RB_REQUIRE(host.loadRom("synthetic_boot.nes", rom, &err), "Load synthetic iNES ROM into real FCEUmm: " + err);

    const auto timing = host.timingInfo();
    RB_REQUIRE(timing.fps > 59.5 && timing.fps < 61.0, "Real FCEUmm reports NTSC ~60.1 Hz FPS");
    RB_REQUIRE(timing.sampleRateHz > 40000.0, "Real FCEUmm reports valid audio sample rate");

    // Apply the grouped NES Game Genie regression cheat directly to real FCEUmm.
    CheatGroup keepPowerUps;
    keepPowerUps.id = "keep_powerups";
    keepPowerUps.name = "Keep power-ups when hit";
    keepPowerUps.enabled = true;
    keepPowerUps.format = CheatFormat::NesGameGenie;
    keepPowerUps.codes = { "OZTLLX", "AATLGZ", "SZLIVO" };
    std::vector<std::string> cheatErrors;
    RB_REQUIRE(host.applyCheatGroups({ keepPowerUps }, &cheatErrors) && cheatErrors.empty(),
        "Real FCEUmm accepted grouped Game Genie codes");

    // Wire InputRouter with frontend Turbo A + Turbo B held into real FCEUmm.
    retroblast::input::DeviceRegistry devReg;
    retroblast::input::DeviceIdentity pad;
    pad.runtimeId = 1;
    pad.controllerTypeKey = "dualshock4";
    pad.individualDeviceKey = "dualshock4:test";
    pad.baseName = "DualShock 4";
    pad.kind = retroblast::input::ControllerKind::Gamepad;
    const auto registeredPad = devReg.registerDevice(pad);

    retroblast::input::ProfileStoreMemory profiles;
    auto prof = retroblast::input::MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    prof.turboSpeed = retroblast::input::TurboSpeed::Fast;
    profiles.upsert(prof);

    retroblast::input::PortAssigner assigner;
    assigner.configure(2, false, devReg.connectedDevices());
    assigner.assignToPort(registeredPad.runtimeId, 0);

    retroblast::input::InputRouter router;
    router.configureSession(*nes, "synthetic_boot");
    devReg.setButtonState(registeredPad.runtimeId, retroblast::input::PhysicalButton::East, true);  // Turbo A
    devReg.setButtonState(registeredPad.runtimeId, retroblast::input::PhysicalButton::North, true); // Turbo B

    std::vector<int> observedTurboA;
    host.setInputCallbacks({
        [&]() {
            router.updateFrame(devReg, assigner, profiles);
            observedTurboA.push_back(
                router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A)
            );
        },
        [&](unsigned port, unsigned device, unsigned index, unsigned id) {
            return router.queryLibretroInput(port, device, index, id);
        }
    });

    // Execute 6 real 6502/PPU/APU frames and verify Turbo A pulsed 1,1,0,0,1,1 inside real FCEUmm!
    for (int i = 0; i < 6; ++i) {
        RB_REQUIRE(host.stepSingleFrame(), "Real FCEUmm stepped frame");
    }
    RB_REQUIRE(observedTurboA.size() == 6 &&
        observedTurboA[0] == 1 && observedTurboA[1] == 1 &&
        observedTurboA[2] == 0 && observedTurboA[3] == 0 &&
        observedTurboA[4] == 1 && observedTurboA[5] == 1,
        "Real FCEUmm received exact frontend Turbo A cadence");

    VideoFrame frame;
    std::uint64_t seen = 0;
    RB_REQUIRE(host.videoBuffer().copyLatest(frame, seen), "Real FCEUmm produced video frame");
    RB_REQUIRE(frame.width >= 240 && frame.height >= 224, "Real FCEUmm frame dimensions valid");
    RB_REQUIRE(host.audioBuffer().availableFrames() > 1000, "Real FCEUmm produced PCM audio samples");

    // Verify real FCEUmm state serialization & restore round-trip.
    const auto state = host.serializeState(&err);
    RB_REQUIRE(!state.empty(), "Real FCEUmm serialized state: " + err);
    RB_REQUIRE(host.unserializeState(state, &err), "Real FCEUmm restored state: " + err);

    host.unloadCore();
#endif
}

void testTimingReadDuringBlockedCoreFrame() {
    MockNesCore::resetState();
    auto registry = CoreRegistry::createDefaultPhase0();
    LibretroHost host;
    std::string error;
    RB_REQUIRE(host.loadCore(MockNesCore::create(), *registry.findAdapter(ConsoleId::Nes),
        *registry.defaultCoreForConsole(ConsoleId::Nes), {}, &error), "Load blocking core");
    RB_REQUIRE(host.loadRom("blocked.nes", makeBootableSyntheticNesRom(), &error), "Load blocked frame ROM");
    std::promise<void> entered, release;
    auto enteredFuture = entered.get_future();
    auto released = release.get_future().share();
    host.setInputCallbacks({[&] { entered.set_value(); released.wait(); }, {}});
    auto frame = std::async(std::launch::async, [&] { return host.stepSingleFrame(); });
    enteredFuture.wait();
    auto timing = std::async(std::launch::async, [&] { return host.timingInfo(); });
    const bool ready = timing.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready;
    // Always release the core before asserting so failures cannot hang teardown.
    release.set_value();
    RB_REQUIRE(frame.get(), "Blocked core frame completes after release");
    RB_REQUIRE(timing.get().baseWidth == 256, "UI receives the published geometry");
    RB_REQUIRE(ready, "UI timing reads complete while retro_run still holds the core mutex");
}

void testCoreShutdownIsDiagnosed() {
    MockNesCore::resetState();
    auto registry = CoreRegistry::createDefaultPhase0();
    auto backend = MockNesCore::create();
    auto api = backend->api();
    static retro_environment_t environment;
    static void (*setEnvironment)(retro_environment_t);
    setEnvironment = api.retro_set_environment;
    environment = nullptr;
    api.retro_set_environment = [](retro_environment_t callback) {
        environment = callback;
        setEnvironment(callback);
    };
    LibretroHost host;
    std::vector<std::pair<int, std::string>> messages;
    host.setLogCallback([&](int level, const std::string& message) { messages.emplace_back(level, message); });
    std::string error;
    RB_REQUIRE(host.loadCore(std::make_unique<StaticCoreBackend>(api, "Shutdown diagnostic"),
        *registry.findAdapter(ConsoleId::Nes), *registry.defaultCoreForConsole(ConsoleId::Nes), {}, &error),
        "Load shutdown diagnostic core: " + error);
    RB_REQUIRE(environment && environment(RETRO_ENVIRONMENT_SHUTDOWN, nullptr),
        "Core can request emulation shutdown");
    RB_REQUIRE(host.isShutdownRequested() && messages.size() == 1 &&
        messages.front().first == RETRO_LOG_WARN && messages.front().second.find("shutdown") != std::string::npos,
        "Core shutdown records its origin through the configured diagnostic sink");
}

void runAll() {
    testCoreShutdownIsDiagnosed();
    testTimingReadDuringBlockedCoreFrame();
    testMockCoreLifecycleCheatsSavesAndThreading();
    testClownGenesisControllerMapping();
    testRealFceummCoreIntegration();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("LibretroHostTests", &runAll);
}
