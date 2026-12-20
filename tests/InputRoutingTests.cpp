#include "TestHarness.hpp"

#include "retroblast/adapters/NesAdapter.hpp"
#include "retroblast/input/DeviceRegistry.hpp"
#include "retroblast/input/InputRouter.hpp"
#include "retroblast/input/MappingProfile.hpp"
#include "retroblast/input/MappingWizard.hpp"
#include "retroblast/input/PortAssigner.hpp"
#include "retroblast/input/TurboScheduler.hpp"

#include <libretro.h>

namespace {

using namespace retroblast::adapters;
using namespace retroblast::input;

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

    // Self-assignment right claims P2, P3, P4.
    RB_REQUIRE(assigner.moveRight(p2.runtimeId) == AssignmentResult::Success, "p2 -> P2");
    RB_REQUIRE(assigner.assignToPort(p3.runtimeId, 2) == AssignmentResult::Success, "p3 -> P3");
    RB_REQUIRE(assigner.assignToPort(p4.runtimeId, 3) == AssignmentResult::Success, "p4 -> P4");

    // Explicit swap succeeds.
    RB_REQUIRE(assigner.assignToPort(p2.runtimeId, 0, true) == AssignmentResult::Success, "Explicit swap P2 <-> P1");
    RB_REQUIRE(assigner.deviceForPort(0) == p2.runtimeId && assigner.deviceForPort(1) == p1.runtimeId, "Swap updated both slots");

    // Export preferences and repopulate when devices connect in reversed order.
    const auto prefs = assigner.exportPreferences();
    PortAssigner nextLaunch;
    nextLaunch.configure(4, false, { p4, p3, p1, p2 });
    nextLaunch.prepopulatePreferences(prefs);
    RB_REQUIRE(nextLaunch.deviceForPort(0) == p2.runtimeId, "Fast launch remembers device identity, not connection index");
    RB_REQUIRE(nextLaunch.deviceForPort(1) == p1.runtimeId, "Fast launch restores P2 identity");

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
    RB_REQUIRE(wizard.state() == WizardState::WaitingForRelease, "Must wait for release before advancing");
    RB_REQUIRE(wizard.currentStepIndex() == 0, "Step must not advance before release");

    // Release advances to step 1.
    RB_REQUIRE(wizard.handleEvent({ target.runtimeId, upBtn, false, 0.0f }), "Release accepted");
    RB_REQUIRE(wizard.state() == WizardState::WaitingForInput, "Back to waiting for next action");
    RB_REQUIRE(wizard.currentStepIndex() == 1, "Advanced to step 1 after release");

    // Back returns to step 0.
    RB_REQUIRE(wizard.goBack() && wizard.currentStepIndex() == 0, "Back returns to previous step");

    // Conflict clearing: binding South to DPadUp clears existing ActionId::A binding.
    const auto southBtn = PhysicalControl::fromButton(PhysicalButton::South);
    wizard.handleEvent({ target.runtimeId, southBtn, true, 1.0f });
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
    const std::array<PhysicalButton, 8> stepButtons {
        PhysicalButton::DPadUp, PhysicalButton::DPadDown, PhysicalButton::DPadLeft, PhysicalButton::DPadRight,
        PhysicalButton::West, PhysicalButton::South, PhysicalButton::Back, PhysicalButton::Start
    };
    for (PhysicalButton btn : stepButtons) {
        const auto ctrl = PhysicalControl::fromButton(btn);
        wizard.handleEvent({ target.runtimeId, ctrl, true, 1.0f });
        wizard.handleEvent({ target.runtimeId, ctrl, false, 0.0f });
    }
    // Steps 8 and 9 are optional Turbo B and Turbo A.
    RB_REQUIRE(wizard.skipCurrent(), "Optional Turbo B can be skipped");
    RB_REQUIRE(wizard.skipCurrent(), "Optional Turbo A can be skipped");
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

void runAll() {
    testTwoIdenticalDualShock4IndependentProfilesAndAnyP1();
    testFourPlayerOccupiedSwapDisconnectAndReconnect();
    testWizardCaptureReleaseDriftConflictAndCancel();
    testFrontendTurboCadenceAndPauseChord();
}

} // namespace

int main() {
    return retroblast::test::runTestSuite("InputRoutingTests", &runAll);
}
