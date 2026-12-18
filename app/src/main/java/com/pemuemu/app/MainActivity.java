package com.pemuemu.app;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;
import android.view.WindowManager;

/**
 * pemuemu - a terminal that only runs pemu. The terminal itself is {@link TerminalPane}; the X screen's Activity
 * shows the same pane below the X screen.
 */
public class MainActivity extends Activity {

    private TerminalPane pane;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestHighRefreshRate();

        pane = new TerminalPane(this);
        setContentView(pane.getView());

        // Permissions are requested one after another (notifications first, then storage) so the dialogs do not collide.
        if (!requestNotificationPermission()) StorageAccess.request(this);
        pane.focusAndShowKeyboard();
    }

    @Override protected void onStart() { super.onStart(); pane.onStart(); }
    @Override protected void onStop() { pane.onStop(); super.onStop(); }
    @Override protected void onDestroy() { pane.onDestroy(); super.onDestroy(); }

    /** @return true if the notification permission dialog is shown (the result arrives in onRequestPermissionsResult). */
    private boolean requestNotificationPermission() {
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
            return true;
        }
        return false;
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == 1) StorageAccess.request(this);
    }

    /** Requests the display mode with the highest refresh rate (same resolution) for smoother scrolling. */
    @SuppressWarnings("deprecation")
    private void requestHighRefreshRate() {
        if (Build.VERSION.SDK_INT < 23) return;
        try {
            Display d = getWindowManager().getDefaultDisplay();
            Display.Mode cur = d.getMode();
            Display.Mode best = cur;
            for (Display.Mode m : d.getSupportedModes()) {
                if (m.getPhysicalWidth() == cur.getPhysicalWidth()
                        && m.getPhysicalHeight() == cur.getPhysicalHeight()
                        && m.getRefreshRate() > best.getRefreshRate()) best = m;
            }
            if (best.getModeId() != cur.getModeId()) {
                WindowManager.LayoutParams lp = getWindow().getAttributes();
                lp.preferredDisplayModeId = best.getModeId();
                getWindow().setAttributes(lp);
            }
        } catch (Throwable ignored) { }
    }
}
