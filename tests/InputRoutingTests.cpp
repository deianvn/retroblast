#include "TestHarness.hpp"
#include "retroblast/input/NavigationProfile.hpp"
#include "retroblast/input/KeyboardController.hpp"
#include "retroblast/adapters/StandardConsoleAdapter.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/MappingWizard.hpp"
#include "retroblast/input/MenuShortcutCapture.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/input/TurboScheduler.hpp"

#include <libretro.h>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::input;

void finishMappingHold(MappingWizard& wizard) {
    RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Input starts a two-second hold");
    RB_REQUIRE(wizard.tick(MappingWizard::Clock::now() + std::chrono::seconds(2)), "Complete the hold without sleeping");
}

DeviceIdentity makeDualShock4(DeviceRuntimeId runtimeId, const std::string& serial) {
    DeviceIdentity id;
    id.runtimeId = runtimeId;
    id.controllerTypeKey = "dualshock4";
    id.individualDeviceKey = "dualshock4:" + serial;
    id.baseName = "DualShock 4";
    id.vendorId = 0x054C;
    id.productId = 0x09CC;
    id.serial = serial;
    id.kind = ControllerKind::Gamepad;
    return id;
}

void testTwoIdenticalDualShock4IndependentProfilesAndAnyP1() {
    NesAdapter nes;
    DeviceRegistry registry;
    const auto ps4A = registry.registerDevice(makeDualShock4(101, "SN-AAA"));
    RB_REQUIRE(ps4A.displayName == "DualShock 4", "Single DS4 omits numeric suffix");
    const auto ps4B = registry.registerDevice(makeDualShock4(202, "SN-BBB"));

    const auto ps4ALive = registry.findIdentity(ps4A.runtimeId);
    const auto ps4BLive = registry.findIdentity(ps4B.runtimeId);
    RB_REQUIRE(ps4ALive.has_value() && ps4ALive->displayName == "DualShock 4 #1",
        "First DS4 should be labeled #1 once a second identical pad connects");
    RB_REQUIRE(ps4BLive.has_value() && ps4BLive->displayName == "DualShock 4 #2",
        "Second DS4 should be labeled #2");

    // Map DS4 #1 with South -> A, West -> B.
    auto profileA = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    profileA.individualDeviceKey = ps4A.individualDeviceKey;
    profileA.bindings[ActionId::A] = PhysicalControl::fromButton(PhysicalButton::South);
    profileA.bindings[ActionId::B] = PhysicalControl::fromButton(PhysicalButton::West);

    // Map DS4 #2 independently with East -> A, North -> B.
    auto profileB = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    profileB.individualDeviceKey = ps4B.individualDeviceKey;
    profileB.bindings[ActionId::A] = PhysicalControl::fromButton(PhysicalButton::East);
    profileB.bindings[ActionId::B] = PhysicalControl::fromButton(PhysicalButton::North);

    ProfileStoreMemory profiles;
    profiles.upsert(profileA);
    profiles.upsert(profileB);

    // Assign DS4 #2 to Player 1 and leave DS4 #1 Unassigned (single-player isolation).
    PortAssigner assigner;
    assigner.configure(1, false, registry.connectedDevices());
    RB_REQUIRE(assigner.moveLeft(ps4B.runtimeId) == AssignmentResult::Success, "DS4 #2 can claim Player 1");
    RB_REQUIRE(assigner.deviceForPort(0) == ps4B.runtimeId, "DS4 #2 must be Player 1");
    RB_REQUIRE(!assigner.portForDevice(ps4A.runtimeId).has_value(), "DS4 #1 must remain unassigned");

    InputRouter router;
    router.configureSession(nes, "smb1");

    // Unassigned DS4 #1 presses A: must NOT affect Player 1.
    registry.setButtonState(ps4A.runtimeId, PhysicalButton::South, true);
    router.updateFrame(registry, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == 0, "Unassigned controller must not control gameplay");

    // Assigned DS4 #2 presses East (its own mapped A button).
    registry.setButtonState(ps4B.runtimeId, PhysicalButton::East, true);
    router.updateFrame(registry, assigner, profiles);
    RB_REQUIRE(
        router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A) == 1,
        "DS4 #2 East must trigger NES A on Player 1"
    );

    // Now configure 2-player mode and swap ports: DS4 #1 -> P1, DS4 #2 -> P2.
    // Player port must NEVER alter a controller's own mapping.
    registry.clearAllStates();
    assigner.configure(2, false, registry.connectedDevices());
    RB_REQUIRE(assigner.assignToPort(ps4A.runtimeId, 0) == AssignmentResult::Success, "DS4 #1 -> P1");
    RB_REQUIRE(assigner.assignToPort(ps4B.runtimeId, 1) == AssignmentResult::Success, "DS4 #2 -> P2");

    registry.setButtonState(ps4A.runtimeId, PhysicalButton::South, true);
    registry.setButtonState(ps4B.runtimeId, PhysicalButton::North, true);
    router.updateFrame(registry, assigner, profiles);

    RB_REQUIRE(
        router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A) == 1,
        "DS4 #1 South triggers P1 A"
    );
    RB_REQUIRE(
        router.queryLibretroInput(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B) == 1,
        "DS4 #2 North triggers P2 B regardless of port"
    );
}

void testFourPlayerOccupiedSwapDisconnectAndReconnect() {
    DeviceRegistry registry;
    const auto p1 = registry.registerDevice(makeDualShock4(1, "S1"));
    const auto p2 = registry.registerDevice(makeDualShock4(2, "S2"));
    const auto p3 = registry.registerDevice(makeDualShock4(3, "S3"));
    const auto p4 = registry.registerDevice(makeDualShock4(4, "S4"));

    DeviceIdentity remote;
    remote.runtimeId = 99;
    remote.controllerTypeKey = "tv_remote";
    remote.individualDeviceKey = "tv_remote:0";
    remote.baseName = "TV Remote";
    remote.kind = ControllerKind::TvRemote;
    const auto remoteReg = registry.registerDevice(remote);

    PortAssigner assigner;
    assigner.configure(4, false, registry.connectedDevices());

    // TV remote cannot claim gameplay port when game does not support TV remote.
    RB_REQUIRE(
        assigner.assignToPort(remoteReg.runtimeId, 0) == AssignmentResult::RemoteNotSupportedForGameplay,
        "TV remote must be rejected for NES gameplay"
    );

    RB_REQUIRE(assigner.moveLeft(p1.runtimeId) == AssignmentResult::Success, "p1 claims P1");
    // p2 trying to steal occupied P1 via self-assignment must fail without replacing p1.
    RB_REQUIRE(assigner.moveLeft(p2.runtimeId) == AssignmentResult::SlotOccupied, "Occupied slot cannot be silently stolen");
    RB_REQUIRE(assigner.deviceForPort(0) == p1.runtimeId, "p1 remains Player 1");

    // Each direction selects its matching player position.
    RB_REQUIRE(assigner.moveRight(p2.runtimeId) == AssignmentResult::Success, "p2 -> P2");
    RB_REQUIRE(assigner.moveUp(p3.runtimeId) == AssignmentResult::Success, "p3 -> P3");
    RB_REQUIRE(assigner.moveDown(p4.runtimeId) == AssignmentResult::Success, "p4 -> P4");

    // Explicit swap succeeds.
    RB_REQUIRE(assigner.assignToPort(p2.runtimeId, 0, true) == AssignmentResult::Success, "Explicit swap P2 <-> P1");
    RB_REQUIRE(assigner.deviceForPort(0) == p2.runtimeId && assigner.deviceForPort(1) == p1.runtimeId, "Swap updated both slots");

    // Export preferences and repopulate when devices connect in reversed order.
    const auto prefs = assigner.exportPreferences();
    PortAssigner nextLaunch;
    nextLaunch.configure(4, false, { p4, p3, p1, p2 });
    nextLaunch.prepopulatePreferences(prefs);
    RB_REQUIRE(!nextLaunch.deviceForPort(0) && !nextLaunch.deviceForPort(1), "Multiple gamepads require manual assignment even with saved preferences");

    // Disconnect P1 (p2) -> requires pause & reconnect; reconnect with brand new runtime ID restores P1.
    RB_REQUIRE(assigner.onDeviceDisconnected(p2.runtimeId), "Assigned player disconnect reports true");
    RB_REQUIRE(assigner.hasAnyReconnectPending(), "Reconnect must be pending");
    RB_REQUIRE(!assigner.canStartGame(), "Cannot play while P1 awaits reconnect");

    auto p2Reconnected = makeDualShock4(777, "S2");
    assigner.onDeviceConnected(p2Reconnected);
    RB_REQUIRE(!assigner.hasAnyReconnectPending(), "Matching identity reconnected automatically");
    RB_REQUIRE(assigner.deviceForPort(0) == 777, "Reconnected controller reclaimed Player 1 regardless of runtime ID");
}

