package com.retroblast.tv;

import android.Manifest;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.widget.Toast;
import java.util.ArrayDeque;
import java.util.HashSet;
import java.util.Set;
import org.kit2d.Kit2DActivity;

public final class RetroBlastTvActivity extends Kit2DActivity {
    private static final String TAG = "RetroBlast";
    private static final int REQUEST_ROM_STORAGE = 1001;
    private volatile UsbControllerCapture usbControllers;
    private boolean activityResumed;
    private boolean storagePromptOpen;
    private volatile boolean customRemoteInput;
    private final ArrayDeque<Long> remoteKeys = new ArrayDeque<>();
    private final Set<Integer> heldRemoteKeys = new HashSet<>();
    private final Set<Integer> forwardedRemoteKeys = new HashSet<>();

    public static native int reconnectUsbKernelDriver(int descriptor, int interfaceId);

    public String[] consumeUsbControllerEvents() {
        return usbControllers == null ? new String[0] : usbControllers.consumeEvents();
    }

    public String[] usbControllerDevices() {
        return usbControllers == null ? new String[0] : usbControllers.devices();
    }

    public void toggleUsbController(String path) {
        if (usbControllers != null) usbControllers.toggle(path);
    }

    public synchronized void setCustomRemoteInput(boolean enabled) {
        if (customRemoteInput && !enabled) releaseRemoteKeys();
        customRemoteInput = enabled;
    }

    public synchronized long[] consumeRemoteKeys() {
        long[] events = new long[remoteKeys.size()];
        for (int i = 0; i < events.length; ++i) events[i] = remoteKeys.removeFirst();
        return events;
    }

    private synchronized void releaseRemoteKeys() {
        remoteKeys.clear();
        for (int key : heldRemoteKeys) remoteKeys.addLast((long) key << 1);
        heldRemoteKeys.clear();
    }

    private static boolean isRemoteKey(KeyEvent event) {
        InputDevice device = event.getDevice();
        if (device == null || !RemoteInputDevice.isKeyRemote(
                device.getSources(), device.getKeyboardType(), device.getName())) return false;
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_DPAD_UP: case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_DPAD_LEFT: case KeyEvent.KEYCODE_DPAD_RIGHT:
            case KeyEvent.KEYCODE_DPAD_CENTER: case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER: case KeyEvent.KEYCODE_SPACE:
            case KeyEvent.KEYCODE_BACK: case KeyEvent.KEYCODE_ESCAPE:
            case KeyEvent.KEYCODE_MENU: case KeyEvent.KEYCODE_INFO:
            case KeyEvent.KEYCODE_PROG_RED: case KeyEvent.KEYCODE_PROG_GREEN:
            case KeyEvent.KEYCODE_PROG_YELLOW: case KeyEvent.KEYCODE_PROG_BLUE:
            case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE:
                return true;
            default:
                return false;
        }
    }

    public boolean isKeyRemoteDevice(String name, int vendor, int product) {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && device.getName().equals(name) &&
                    device.getVendorId() == vendor && device.getProductId() == product &&
                    RemoteInputDevice.isKeyRemote(device.getSources(),
                            device.getKeyboardType(), device.getName())) return true;
        }
        return false;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (!isRemoteKey(event)) return super.dispatchKeyEvent(event);
        final int key = event.getKeyCode();
        final boolean down = event.getAction() == KeyEvent.ACTION_DOWN && !event.isCanceled();
        if (!customRemoteInput || forwardedRemoteKeys.contains(key)) {
            if (down) forwardedRemoteKeys.add(key);
            else forwardedRemoteKeys.remove(key);
            return super.dispatchKeyEvent(event);
        }
        if (event.getAction() != KeyEvent.ACTION_DOWN && event.getAction() != KeyEvent.ACTION_UP) return true;
        if (down && event.getRepeatCount() > 0) return true;
        synchronized (this) {
            if (down) heldRemoteKeys.add(key);
            else heldRemoteKeys.remove(key);
            remoteKeys.addLast(((long) key << 1) | (down ? 1 : 0));
        }
        return true;
    }

    @Override
    protected void onPause() {
        activityResumed = false;
        if (usbControllers != null) usbControllers.pause();
        releaseRemoteKeys();
        for (int key : forwardedRemoteKeys) onNativeKeyUp(key);
        forwardedRemoteKeys.clear();
        super.onPause();
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        usbControllers = new UsbControllerCapture(this);
        if (savedInstanceState == null && !hasRomStorageAccess()) {
            storagePromptOpen = true;
            new AlertDialog.Builder(this)
                    .setTitle(R.string.rom_storage_title)
                    .setMessage(R.string.rom_storage_explanation)
                    .setPositiveButton(
                            Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                                    ? R.string.rom_storage_settings : R.string.rom_storage_allow,
                            (dialog, which) -> requestRomStorageAccess())
                    .setNegativeButton(R.string.rom_storage_not_now, null)
                    .setOnDismissListener(dialog -> {
                        storagePromptOpen = false;
                        if (activityResumed) usbControllers.resume();
                    })
                    .show();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        activityResumed = true;
        if (usbControllers != null && !storagePromptOpen) usbControllers.resume();
    }

    @Override
    protected void onDestroy() {
        if (usbControllers != null) usbControllers.destroy();
        super.onDestroy();
    }

    private boolean hasRomStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    @SuppressWarnings("deprecation")
    private void requestRomStorageAccess() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE},
                    REQUEST_ROM_STORAGE);
            return;
        }
        try {
            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
            intent.setData(Uri.parse("package:" + getPackageName()));
            startActivityForResult(intent, REQUEST_ROM_STORAGE);
        } catch (ActivityNotFoundException | SecurityException error) {
            Log.w(TAG, "App-specific all-files settings are unavailable", error);
            try {
                startActivityForResult(
                        new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
                        REQUEST_ROM_STORAGE);
            } catch (ActivityNotFoundException | SecurityException fallbackError) {
                Log.e(TAG, "Cannot open all-files access settings", fallbackError);
                Toast.makeText(this, R.string.rom_storage_settings_unavailable,
                        Toast.LENGTH_LONG).show();
            }
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_ROM_STORAGE) showRomStorageResult();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQUEST_ROM_STORAGE) showRomStorageResult();
    }

    private void showRomStorageResult() {
        Toast.makeText(this, hasRomStorageAccess()
                ? R.string.rom_storage_granted : R.string.rom_storage_denied,
                Toast.LENGTH_LONG).show();
    }
}
