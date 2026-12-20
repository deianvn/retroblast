package com.retroblast.tv;

import android.os.Bundle;
import android.view.KeyEvent;
import org.kit2d.Kit2DActivity;

/**
 * TV-only Android launcher activity backed by kit2d / SDL3.
 * Keeps Android TV remote D-Pad, Select, Back, and Menu keys routed into SDL3
 * alongside connected Bluetooth/USB gamepads.
 */
public final class RetroBlastTvActivity extends Kit2DActivity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL3",
            "main"
        };
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // Let SDL3 handle D-Pad, DPAD_CENTER, Back, Menu, and Gamepad keys directly.
        return super.dispatchKeyEvent(event);
    }
}