void testWizardCaptureReleaseDriftConflictAndCancel() {
    NesAdapter nes;
    const auto target = makeDualShock4(10, "WIZ-1");
    const auto other = makeDualShock4(20, "WIZ-2");

    auto original = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    original.bindings[ActionId::A] = PhysicalControl::fromButton(PhysicalButton::South);

    MappingWizard wizard;
    wizard.begin(nes, target, original, true);
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Wizard starts waiting for input");
    RB_REQUIRE(wizard.totalSteps() == 10, "NES wizard has 10 steps");

    // Ignore other controller events.
    RB_REQUIRE(!wizard.handleEvent({ other.runtimeId, PhysicalControl::fromButton(PhysicalButton::DPadUp), true, 1.0f }),
        "Must ignore other controller");

    // Ignore analog stick drift below threshold.
    RB_REQUIRE(!wizard.handleEvent({ target.runtimeId, PhysicalControl::fromAxis(PhysicalAxis::LeftY, false), true, 0.30f }),
        "Must ignore stick drift below capture threshold");

    // Menu safety: Guide button must not be captured.
    RB_REQUIRE(!wizard.handleEvent({ target.runtimeId, PhysicalControl::fromButton(PhysicalButton::Guide), true, 1.0f }),
        "Must reserve Guide button for Pause menu");

    // Press captures and waits for release (does NOT advance yet!).
    const auto upBtn = PhysicalControl::fromButton(PhysicalButton::DPadUp);
    RB_REQUIRE(wizard.handleEvent({ target.runtimeId, upBtn, true, 1.0f }), "Press accepted");
    RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Must hold before committing input");
    RB_REQUIRE(wizard.currentStepIndex() == 0, "Step must not advance before hold completes");
    finishMappingHold(wizard);
    RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease && wizard.currentStepIndex() == 1,
        "Completed hold advances prompt immediately, with release protection");

    // Release unlocks step 1.
    RB_REQUIRE(wizard.handleEvent({ target.runtimeId, upBtn, false, 0.0f }), "Release accepted");
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Back to waiting for next action");
    RB_REQUIRE(wizard.currentStepIndex() == 1, "Advanced to step 1 after release");

    // Back returns to step 0.
    RB_REQUIRE(wizard.goBack() && wizard.currentStepIndex() == 0, "Back returns to previous step");

    // Conflict clearing: binding South to DPadUp clears existing ActionId::A binding.
    const auto southBtn = PhysicalControl::fromButton(PhysicalButton::South);
    wizard.handleEvent({ target.runtimeId, southBtn, true, 1.0f });
    RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::A).has_value(), "Short hold leaves conflicting binding untouched");
    finishMappingHold(wizard);
    RB_REQUIRE(wizard.lastClearedConflict() == ActionId::A, "Conflicting action A should be cleared");
    RB_REQUIRE(!wizard.workingProfile().bindingFor(ActionId::A).has_value(), "Cleared conflict removed from working profile");

    // Cancel preserves original mapping untouched.
    wizard.cancel();
    RB_REQUIRE(wizard.state() == WizardState::Canceled, "Wizard state is Canceled");
    RB_REQUIRE(
        wizard.resultProfile().bindingFor(ActionId::A) == PhysicalControl::fromButton(PhysicalButton::South),
        "Cancel must preserve original mapping"
    );

    // Optional Turbo steps can be skipped and full review confirmed.
    wizard.begin(nes, target, original, false);
    const std::array<PhysicalButton, 6> stepButtons {
        PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight,
        PhysicalButton::West, PhysicalButton::South
    };
    for (PhysicalButton btn : stepButtons) {
        const auto ctrl = PhysicalControl::fromButton(btn);
        wizard.handleEvent({ target.runtimeId, ctrl, true, 1.0f });
        finishMappingHold(wizard);
        wizard.handleEvent({ target.runtimeId, ctrl, false, 0.0f });
    }
    // Turbo buttons precede the final Select and Start steps.
    RB_REQUIRE(wizard.skipCurrent(), "Optional Turbo B can be skipped");
    RB_REQUIRE(wizard.skipCurrent(), "Optional Turbo A can be skipped");
    RB_REQUIRE(wizard.currentAction()->id == ActionId::Select, "Select is the penultimate mapping step");
    const auto select = PhysicalControl::fromButton(PhysicalButton::Back);
    wizard.handleEvent({target.runtimeId, select, true, 1});
    finishMappingHold(wizard);
    wizard.handleEvent({target.runtimeId, select, false, 0});
    RB_REQUIRE(wizard.currentAction()->id == ActionId::Start, "Start is the final mapping step");
    const auto start = PhysicalControl::fromButton(PhysicalButton::Start);
    wizard.handleEvent({target.runtimeId, start, true, 1});
    finishMappingHold(wizard);
    wizard.handleEvent({target.runtimeId, start, false, 0});
    RB_REQUIRE(wizard.state() == WizardState::Review, "Reached review screen after all 10 steps");
    RB_REQUIRE(wizard.confirm(), "Complete layout confirms cleanly");
    RB_REQUIRE(!wizard.resultProfile().bindingFor(ActionId::TurboA).has_value(), "Skipped optional action cleared");
}

