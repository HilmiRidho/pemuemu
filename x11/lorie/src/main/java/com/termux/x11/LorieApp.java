package com.termux.x11;

import android.app.Application;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.IBinder;
import android.util.Log;

/**
 * Only job: pass the "X server is ready" broadcast (it carries the server's Binder) to the screen Activity,
 * or keep the Binder until the Activity exists.
 */
public class LorieApp extends Application {
    static final String ACTION_STOP = "com.termux.x11.ACTION_STOP";

    /** Set by the host app: makes the view shown below the X screen (null: the X screen fills the window). */
    public static volatile BottomPane.Factory bottomPane;

    /** Binder of a server that announced itself before the Activity was there. Main thread only. */
    IBinder pendingConnection;

    void onBroadcastReceive(Intent intent) {
        String action = intent.getAction();
        MainActivity activity = MainActivity.current();

        if (CmdEntryPoint.ACTION_START.equals(action)) {
            Bundle bundle = intent.getBundleExtra(null);
            IBinder binder = bundle == null ? null : bundle.getBinder(null);
            if (binder == null)
                return;

            if (activity != null) {
                try {
                    activity.connectToService(binder);
                } catch (Exception e) {
                    Log.e("LorieApp", "Cannot take the connection details from the binder", e);
                }
            } else {
                pendingConnection = binder;
            }
        } else if (ACTION_STOP.equals(action) && activity != null) {
            activity.finishAffinity();
        }
    }

    public static class Receiver extends BroadcastReceiver {
        @Override
        public void onReceive(Context context, Intent intent) {
            ((LorieApp) context.getApplicationContext()).onBroadcastReceive(intent);
        }
    }
}
