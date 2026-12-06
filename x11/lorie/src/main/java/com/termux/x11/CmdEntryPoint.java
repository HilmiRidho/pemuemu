package com.termux.x11;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.view.Surface;

import androidx.annotation.Keep;

import dalvik.annotation.optimization.CriticalNative;

/**
 * The X server, as seen from Java. The server itself is native (libXlorie.so); this class only starts it,
 * hands out its two file descriptors and tells the screen Activity "the server is ready".
 *
 * Upstream Termux:X11 also starts the server from app_process (adb / Termux) and then needs hidden Android
 * APIs to send that broadcast. Here the app is the host (see PemuX11Starter), so a plain Context does it.
 */
@Keep @SuppressLint({"StaticFieldLeak"})
public class CmdEntryPoint extends ICmdEntryInterface.Stub {
    public static final String ACTION_START = "com.termux.x11.CmdEntryPoint.ACTION_START";
    public static final String EXTRA_DOCUMENT_TAG = "document_tag";   // set by native code when the server gets "-tag"

    static final Handler handler = new Handler(Looper.getMainLooper());
    /** Set by the host before the first instance is created. */
    public static Context ctx;

    private final Intent intent = createIntent();
    private boolean broadcastPending;

    CmdEntryPoint(String[] args) {
        if (!start(args))
            System.exit(1);
    }

    // Called from native once OsVendorInit() resolves the "-tag" argument, if any.
    void setDocumentTag(String tag) {
        if (tag != null)
            intent.putExtra(EXTRA_DOCUMENT_TAG, tag);
    }

    private Intent createIntent() {
        Bundle bundle = new Bundle();
        bundle.putBinder(null, this);

        Intent intent = new Intent(ACTION_START);
        intent.putExtra(null, bundle);
        intent.setPackage(ctx.getPackageName());
        return intent;
    }

    // Called from native (the X server thread) on every knock on the port; bursts are coalesced into one broadcast.
    private void sendBroadcast() {
        synchronized (this) {
            if (broadcastPending)
                return;
            broadcastPending = true;
        }
        handler.postDelayed(() -> {
            synchronized (this) { broadcastPending = false; }
            ctx.sendBroadcast(intent);
        }, 250);
    }

    // In some cases the Activity cannot connect to the opened port, which then works like a lock file.
    private void sendBroadcastDelayed() {
        if (!connected())
            ctx.sendBroadcast(intent);

        handler.postDelayed(this::sendBroadcastDelayed, 1000);
    }

    public native boolean start(String[] args);
    public native void windowChanged(Surface surface);
    public native void cursorWindowChanged(Surface surface);
    public native ParcelFileDescriptor getXConnection();
    public native ParcelFileDescriptor getLogcatOutput();
    public native void reportFatalError(String message);
    @CriticalNative private static native boolean connected();
}