void testFrontendTurboCadenceAndPauseChord() {
    NesAdapter nes;
    DeviceRegistry registry;
    const auto pad1 = registry.registerDevice(makeDualShock4(55, "TURBO-1"));
    const auto pad2 = registry.registerDevice(makeDualShock4(56, "TURBO-2"));

    ProfileStoreMemory profiles;
    auto prof1 = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    prof1.individualDeviceKey = pad1.individualDeviceKey;
    prof1.turboSpeed = TurboSpeed::Fast; // 2 frames on, 2 frames off
    profiles.upsert(prof1);

    auto prof2 = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    prof2.individualDeviceKey = pad2.individualDeviceKey;
    prof2.turboSpeed = TurboSpeed::VeryFast; // 1 frame on, 1 frame off
    profiles.upsert(prof2);

    PortAssigner assigner;
    assigner.configure(2, false, registry.connectedDevices());
    assigner.assignToPort(pad1.runtimeId, 0);
    assigner.assignToPort(pad2.runtimeId, 1);

    InputRouter router;
    router.configureSession(nes, "contra");

    // Hold Turbo A (East) + Turbo B (North) on P1 (Fast: 2 on, 2 off),
    // and Turbo B (North) + regular A (South) on P2 (VeryFast: 1 on, 1 off, regular A stays solid).
    registry.setButtonState(pad1.runtimeId, PhysicalButton::East, true);
    registry.setButtonState(pad1.runtimeId, PhysicalButton::North, true);
    registry.setButtonState(pad2.runtimeId, PhysicalButton::North, true);
    registry.setButtonState(pad2.runtimeId, PhysicalButton::South, true);

    const std::array<int, 6> expectedFast { 1, 1, 0, 0, 1, 1 };
    const std::array<int, 6> expectedVeryFast { 1, 0, 1, 0, 1, 0 };
    for (int i = 0; i < 6; ++i) {
        router.updateFrame(registry, assigner, profiles);
        const int p1A = router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A);
        const int p1B = router.queryLibretroInput(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B);
        const int p2A = router.queryLibretroInput(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A);
        const int p2B = router.queryLibretroInput(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B);
        RB_REQUIRE(p1A == expectedFast[static_cast<std::size_t>(i)],
            "P1 Turbo A cadence mismatch at frame " + std::to_string(i));
        RB_REQUIRE(p1B == expectedFast[static_cast<std::size_t>(i)],
            "P1 Turbo B cadence mismatch at frame " + std::to_string(i));
        RB_REQUIRE(p2A == 1, "Regular A held on P2 must stay continuously pressed while Turbo B oscillates");
        RB_REQUIRE(p2B == expectedVeryFast[static_cast<std::size_t>(i)],
            "P2 Turbo B VeryFast cadence mismatch at frame " + std::to_string(i));
    }

    // Verify Slow (5 on, 5 off) and Medium (3 on, 3 off) half periods & wizard speed cycling.
    RB_REQUIRE(turboHalfPeriodFrames(TurboSpeed::Slow) == 5, "Slow turbo half-period is 5 frames");
    RB_REQUIRE(turboHalfPeriodFrames(TurboSpeed::Medium) == 3, "Medium turbo half-period is 3 frames");
    MappingWizard wiz;
    wiz.begin(nes, pad1, prof1, true);
    RB_REQUIRE(wiz.cycleTurboSpeed(1) == TurboSpeed::VeryFast, "Cycling Fast -> VeryFast");
    RB_REQUIRE(wiz.cycleTurboSpeed(1) == TurboSpeed::Slow, "Cycling VeryFast -> Slow wraps cleanly");

    // Menu safety pause chord (Start + Back) produces a single rising edge.
    registry.clearAllStates();
    registry.setButtonState(pad1.runtimeId, PhysicalButton::Start, true);
    registry.setButtonState(pad1.runtimeId, PhysicalButton::Back, true);
    router.updateFrame(registry, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Start+Select chord should trigger pause");
    router.updateFrame(registry, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Held chord must not retrigger every frame");
}

void testOptionalAnalogDpadMappingAndRouting() {
    NesAdapter nes;
    DeviceRegistry devices;
    const auto target = devices.registerDevice(makeDualShock4(91, "analog"));
    const auto original = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    MappingWizard wizard;
    wizard.begin(nes, target, original, true, true);
    RB_REQUIRE(wizard.totalSteps() == 14, "Opt-in adds four stick steps");
    for (int i = 0; i < 8; ++i) RB_REQUIRE(wizard.skipCurrent(), "Keep existing digital bindings before stick mapping");
    const PhysicalControl directions[] = {
        PhysicalControl::fromAxis(PhysicalAxis::RightY, false), PhysicalControl::fromAxis(PhysicalAxis::RightY, true),
        PhysicalControl::fromAxis(PhysicalAxis::RightX, false), PhysicalControl::fromAxis(PhysicalAxis::RightX, true)
    };
    RB_REQUIRE(!wizard.handleEvent({91, PhysicalControl::fromButton(PhysicalButton::DPadUp), true, 1}),
        "Supplementary stick mapping rejects buttons");
    RB_REQUIRE(!wizard.handleEvent({91, PhysicalControl::fromAxis(PhysicalAxis::LeftTrigger, true), true, 1}),
        "Supplementary stick mapping rejects triggers");
    for (const auto& direction : directions) {
        RB_REQUIRE(!wizard.handleEvent({92, direction, true, 1}), "Other devices cannot map the stick");
        RB_REQUIRE(!wizard.handleEvent({91, direction, true, 0.3f}), "Stick drift ignored");
        if (wizard.currentAction()->id == ActionId::AnalogLeft) {
            RB_REQUIRE(!wizard.handleEvent({91, PhysicalControl::fromAxis(PhysicalAxis::RightY, true), true, 1}),
                "A repeated Down movement cannot be captured as Left");
            RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::AnalogDown) == directions[1],
                "Wrong-axis movement cannot clear the completed Down mapping");
        }
        RB_REQUIRE(wizard.handleEvent({91, direction, true, 1}), "Begin holding stick direction");
        finishMappingHold(wizard);
        RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "Stick must return to neutral");
        RB_REQUIRE(!wizard.handleEvent({91, direction, false, 0.50f}), "Below capture threshold is not a neutral release");
        const auto otherAxis = direction.axis == PhysicalAxis::RightX ? PhysicalAxis::RightY : PhysicalAxis::RightX;
        RB_REQUIRE(!wizard.handleEvent({91, PhysicalControl::fromAxis(otherAxis, true), false, 0}),
            "Neutral on another axis does not release the captured axis");
        const auto oppositeSign = PhysicalControl::fromAxis(direction.axis, direction.kind == PhysicalControlKind::AxisNegative);
        RB_REQUIRE(wizard.handleEvent({91, oppositeSign, false, 0.05f}), "Neutral with opposite sign advances exactly one step");
    }
    RB_REQUIRE(wizard.currentAction()->id == ActionId::Select, "Select follows optional stick mapping");
    RB_REQUIRE(wizard.skipCurrent(), "Keep existing Select mapping");
    RB_REQUIRE(wizard.currentAction()->id == ActionId::Start, "Start remains last with analog enabled");
    RB_REQUIRE(wizard.skipCurrent(), "Keep existing Start mapping");
    RB_REQUIRE(wizard.confirm(), "Confirm digital and analog mapping");
    auto profile = wizard.resultProfile();
    RB_REQUIRE(profile.analogDpadEnabled, "Opt-in recorded");
    RB_REQUIRE(profile.bindingFor(ActionId::DPadUp) == original.bindingFor(ActionId::DPadUp), "D-pad retained");
    ProfileStoreMemory profiles;
    profiles.upsert(profile);
    PortAssigner assigner;
    assigner.configure(1, false, devices.connectedDevices());
    assigner.assignToPort(91, 0);
    InputRouter router;
    router.configureSession(nes, "analog_game");
    devices.setAxisState(91, PhysicalAxis::RightX, 1.0f);
    devices.setButtonState(91, PhysicalButton::DPadUp, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == ((1u << RETRO_DEVICE_ID_JOYPAD_UP) | (1u << RETRO_DEVICE_ID_JOYPAD_RIGHT)),
        "Configured right stick and D-pad both route movement");
    devices.clearAllStates();
    devices.setAxisState(91, PhysicalAxis::LeftX, 1.0f);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == 0, "Unconfigured left stick cannot move D-pad");
    wizard.begin(nes, target, profile, true, false);
    RB_REQUIRE(wizard.totalSteps() == 10 && !wizard.workingProfile().analogDpadEnabled, "No skips stick setup");
    wizard.cancel();
    RB_REQUIRE(wizard.resultProfile().analogDpadEnabled, "Cancel preserves prior analog choice");
    profile.analogDpadEnabled = false;
    profiles.upsert(profile);
    devices.setAxisState(91, PhysicalAxis::RightX, 1.0f);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == 0, "Declining analog prevents automatic stick movement");
}

