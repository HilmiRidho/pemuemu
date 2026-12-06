package com.termux.x11;

import android.content.Context;

/**
 * Starts the X server inside the calling process (pemuemu runs it in its ":x11" process).
 * Lives in Termux:X11's package because CmdEntryPoint's constructor is package-private.
 * Termux:X11 itself starts the server from app_process (adb / Termux); here the app is the host.
 */
public final class PemuX11Starter {
    private PemuX11Starter() { }

    /** Call on the main thread, after TMPDIR and XKB_CONFIG_ROOT are set. Throws when the server cannot start. */
    public static void start(Context appContext, String[] args) {
        CmdEntryPoint.ctx = appContext;          // used to send the "server is ready" broadcast to the Activity
        System.loadLibrary("Xlorie");
        new CmdEntryPoint(args);                  // starts the X server thread; exits the process when it fails
    }
}
