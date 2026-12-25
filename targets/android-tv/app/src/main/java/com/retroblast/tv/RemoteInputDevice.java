package com.retroblast.tv;

import android.view.InputDevice;
import java.util.Locale;

final class RemoteInputDevice {
    private RemoteInputDevice() {}

    static boolean isKeyRemote(int sources, int keyboardType, String name) {
        if ((sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return false;
        if (name.toLowerCase(Locale.ROOT).contains("virtual")) return true;
        return (sources & InputDevice.SOURCE_GAMEPAD) != InputDevice.SOURCE_GAMEPAD &&
                keyboardType != InputDevice.KEYBOARD_TYPE_ALPHABETIC;
    }
}