void testMenuShortcutCaptureAndRouting() {
    DeviceLiveState live;
    live.connected = true;
    live.buttons[static_cast<std::size_t>(PhysicalButton::South)] = true;
    MenuShortcutCapture capture;
    capture.begin(51, true, live);
    auto event = [&](PhysicalButton button, bool pressed, DeviceRuntimeId id = 51) {
        return capture.handleEvent({id, PhysicalControl::fromButton(button), pressed, pressed ? 1.0f : 0.0f});
    };
    event(PhysicalButton::South, false); // Release the UI activation button first.
    RB_REQUIRE(!event(PhysicalButton::Start, true, 52), "Wrong controller cannot record shortcut");
    RB_REQUIRE(!capture.handleEvent({51, PhysicalControl::fromAxis(PhysicalAxis::LeftX, true), true, 1}), "Axis motion cannot be a menu button");
    event(PhysicalButton::Back, true);
    event(PhysicalButton::Back, false);
    event(PhysicalButton::Start, true);
    event(PhysicalButton::Start, false);
    RB_REQUIRE(!capture.completed(), "Sequential presses do not count as a combination");
    event(PhysicalButton::Back, true);
    event(PhysicalButton::Start, true);
    event(PhysicalButton::Back, false);
    RB_REQUIRE(!capture.completed(), "Wait until all shortcut buttons are released");
    event(PhysicalButton::Start, false);
    RB_REQUIRE(capture.completed() && capture.buttons() == std::vector<PhysicalButton>({PhysicalButton::Back, PhysicalButton::Start}),
        "Record a simultaneous Select + Start chord");
    DeviceRegistry devices;
    devices.registerDevice(makeDualShock4(51, "shortcut1"));
    devices.registerDevice(makeDualShock4(52, "shortcut2"));
    PortAssigner assigner;
    assigner.configure(2, false, devices.connectedDevices());
    assigner.assignToPort(51, 0);
    assigner.assignToPort(52, 1);
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    profile.menuShortcut = capture.buttons();
    ProfileStoreMemory profiles;
    profiles.upsert(profile);
    NesAdapter nes;
    InputRouter router;
    router.configureSession(nes, "shortcuts");
    devices.setButtonState(51, PhysicalButton::Back, true);
    devices.setButtonState(52, PhysicalButton::Start, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Do not combine buttons from different controllers");
    devices.setButtonState(51, PhysicalButton::Start, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Custom chord opens menu");
    RB_REQUIRE(router.portBitmask(0) == 0, "Recognized menu chord is withheld from game input");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Held chord triggers only once");
    devices.clearAllStates();
    capture.begin(51, false, devices.stateOf(51));
    event(PhysicalButton::RightStick, true);
    event(PhysicalButton::RightStick, false);
    RB_REQUIRE(capture.completed() && capture.buttons() == std::vector<PhysicalButton>({PhysicalButton::RightStick}),
        "Stick click can be a single menu button");
    profile.menuShortcut = capture.buttons();
    profiles.upsert(profile);
    devices.setButtonState(51, PhysicalButton::Guide, true);
    devices.setButtonState(51, PhysicalButton::Start, true);
    devices.setButtonState(51, PhysicalButton::Back, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Custom shortcut replaces Guide and the default chord");
    devices.setButtonState(51, PhysicalButton::RightStick, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Recorded R3 click opens menu");
    router.suppressPauseUntilReleased();
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(!router.consumePauseRequest(), "Resuming with Back also bound as menu shortcut cannot reopen the menu");
    devices.setButtonState(51, PhysicalButton::RightStick, false);
    router.updateFrame(devices, assigner, profiles);
    devices.setButtonState(51, PhysicalButton::RightStick, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Menu shortcut re-arms after release");
    capture.begin(51, true, devices.stateOf(51));
    capture.cancel();
    RB_REQUIRE(!capture.active() && !capture.completed(), "Cancel abandons pending capture");
    live.buttons.fill(false);
    live.buttons[static_cast<std::size_t>(PhysicalButton::Back)] = true;
    live.buttons[static_cast<std::size_t>(PhysicalControl::fromRawButton(8).button)] = true;
    capture.begin(51, false, live);
    live.buttons.fill(false);
    capture.observeNeutral(live); // Raw devices also clear compatibility aliases on release.
    event(PhysicalControl::fromRawButton(9).button, true);
    event(PhysicalControl::fromRawButton(9).button, false);
    RB_REQUIRE(capture.completed(), "Raw controller aliases cannot leave recording stuck waiting for neutral");
}

void testSelectStartCaptureStickClicks() {
    NesAdapter nes;
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    MappingWizard wizard;
    const auto target = makeDualShock4(9, "clicks");
    wizard.begin(nes, target, profile);
    wizard.retestAction(ActionId::Select);
    RB_REQUIRE(!wizard.handleEvent({9, PhysicalControl::fromAxis(PhysicalAxis::LeftX, true), true, 1}),
        "Incidental movement cannot steal Select capture");
    const auto l3 = PhysicalControl::fromButton(PhysicalButton::LeftStick);
    const auto r3 = PhysicalControl::fromButton(PhysicalButton::RightStick);
    wizard.handleEvent({9, l3, true, 1});
    finishMappingHold(wizard);
    wizard.handleEvent({9, l3, false, 0});
    RB_REQUIRE(wizard.currentAction()->id == ActionId::Start, "L3 release advances to Start");
    RB_REQUIRE(!wizard.handleEvent({9, PhysicalControl::fromAxis(PhysicalAxis::RightY, true), true, 1}),
        "Incidental movement cannot steal Start capture");
    wizard.handleEvent({9, r3, true, 1});
    finishMappingHold(wizard);
    wizard.handleEvent({9, r3, false, 0});
    RB_REQUIRE(wizard.state() == WizardState::Review, "Start click completes the mapping sequence");
    RB_REQUIRE(wizard.confirm(), "Confirm L3 Select and R3 Start mappings");
    profile = wizard.resultProfile();
    DeviceRegistry devices;
    devices.registerDevice(target);
    devices.setButtonState(9, PhysicalButton::LeftStick, true);
    devices.setButtonState(9, PhysicalButton::RightStick, true);
    ProfileStoreMemory profiles;
    profiles.upsert(profile);
    PortAssigner assigner;
    assigner.configure(1, false, devices.connectedDevices());
    assigner.assignToPort(9, 0);
    InputRouter router;
    router.configureSession(nes, "clicks");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == ((1u << RETRO_DEVICE_ID_JOYPAD_SELECT) | (1u << RETRO_DEVICE_ID_JOYPAD_START)),
        "L3 and R3 reach the emulator as Select and Start");
    const auto raw = PhysicalControl::fromRawButton(255);
    RB_REQUIRE(PhysicalControl::fromKey(raw.toKey()) == raw, "Raw button identity round trips without aliasing");
    RB_REQUIRE(!PhysicalControl::fromKey("raw_btn_256") && !PhysicalControl::fromKey("raw_btn_-1"), "Invalid raw buttons rejected");
}

void testContinuousTwoSecondHold() {
    NesAdapter nes;
    const auto target = makeDualShock4(808, "hold");
    const auto original = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    MappingWizard wizard;
    wizard.begin(nes, target, original);
    const MappingWizard::TimePoint epoch {};
    const auto at = [&](int milliseconds) { return epoch + std::chrono::milliseconds(milliseconds); };
    const auto south = PhysicalControl::fromButton(PhysicalButton::South);
    wizard.handleEvent({808, south, true, 1}, at(0));
    RB_REQUIRE(!wizard.tick(at(1000)) && wizard.holdProgress(at(1000)) == 0.5, "Progress fills proportionally over two seconds");
    wizard.handleEvent({808, south, true, 1}, at(1500));
    RB_REQUIRE(wizard.holdProgress(at(1500)) == 0.75, "Repeated press events do not restart hold");
    wizard.handleEvent({809, south, false, 0}, at(1600));
    RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Other devices cannot reset a hold");
    wizard.handleEvent({808, south, false, 0}, at(1800));
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput && wizard.holdProgress(at(1800)) == 0 &&
        wizard.workingProfile().bindingFor(ActionId::A) == original.bindingFor(ActionId::A),
        "Early release resets progress and never clears existing bindings");
    wizard.handleEvent({808, south, true, 1}, at(3000));
    RB_REQUIRE(!wizard.tick(at(4999)) && wizard.currentStepIndex() == 0, "A hold shorter than two seconds cannot advance");
    RB_REQUIRE(wizard.tick(at(5000)) && wizard.currentStepIndex() == 1 && wizard.awaitingRelease() && wizard.holdProgress(at(5000)) == 1,
        "Exactly two seconds commits, fills bar and advances once");
    RB_REQUIRE(!wizard.workingProfile().bindingFor(ActionId::A), "Conflicts clear only after the completed hold");
    wizard.tick(at(20000));
    wizard.handleEvent({808, south, true, 1}, at(20010));
    RB_REQUIRE(wizard.currentStepIndex() == 1, "Continuing to hold cannot capture the next action");
    wizard.handleEvent({808, south, false, 0}, at(20020));
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput && wizard.holdProgress(at(20020)) == 0,
        "Release unlocks the next step with an empty bar");
    const auto down = PhysicalControl::fromButton(PhysicalButton::DPadDown);
    wizard.handleEvent({808, down, true, 1}, at(21000));
    wizard.handleEvent({808, down, false, 0}, at(23001));
    RB_REQUIRE(wizard.currentStepIndex() == 2 && wizard.state() == WizardState::WaitingForInput,
        "Release after a full hold commits even without a timer tick at the boundary");
    wizard.cancel();
    RB_REQUIRE(wizard.resultProfile().bindingFor(ActionId::A) == original.bindingFor(ActionId::A), "Cancel restores original mappings");
    wizard.begin(nes, target, original, false, true);
    for (int i = 0; i < 8; ++i) wizard.skipCurrent();
    const auto up = PhysicalControl::fromAxis(PhysicalAxis::LeftY, false);
    wizard.handleEvent({808, up, true, 1}, at(30000));
    wizard.handleEvent({808, up, false, 0.5f}, at(31000));
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput && wizard.holdProgress(at(31000)) == 0 &&
        !wizard.workingProfile().bindingFor(ActionId::AnalogUp), "Partial stick return interrupts the hold without saving it");
    wizard.handleEvent({808, up, true, 1}, at(32000));
    wizard.tick(at(34000));
    wizard.handleEvent({808, PhysicalControl::fromAxis(PhysicalAxis::LeftY, true), false, 0.05f}, at(34001));
    RB_REQUIRE(wizard.currentAction()->id == ActionId::AnalogDown && wizard.state() == WizardState::WaitingForInput,
        "Completed stick hold still accepts opposite-sign neutral release");
    wizard.handleEvent({808, PhysicalControl::fromAxis(PhysicalAxis::LeftY, true), true, 1}, at(35000));
    wizard.resetCapture();
    RB_REQUIRE(wizard.holdProgress(at(40000)) == 0 && !wizard.workingProfile().bindingFor(ActionId::AnalogDown),
        "Interrupting the wizard resets an unfinished hold");
    wizard.begin(nes, target, original);
    for (int i = 0; i < 9; ++i) wizard.skipCurrent();
    const auto start = PhysicalControl::fromButton(PhysicalButton::RightStick);
    wizard.handleEvent({808, start, true, 1}, at(50000));
    wizard.tick(at(52000));
    RB_REQUIRE(wizard.state() == WizardState::Review && !wizard.readyToConfirm(), "Final input must be released before confirmation");
    wizard.handleEvent({808, start, false, 0}, at(52001));
    RB_REQUIRE(wizard.state() == WizardState::Review && !wizard.awaitingRelease() && wizard.readyToConfirm(),
        "Final release enables review confirmation");
}

void testNavigationContinuousTwoSecondHold() {
    NavigationWizard wizard;
    DeviceIdentity device;
    device.runtimeId = 901;
    DeviceLiveState live;
    const auto start = NavigationWizard::Clock::now();
    const auto at = [&](int ms) { return start + std::chrono::milliseconds(ms); };
    const auto ok = PhysicalControl::fromButton(PhysicalButton::LeftStick);
    const auto back = PhysicalControl::fromButton(PhysicalButton::RightStick);
    wizard.begin(device, live);
    RB_REQUIRE(wizard.status().find("combination") == std::string::npos,
        "Ordinary navigation inputs only instruct a single-input hold");
    wizard.handleEvent({901, ok, true, 1}, live, at(0));
    RB_REQUIRE(wizard.holdProgress(at(1000)) == 0.5 && wizard.step() == 0, "Navigation bar fills while held");
    wizard.handleEvent({901, ok, false, 0}, live, at(1500));
    wizard.tick(at(10000));
    RB_REQUIRE(wizard.step() == 0 && wizard.holdProgress(at(10000)) == 0, "Short navigation press never captures");
    wizard.handleEvent({902, ok, true, 1}, live, at(11000));
    RB_REQUIRE(wizard.holdProgress(at(12000)) == 0, "Other controller cannot capture navigation");
    wizard.handleEvent({901, ok, true, 1}, live, at(12000));
    wizard.tick(at(13999));
    RB_REQUIRE(wizard.step() == 0, "Navigation waits full two seconds");
    wizard.tick(at(14000));
    RB_REQUIRE(wizard.step() == 1 && wizard.result().ok == PhysicalButton::LeftStick, "Two seconds advances OK to Back");
    wizard.handleEvent({901, back, true, 1}, live, at(15000));
    wizard.tick(at(20000));
    RB_REQUIRE(!wizard.completed(), "Next navigation input cannot capture before previous release");
    wizard.handleEvent({901, ok, false, 0}, live, at(20001));
    wizard.handleEvent({901, back, false, 0}, live, at(20002));
    wizard.handleEvent({901, ok, true, 1}, live, at(21000));
    wizard.tick(at(24000));
    RB_REQUIRE(!wizard.completed(), "Same button cannot be both OK and Back");
    wizard.handleEvent({901, ok, false, 0}, live, at(24001));
    wizard.handleEvent({901, back, true, 1}, live, at(25000));
    wizard.resetCapture();
    wizard.tick(at(30000));
    RB_REQUIRE(!wizard.completed() && wizard.holdProgress(at(30000)) == 0, "Interrupted navigation hold resets");
    wizard.handleEvent({901, back, false, 0}, live, at(31000));
    wizard.handleEvent({901, back, true, 1}, live, at(32000));
    wizard.tick(at(34000));
    RB_REQUIRE(!wizard.completed(), "Final navigation button waits for release before saving");
    wizard.handleEvent({901, back, false, 0}, live, at(34001));
    RB_REQUIRE(!wizard.completed() && wizard.step() == 2 && wizard.result().back == PhysicalButton::RightStick,
        "Navigation advances to menu hotkey after stick-click OK and Back");
    const PhysicalButton directions[] {PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight};
    for (int i=0;i<4;++i) {
        const auto control=PhysicalControl::fromButton(directions[i]);
        wizard.handleEvent({901,control,true,1},live,at(35000+i*3000));
        wizard.tick(at(37000+i*3000));
        wizard.handleEvent({901,control,false,0},live,at(37001+i*3000));
    }
    RB_REQUIRE(wizard.step()==6 && wizard.result().dpad[0]==PhysicalControl::fromButton(PhysicalButton::DPadUp), "D-pad directions record before the menu hotkey");
    RB_REQUIRE(wizard.status().find("combination") != std::string::npos,
        "Gamepad menu-hotkey instructions offer combinations only on the hotkey step");
    auto remote = device;
    remote.controllerTypeKey = "android_tv_remote";
    NavigationWizard remoteWizard;
    remoteWizard.begin(remote, live);
    const PhysicalButton remoteButtons[] {PhysicalButton::South, PhysicalButton::East,
        PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight};
    for (int i = 0; i < 6; ++i) {
        const auto control = PhysicalControl::fromButton(remoteButtons[i]);
        remoteWizard.handleEvent({901, control, true, 1}, live, at(i * 3000));
        remoteWizard.tick(at(i * 3000 + 2000));
        remoteWizard.handleEvent({901, control, false, 0}, live, at(i * 3000 + 2001));
    }
    RB_REQUIRE(remoteWizard.step() == 6 && remoteWizard.status().find("combination") == std::string::npos &&
        remoteWizard.status().find("Back is allowed") != std::string::npos,
        "IR hotkey instructions require one button and explain that Back can be reused");
    const auto select = PhysicalControl::fromButton(PhysicalButton::Back);
    const auto menuStart = PhysicalControl::fromButton(PhysicalButton::Start);
    wizard.handleEvent({901, select, true, 1}, live, at(50000));
    wizard.handleEvent({901, menuStart, true, 1}, live, at(51000));
    wizard.tick(at(52999));
    RB_REQUIRE(!wizard.completed() && wizard.result().menuShortcut.empty(), "Both shortcut buttons must stay held for full two seconds");
    wizard.tick(at(53000));
    wizard.handleEvent({901, select, false, 0}, live, at(53001));
    RB_REQUIRE(!wizard.completed(), "Wait until all shortcut buttons release");
    wizard.handleEvent({901, menuStart, false, 0}, live, at(53002));
    RB_REQUIRE(wizard.completed() && wizard.result().menuShortcut == std::vector<PhysicalButton>({PhysicalButton::Back, PhysicalButton::Start}),
        "Combination is recognized automatically without choosing a capture type");
}

void testAxisDpadNavigationCapture() {
    NavigationWizard wizard;
    DeviceIdentity device; device.runtimeId=902;
    DeviceLiveState live;
    const auto now=NavigationWizard::Clock::now();
    wizard.begin(device,live);
    auto button=[&](PhysicalButton value,int seconds) {
        const auto control=PhysicalControl::fromButton(value);
        wizard.handleEvent({902,control,true,1},live,now+std::chrono::seconds(seconds));
        wizard.tick(now+std::chrono::seconds(seconds+2));
        wizard.handleEvent({902,control,false,0},live,now+std::chrono::seconds(seconds+3));
    };
    button(PhysicalButton::South,0); button(PhysicalButton::East,4);
    const PhysicalControl directions[] {PhysicalControl::fromAxis(PhysicalAxis::LeftY,false), PhysicalControl::fromAxis(PhysicalAxis::LeftY,true),
        PhysicalControl::fromAxis(PhysicalAxis::LeftX,false), PhysicalControl::fromAxis(PhysicalAxis::LeftX,true)};
    for(int i=0;i<4;++i) {
        const auto at=now+std::chrono::seconds(8+i*4);
        wizard.handleEvent({902,directions[i],true,1},live,at);
        wizard.handleEvent({902,PhysicalControl::fromAxis(PhysicalAxis::RightX,true),false,0},live,at+std::chrono::seconds(1));
        wizard.tick(at+std::chrono::seconds(2));
        RB_REQUIRE(wizard.result().dpad[i]==directions[i],"Axis D-pad direction survives unrelated axis neutral events");
        wizard.handleEvent({902,directions[i],false,0},live,at+std::chrono::seconds(3));
    }
    button(PhysicalButton::Guide,25);
    RB_REQUIRE(wizard.completed(),"Buttons and axis D-pad capture complete one navigation profile automatically");
}

void testNavigationHotkeyRoutesAcrossSessions() {
    DeviceRegistry devices;
    const auto first = makeDualShock4(961, "global_hotkey");
    const auto second = makeDualShock4(962, "another_hotkey");
    devices.registerDevice(first);
    devices.registerDevice(second);
    PortAssigner assigner;
    assigner.configure(2, false, devices.connectedDevices());
    assigner.assignToPort(961, 0);
    assigner.assignToPort(962, 1);
    NesAdapter nes;
    ProfileStoreMemory profiles;
    auto legacy = MappingProfile::createDefaultForConsole(ConsoleId::Nes, first.controllerTypeKey);
    legacy.menuShortcut = {PhysicalButton::Guide};
    profiles.upsert(legacy);
    InputRouter router;
    router.setNavigationProfiles({{first.controllerTypeKey, first.individualDeviceKey, PhysicalButton::South,
        PhysicalButton::East, {PhysicalButton::Back, PhysicalButton::Start}}});
    for (const auto& game : {"first_game", "second_game"}) {
        router.configureSession(nes, game);
        devices.clearAllStates();
        devices.setButtonState(961, PhysicalButton::Guide, true);
        router.updateFrame(devices, assigner, profiles);
        RB_REQUIRE(!router.consumePauseRequest(), "Navigation hotkey overrides legacy per-console shortcut");
        devices.clearAllStates();
        devices.setButtonState(961, PhysicalButton::Back, true);
        devices.setButtonState(962, PhysicalButton::Start, true);
        router.updateFrame(devices, assigner, profiles);
        RB_REQUIRE(!router.consumePauseRequest(), "Hotkey combination must come from one controller");
        devices.setButtonState(961, PhysicalButton::Start, true);
        router.updateFrame(devices, assigner, profiles);
        RB_REQUIRE(router.consumePauseRequest() && router.portBitmask(0) == 0, "Global hotkey pauses without leaking chord into gameplay");
        router.suppressPauseUntilReleased();
        router.updateFrame(devices, assigner, profiles);
        RB_REQUIRE(!router.consumePauseRequest(), "Resume does not retrigger held navigation hotkey");
    }
}

void testReservedMenuButtonsAndCombinations() {
    NesAdapter nes;
    auto target = makeDualShock4(991, "reserved_controls");
    const auto original = MappingProfile::createDefaultForConsole(ConsoleId::Nes, target.controllerTypeKey);
    const std::vector<PhysicalButton> reserved {PhysicalButton::South, PhysicalButton::East, PhysicalButton::Touchpad};
    MappingWizard wizard;
    wizard.begin(nes, target, original, true, false, reserved, {{PhysicalButton::Back, PhysicalButton::Start}});
    for (const auto& [action, control] : wizard.workingProfile().bindings)
        RB_REQUIRE(control.kind != PhysicalControlKind::Button || std::find(reserved.begin(), reserved.end(), control.button) == reserved.end(),
            "Explicitly reserved single-button bindings are removed from the proposed layout");
    const auto start = MappingWizard::Clock::now();
    const auto at = [&](int ms) { return start + std::chrono::milliseconds(ms); };
    for (auto button : reserved) {
        wizard.handleEvent({991, PhysicalControl::fromButton(button), true, 1}, at(0));
        wizard.tick(at(1000));
        wizard.handleEvent({991, PhysicalControl::fromButton(button), false, 0}, at(1001));
        RB_REQUIRE(wizard.currentStepIndex() == 0 && wizard.state() == WizardState::WaitingForInput,
            "Short press of reserved button cannot capture a gameplay action");
    }
    const auto select = PhysicalControl::fromButton(PhysicalButton::Back);
    const auto menuStart = PhysicalControl::fromButton(PhysicalButton::Start);
    wizard.handleEvent({991, select, true, 1}, at(3000));
    wizard.handleEvent({991, menuStart, true, 1}, at(3500));
    wizard.tick(at(4500));
    wizard.handleEvent({991, menuStart, false, 0}, at(4501));
    RB_REQUIRE(wizard.currentStepIndex() == 0 && wizard.lastStatusMessage().find("combination reserved") != std::string::npos,
        "Short menu combination cancels the tentative mapping without canceling the wizard");
    wizard.tick(at(9000));
    RB_REQUIRE(wizard.currentStepIndex() == 0, "Partial chord release cannot assign the still-held member");
    wizard.handleEvent({991, select, false, 0}, at(9001));
    wizard.handleEvent({991, select, true, 1}, at(10000));
    wizard.tick(at(12000));
    wizard.handleEvent({991, select, false, 0}, at(12001));
    RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::DPadUp) == select, "A combination member can be mapped individually");
    wizard.handleEvent({991, menuStart, true, 1}, at(13000));
    wizard.tick(at(15000));
    wizard.handleEvent({991, menuStart, false, 0}, at(15001));
    RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::DPadDown) == menuStart, "Other combination member also remains individually available");
    wizard.handleEvent({991, select, true, 1}, at(16000));
    wizard.handleEvent({991, menuStart, true, 1}, at(16100));
    RB_REQUIRE(wizard.tick(at(18100)) && wizard.state() == WizardState::Canceled &&
        wizard.resultProfile().bindingFor(ActionId::A) == original.bindingFor(ActionId::A) &&
        wizard.resultProfile().bindingFor(ActionId::DPadUp) == original.bindingFor(ActionId::DPadUp),
        "Holding the menu combination for 2 seconds cancels configuration and restores original layout");
}

