package com.termux.x11;

import android.content.Context;

/**
 * Starts the X server inside the calling process (pemuemu runs it in its ":x11" process).
 * Lives in this package because CmdEntryPoint's constructor is package-private.
 */
public final class PemuX11Starter {
    private PemuX11Starter() { }

    /** Call on the main thread, after TMPDIR and XKB_CONFIG_ROOT are set. Exits the process when the server cannot start. */
    public static void start(Context appContext, String[] args) {
        CmdEntryPoint.ctx = appContext;          // used to send the "server is ready" broadcast to the Activity
        System.loadLibrary("Xlorie");
        new CmdEntryPoint(args);
    }
}
