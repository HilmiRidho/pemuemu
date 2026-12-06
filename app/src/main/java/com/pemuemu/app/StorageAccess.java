package com.pemuemu.app;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;

/** Asks once for access to shared storage so pemu can read files such as /sdcard/rootfs.tar.xz. */
final class StorageAccess {
    private StorageAccess() { }

    static void request(Activity a) {
        try {
            SharedPreferences prefs = a.getSharedPreferences("pemuemu", Context.MODE_PRIVATE);
            if (Build.VERSION.SDK_INT >= 30) {
                if (Environment.isExternalStorageManager()) return;
                if (prefs.getBoolean("storage_asked", false)) return;
                prefs.edit().putBoolean("storage_asked", true).apply();
                try {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                            Uri.parse("package:" + a.getPackageName())));
                } catch (Throwable t) {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                }
            } else if (a.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                    != PackageManager.PERMISSION_GRANTED) {
                a.requestPermissions(new String[]{
                        Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE}, 2);
            }
        } catch (Throwable ignored) { }
    }
}