void testNavigationNeutralReleaseForRawReceiverAliases() {
    NavigationWizard wizard;
    DeviceIdentity device;
    device.runtimeId = 833;
    DeviceLiveState live;
    live.connected = true;
    const auto raw = PhysicalControl::fromRawButton(1);
    live.buttons[static_cast<std::size_t>(raw.button)] = true;
    live.buttons[static_cast<std::size_t>(PhysicalButton::South)] = true; // Compatibility alias, no independent capture event.
    wizard.begin(device, live);
    live.buttons.fill(false);
    const auto now = NavigationWizard::Clock::now();
    wizard.handleEvent({833, raw, false, 0}, live, now);
    live.buttons[static_cast<std::size_t>(raw.button)] = true;
    live.buttons[static_cast<std::size_t>(PhysicalButton::South)] = true;
    wizard.handleEvent({833, raw, true, 1}, live, now);
    wizard.tick(now + std::chrono::seconds(2));
    RB_REQUIRE(wizard.step() == 1, "Named receiver aliases cannot leave navigation waiting for a release event that never arrives");
    live.buttons.fill(false);
    wizard.handleEvent({833, raw, false, 0}, live, now + std::chrono::seconds(3));
    const auto back = PhysicalControl::fromRawButton(2);
    live.buttons[static_cast<std::size_t>(back.button)] = true;
    wizard.handleEvent({833, back, true, 1}, live, now + std::chrono::seconds(4));
    wizard.tick(now + std::chrono::seconds(6));
    RB_REQUIRE(wizard.step() == 2, "Completed raw captures release compatibility aliases correctly");
}

