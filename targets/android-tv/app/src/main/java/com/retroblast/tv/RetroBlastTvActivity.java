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
import android.widget.Toast;
import org.kit2d.Kit2DActivity;

public final class RetroBlastTvActivity extends Kit2DActivity {
    private static final String TAG = "RetroBlast";
    private static final int REQUEST_ROM_STORAGE = 1001;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (savedInstanceState == null && !hasRomStorageAccess()) {
            new AlertDialog.Builder(this)
                    .setTitle(R.string.rom_storage_title)
                    .setMessage(R.string.rom_storage_explanation)
                    .setPositiveButton(
                            Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                                    ? R.string.rom_storage_settings : R.string.rom_storage_allow,
                            (dialog, which) -> requestRomStorageAccess())
                    .setNegativeButton(R.string.rom_storage_not_now, null)
                    .show();
        }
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
