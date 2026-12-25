package com.retroblast.tv;

import android.view.InputDevice;
import org.junit.Test;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

public final class RemoteInputDeviceTest {
    @Test
    public void dpadOnlyIrDeviceUsesRemoteCaptureInsteadOfGamepadSetup() {
        assertTrue(RemoteInputDevice.isKeyRemote(
                InputDevice.SOURCE_KEYBOARD | InputDevice.SOURCE_DPAD,
                InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC, "ir_keypad0_0"));
        assertTrue(RemoteInputDevice.isKeyRemote(InputDevice.SOURCE_KEYBOARD,
                InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC, "cec_input"));
    }

    @Test
    public void genuineGamepadsAndKeyboardsKeepTheirOwnCapture() {
        assertFalse(RemoteInputDevice.isKeyRemote(
                InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_DPAD,
                InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC, "Wireless Controller"));
        assertFalse(RemoteInputDevice.isKeyRemote(InputDevice.SOURCE_KEYBOARD,
                InputDevice.KEYBOARD_TYPE_ALPHABETIC, "USB keyboard"));
        assertFalse(RemoteInputDevice.isKeyRemote(InputDevice.SOURCE_JOYSTICK,
                InputDevice.KEYBOARD_TYPE_NONE, "Virtual gamepad"));
    }

    @Test
    public void virtualKeyRemotesStillNavigateWithoutBecomingGameplayControllers() {
        assertTrue(RemoteInputDevice.isKeyRemote(
                InputDevice.SOURCE_KEYBOARD | InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_DPAD,
                InputDevice.KEYBOARD_TYPE_NON_ALPHABETIC, "virtual-remote"));
        assertTrue(RemoteInputDevice.isKeyRemote(InputDevice.SOURCE_KEYBOARD,
                InputDevice.KEYBOARD_TYPE_ALPHABETIC, "Virtual"));
    }
}