void testTwoKeyboardControllersAndMixedGamepads() {
    NesAdapter nes;
    DeviceRegistry devices;
    const auto left = devices.registerDevice(keyboardController(0));
    const auto right = devices.registerDevice(keyboardController(1));
    PortAssigner assigner;
    assigner.configure(2, false, devices.connectedDevices());
    assigner.prepopulatePreferences({});
    RB_REQUIRE(!assigner.canStartGame() && !assigner.deviceForPort(0), "Keyboards never auto-assign Player 1");
    RB_REQUIRE(assigner.moveLeft(left.runtimeId) == AssignmentResult::Success, "Left keyboard manually joins Player 1");
    RB_REQUIRE(assigner.moveRight(right.runtimeId) == AssignmentResult::Success, "Other half can join Player 2");
    ProfileStoreMemory profiles;
    InputRouter router;
    router.configureSession(nes, "keyboard_test");
    auto key = [&](unsigned scancode, bool pressed) {
        // Both logical controllers see the same physical keyboard; mappings isolate players.
        for (const auto id : kKeyboardControllers) devices.setButtonState(id, PhysicalControl::fromScancode(scancode).button, pressed);
    };
    key(26, true); // W: left Up.
    key(19, true); // P: right A.
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == (1u << RETRO_DEVICE_ID_JOYPAD_UP) &&
        router.portBitmask(1) == (1u << RETRO_DEVICE_ID_JOYPAD_A), "Simultaneous keyboard input stays isolated between players");
    RB_REQUIRE(assigner.assignToPort(right.runtimeId, 0, true) == AssignmentResult::Success, "Swap keyboard halves between player ports");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == (1u << RETRO_DEVICE_ID_JOYPAD_A) &&
        router.portBitmask(1) == (1u << RETRO_DEVICE_ID_JOYPAD_UP), "Mappings follow keyboard side rather than player number");
    const auto preferences = assigner.exportPreferences();
    assigner.configure(2, false, devices.connectedDevices());
    assigner.prepopulatePreferences(preferences);
    RB_REQUIRE(!assigner.deviceForPort(0) && !assigner.deviceForPort(1), "Saved keyboard preferences never assign either player");
    assigner.moveLeft(right.runtimeId);
    assigner.moveRight(left.runtimeId);
    key(26, false); key(19, false);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == 0 && router.portBitmask(1) == 0, "Key release clears both keyboard snapshots");
    key(41, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.consumePauseRequest(), "Escape opens the menu for keyboard gameplay");
    const auto gamepad = devices.registerDevice(makeDualShock4(222, "with_keyboard"));
    assigner.configure(2, false, devices.connectedDevices());
    assigner.prepopulatePreferences({});
    RB_REQUIRE(assigner.deviceForPort(0) == gamepad.runtimeId, "Gamepad remains preferred when also connected");
    RB_REQUIRE(assigner.assignToPort(left.runtimeId, 1) == AssignmentResult::Success, "Keyboard and gamepad can play together");
    key(41, false); key(26, true);
    devices.setButtonState(gamepad.runtimeId, PhysicalButton::South, true);
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.portBitmask(0) == (1u << RETRO_DEVICE_ID_JOYPAD_A) &&
        router.portBitmask(1) == (1u << RETRO_DEVICE_ID_JOYPAD_UP), "Mixed keyboard/gamepad input stays isolated");
    StandardConsoleAdapter n64(ConsoleId::N64);
    router.configureSession(n64, "keyboard_n64");
    router.updateFrame(devices, assigner, profiles);
    RB_REQUIRE(router.queryLibretroInput(1, RETRO_DEVICE_ANALOG, 0, 1) == -32767, "Keyboard directions can drive a native analog stick");

    MappingWizard wizard;
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::N64, left.controllerTypeKey);
    wizard.begin(n64, left, profile, true);
    RB_REQUIRE(wizard.retestAction(ActionId::AnalogUp), "Configure native analog movement with keyboard keys");
    const auto w = PhysicalControl::fromScancode(26);
    wizard.handleEvent({left.runtimeId, w, true, 1});
    finishMappingHold(wizard);
    wizard.handleEvent({left.runtimeId, w, false, 0});
    RB_REQUIRE(wizard.workingProfile().bindingFor(ActionId::AnalogUp) == w &&
        wizard.workingProfile().bindingFor(ActionId::DPadUp) == w, "Keyboard may share corresponding D-pad and analog directions");
    RB_REQUIRE(PhysicalControl::fromKey(w.toKey()) == w && w.displayLabel() == "W", "Physical keys have stable storage identities and readable labels");
    RB_REQUIRE(!PhysicalControl::fromKey("key_scan_512") && !PhysicalControl::fromKey("key_scan_-1") &&
        !PhysicalControl::fromKey("key_scan_0"), "Invalid saved scancodes are rejected");
}

void testDirectionalAssignmentAndSingleGamepadPolicy() {
    const auto left = keyboardController(0), right = keyboardController(1);
    const auto pad = makeDualShock4(501, "sole_pad");
    const auto second = makeDualShock4(502, "second_pad");
    PortAssigner assigner;
    assigner.configure(4, false, {left, right, pad});
    assigner.prepopulatePreferences({{3, left.individualDeviceKey, left.controllerTypeKey},
                                    {2, pad.individualDeviceKey, pad.controllerTypeKey}});
    RB_REQUIRE(assigner.deviceForPort(0) == pad.runtimeId && !assigner.portForDevice(left.runtimeId) &&
               !assigner.portForDevice(right.runtimeId), "Only a sole gamepad auto-assigns, always to P1");
    assigner.configure(4, false, {pad, second, left, right});
    assigner.prepopulatePreferences({});
    RB_REQUIRE(!assigner.canStartGame(), "Two pads do not auto-select a player");
    assigner.moveUp(left.runtimeId);
    RB_REQUIRE(assigner.deviceForPort(2) == left.runtimeId, "Keyboard can manually choose P3 with Up");
    RB_REQUIRE(assigner.moveUp(right.runtimeId) == AssignmentResult::SlotOccupied, "Occupied P3 is protected");
    assigner.moveDown(left.runtimeId);
    RB_REQUIRE(!assigner.portForDevice(left.runtimeId), "Down from P3 returns to the centre");
    assigner.moveDown(left.runtimeId);
    RB_REQUIRE(assigner.deviceForPort(3) == left.runtimeId, "Down from the centre chooses P4");
    assigner.onDeviceDisconnected(left.runtimeId);
    assigner.onDeviceConnected(left);
    RB_REQUIRE(!assigner.portForDevice(left.runtimeId), "Keyboard reconnect never auto-assigns");
    assigner.moveDown(left.runtimeId);
    RB_REQUIRE(assigner.deviceForPort(3) == left.runtimeId && !assigner.hasAnyReconnectPending(),
               "Keyboard explicitly reclaims its disconnected slot");
    assigner.configure(2, false, {left, right});
    assigner.prepopulatePreferences({});
    RB_REQUIRE(assigner.moveUp(left.runtimeId) == AssignmentResult::InvalidPort &&
               assigner.moveDown(left.runtimeId) == AssignmentResult::InvalidPort,
               "Two-player games do not offer P3 or P4");
    assigner.configure(1, false, {left});
    assigner.prepopulatePreferences({});
    RB_REQUIRE(!assigner.canStartGame(), "Single-player games still require manual keyboard assignment");
    assigner.moveLeft(left.runtimeId);
    RB_REQUIRE(assigner.canStartGame(), "Left manually joins a single-player game");
    assigner.moveRight(left.runtimeId);
    RB_REQUIRE(!assigner.canStartGame(), "Right returns the single-player keyboard to the centre");
}

void testDedicatedGameplayModifiers() {
    StandardConsoleAdapter n64(ConsoleId::N64);
    DeviceRegistry devices;
    const auto pad = devices.registerDevice(makeDualShock4(8081, "shift_pad"));
    PortAssigner ports;
    ports.configure(4, false, devices.connectedDevices());
    ports.prepopulatePreferences({});
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::N64, pad.controllerTypeKey);
    profile.modifierButtons = {PhysicalButton::LeftShoulder, PhysicalButton::RightShoulder};
    profile.setBinding(ActionId::CameraLeft, PhysicalControl::fromButton(PhysicalButton::South), 1);
    profile.setBinding(ActionId::CameraRight, PhysicalControl::fromButton(PhysicalButton::South), 2);
    ProfileStoreMemory profiles;
    profiles.upsert(profile);
    InputRouter router;
    router.configureSession(n64, "shift_test");
    const auto bit = [&](ActionId action) { return static_cast<std::uint16_t>(1u << n64.retroPadIdForAction(action)); };
    auto expect = [&](std::uint16_t expected, const char* message) {
        router.updateFrame(devices, ports, profiles);
        RB_REQUIRE(router.portBitmask(0) == expected, message);
    };
    devices.setButtonState(pad.runtimeId, PhysicalButton::South, true);
    expect(bit(ActionId::A), "A alone retains its unshifted action");
    devices.setButtonState(pad.runtimeId, PhysicalButton::LeftShoulder, true);
    expect(bit(ActionId::CameraLeft), "Shift 1 + A sends C-Left without normal A or L");
    devices.setButtonState(pad.runtimeId, PhysicalButton::RightShoulder, true);
    expect(0, "Both modifiers never accidentally activate either single-modifier combination");
    profile.setBinding(ActionId::CameraUp, PhysicalControl::fromButton(PhysicalButton::South), 3);
    profiles.upsert(profile);
    expect(bit(ActionId::CameraUp), "Both modifiers activate only their explicitly mapped combination");
    devices.setButtonState(pad.runtimeId, PhysicalButton::LeftShoulder, false);
    expect(bit(ActionId::CameraRight), "Releasing one modifier selects the exact remaining combination");
    devices.setButtonState(pad.runtimeId, PhysicalButton::South, false);
    expect(0, "A dedicated modifier alone never sends its normal shoulder action");
    devices.setAxisState(pad.runtimeId, PhysicalAxis::LeftX, 1);
    router.updateFrame(devices, ports, profiles);
    RB_REQUIRE(router.queryLibretroInput(0, RETRO_DEVICE_ANALOG, 0, 0) == 32767,
        "Unrelated movement remains available while a modifier is held");
    devices.setButtonState(pad.runtimeId, PhysicalButton::Guide, true);
    router.updateFrame(devices, ports, profiles);
    RB_REQUIRE(router.consumePauseRequest() && router.portBitmask(0) == 0,
        "The in-game menu shortcut retains priority over shifted gameplay");

    DeviceRegistry rawDevices;
    auto raw = makeDualShock4(8082, "raw");
    raw.controllerTypeKey = "generic_gamepad";
    raw.individualDeviceKey = "rawjoy:0000:0000:clone";
    rawDevices.registerDevice(raw);
    ports.configure(1, false, rawDevices.connectedDevices());
    ports.prepopulatePreferences({});
    profile = MappingProfile::createDefaultForConsole(ConsoleId::N64, raw.controllerTypeKey);
    const auto rawL = PhysicalControl::fromRawButton(4), rawA = PhysicalControl::fromRawButton(1);
    profile.modifierButtons[0] = rawL.button;
    profile.setBinding(ActionId::CameraLeft, rawA, 1);
    profiles.replaceAll({profile});
    for (const auto button : {rawL.button, PhysicalButton::LeftShoulder, rawA.button, PhysicalButton::South})
        rawDevices.setButtonState(raw.runtimeId, button, true);
    router.configureSession(n64, "clone_shift");
    router.updateFrame(rawDevices, ports, profiles);
    RB_REQUIRE(router.portBitmask(0) == bit(ActionId::CameraLeft),
        "Raw clone compatibility aliases cannot leak normal L or A through a shifted combination");
}

void testShiftedMappingCapture() {
    StandardConsoleAdapter n64(ConsoleId::N64);
    const auto pad = makeDualShock4(8083, "capture_shift");
    auto profile = MappingProfile::createDefaultForConsole(ConsoleId::N64, pad.controllerTypeKey);
    profile.modifierButtons = {PhysicalButton::LeftShoulder, PhysicalButton::RightShoulder};
    MappingWizard wizard;
    wizard.begin(n64, pad, profile, true, false, {PhysicalButton::Guide}, {}, MappingSection::Buttons);
    RB_REQUIRE(wizard.retestAction(ActionId::CameraLeft), "Retest C-Left for a shifted mapping");
    const auto start = MappingWizard::Clock::now();
    const auto left = PhysicalControl::fromButton(PhysicalButton::LeftShoulder);
    const auto right = PhysicalControl::fromButton(PhysicalButton::RightShoulder);
    const auto a = PhysicalControl::fromButton(PhysicalButton::South);
    wizard.handleEvent({pad.runtimeId, left, true, 1}, start);
    wizard.tick(start + std::chrono::seconds(3));
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Holding only Shift never binds that modifier as an action");
    wizard.handleEvent({pad.runtimeId, a, true, 1}, start + std::chrono::seconds(4));
    wizard.handleEvent({pad.runtimeId, right, true, 1}, start + std::chrono::seconds(5));
    wizard.tick(start + std::chrono::milliseconds(6999));
    RB_REQUIRE(wizard.state() == WizardState::HoldingInput, "Adding a second modifier restarts the full combination hold");
    wizard.tick(start + std::chrono::seconds(7));
    RB_REQUIRE(wizard.workingProfile().modifiersFor(ActionId::CameraLeft) == 3 &&
        wizard.workingProfile().bindingFor(ActionId::A) == a,
        "Both modifiers are stored without clearing the same unshifted A binding");
    wizard.handleEvent({pad.runtimeId, a, false, 0}, start + std::chrono::seconds(8));
    wizard.handleEvent({pad.runtimeId, left, false, 0}, start + std::chrono::seconds(9));
    RB_REQUIRE(wizard.awaitingRelease(), "Every modifier must be released before saving");
    wizard.handleEvent({pad.runtimeId, right, false, 0}, start + std::chrono::seconds(10));
    RB_REQUIRE(!wizard.awaitingRelease() && wizard.state() == WizardState::WaitingForInput,
        "Final modifier release enables the next mapping step");
    wizard.begin(n64, pad, profile, true, false, {PhysicalButton::Guide},
        {{PhysicalButton::LeftShoulder, PhysicalButton::South}}, MappingSection::Buttons);
    wizard.retestAction(ActionId::CameraLeft);
    wizard.handleEvent({pad.runtimeId, left, true, 1}, start);
    wizard.handleEvent({pad.runtimeId, a, true, 1}, start);
    wizard.tick(start + std::chrono::seconds(3));
    RB_REQUIRE(wizard.workingProfile().modifiersFor(ActionId::CameraLeft) == 0,
        "A reserved menu combination cannot be captured as a shifted game action");
}

void testHoldMenuCombinationCancelsWizard() {
    NesAdapter nes;
    const auto pad = makeDualShock4(901, "menu-cancel");
    const auto original = MappingProfile::createDefaultForConsole(ConsoleId::Nes, "dualshock4");
    const MappingWizard::TimePoint epoch {};
    const auto at = [&](int ms) { return epoch + std::chrono::milliseconds(ms); };

    // Multi-button menu combination: early release does not cancel, 2s hold cancels and preserves original profile.
    MappingWizard wizard;
    wizard.begin(nes, pad, original, true, false, {}, {{PhysicalButton::Back, PhysicalButton::Start}}, MappingSection::Buttons);
    const auto selectBtn = PhysicalControl::fromButton(PhysicalButton::Back);
    const auto startBtn = PhysicalControl::fromButton(PhysicalButton::Start);
    wizard.handleEvent({pad.runtimeId, selectBtn, true, 1}, at(0));
    wizard.handleEvent({pad.runtimeId, startBtn, true, 1}, at(100));
    RB_REQUIRE(wizard.holdProgress(at(1100)) == 0.5, "Menu combo cancel hold fills progress bar");
    wizard.handleEvent({pad.runtimeId, startBtn, false, 0}, at(1500));
    RB_REQUIRE(!wizard.tick(at(3000)) && wizard.state() == WizardState::WaitingForInput,
        "Releasing menu combo early does not cancel configuration");
    wizard.handleEvent({pad.runtimeId, selectBtn, false, 0}, at(3100));
    wizard.handleEvent({pad.runtimeId, selectBtn, true, 1}, at(4000));
    wizard.handleEvent({pad.runtimeId, startBtn, true, 1}, at(4100));
    RB_REQUIRE(!wizard.tick(at(6099)) && wizard.state() != WizardState::Canceled,
        "Menu combo must be held for the full two seconds");
    RB_REQUIRE(wizard.tick(at(6100)) && wizard.state() == WizardState::Canceled &&
        wizard.resultProfile().bindings == original.bindings,
        "Holding menu combo for two seconds cancels configuration and preserves original bindings");

    // Single-button menu shortcut also cancels on 2s hold.
    wizard.begin(nes, pad, original, true, false, {PhysicalButton::Guide}, {}, MappingSection::Buttons);
    const auto guideBtn = PhysicalControl::fromButton(PhysicalButton::Guide);
    wizard.handleEvent({pad.runtimeId, guideBtn, true, 1}, at(10000));
    wizard.handleEvent({pad.runtimeId, guideBtn, false, 0}, at(11000));
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Short Guide press does not cancel");
    wizard.handleEvent({pad.runtimeId, guideBtn, true, 1}, at(12000));
    RB_REQUIRE(wizard.tick(at(14000)) && wizard.state() == WizardState::Canceled,
        "Holding single-button menu shortcut for two seconds cancels configuration");
}

void runAll() {
    testHoldMenuCombinationCancelsWizard();
    testDedicatedGameplayModifiers();
    testShiftedMappingCapture();
    testDirectionalAssignmentAndSingleGamepadPolicy();
    testTwoKeyboardControllersAndMixedGamepads();
    testNavigationNeutralReleaseForRawReceiverAliases();
    testReservedMenuButtonsAndCombinations();
    testNavigationHotkeyRoutesAcrossSessions();
    testNavigationContinuousTwoSecondHold();
    testAxisDpadNavigationCapture();
    testContinuousTwoSecondHold();
    testMenuShortcutCaptureAndRouting();
    testSelectStartCaptureStickClicks();
    testOptionalAnalogDpadMappingAndRouting();
    testTwoIdenticalDualShock4IndependentProfilesAndAnyP1();
    testFourPlayerOccupiedSwapDisconnectAndReconnect();
    testWizardCaptureReleaseDriftConflictAndCancel();
    testFrontendTurboCadenceAndPauseChord();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("InputRoutingTests", &runAll);
}
