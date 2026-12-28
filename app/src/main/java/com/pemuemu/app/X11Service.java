package com.pemuemu.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.ComponentName;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.Process;
import android.system.Os;
import android.util.Log;

import com.termux.x11.PemuX11Starter;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The X server (Termux:X11's "lorie"), in its own process (":x11", see the manifest): the server ends the process
 * when it stops, and its state is global. Its socket is x11Dir()/.X11-unix/X0, which `pemu login` shares with the guest
 * as /tmp/.X11-unix/X0 (bashrc), so a guest program with DISPLAY=:0 connects like on any Linux.
 * Termux:X11's Activity (com.termux.x11.MainActivity) shows the screen; it finds the server through a broadcast.
 */
public class X11Service extends Service {

    static final String ACTION_STOP = "com.pemuemu.app.X11_STOP";
    private static final String TAG = "pemuemu-x11";
    private static final String CHANNEL_ID = "pemuemu_x11";
    private static final int NOTIF_ID = 2;
    private static final int XKB_VERSION = 1;          // raise when the xkb.zip of CI changes: it is unpacked again

    private static boolean started;

    /** A crash or kill of the app's main process does not reach this one by itself: the binding reports it. */
    private final ServiceConnection app = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) { }
        @Override public void onServiceDisconnected(ComponentName name) { Process.killProcess(Process.myPid()); }
    };

    @Override
    public void onCreate() {
        super.onCreate();
        bindService(new Intent(this, PemuService.class), app, 0);   // 0: never start the session service from here
    }

    @Override
    public void onDestroy() {
        super.onDestroy();
        Process.killProcess(Process.myPid());                      // the X server cannot be stopped any other way
    }

    /** TMPDIR of the X server: the socket is in its .X11-unix folder. Below ~/.pemu, the folder pemu uses for its files. */
    static File x11Dir(Context ctx) {
        return new File(ctx.getFilesDir(), "home/.pemu/x11");
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
            Process.killProcess(Process.myPid());      // the X server cannot be stopped any other way
            return START_NOT_STICKY;
        }

        Notification n = buildNotification();
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } else {
            startForeground(NOTIF_ID, n);
        }

        if (!started) {
            started = true;
            try {
                startServer();
            } catch (Throwable t) {
                Log.e(TAG, "cannot start the X server", t);
                stopForeground(STOP_FOREGROUND_REMOVE);
                stopSelf();
                Process.killProcess(Process.myPid());
            }
        }
        return START_NOT_STICKY;
    }

    private void startServer() throws Exception {
        File dir = x11Dir(this);
        new File(dir, ".X11-unix").mkdirs();
        File xkb = new File(getFilesDir(), "x11-xkb");
        unpackXkb(xkb);

        Os.setenv("TMPDIR", dir.getAbsolutePath(), true);            // socket, lock file and compiled keymaps go here
        Os.setenv("XKB_CONFIG_ROOT", xkb.getAbsolutePath(), true);
        // -ac: no X authority; the socket is in this app's private folder, only this app and its guests reach it.
        // MIT-SHM: the server opens the guests' System V segments in pemu's temp folder (lorie/shm/pemu_shm.c).
        Os.setenv("PEMU_TMPDIR", new File(getFilesDir(), "home/.pemu/tmp").getAbsolutePath(), true);
        PemuX11Starter.start(getApplicationContext(), new String[]{":0", "-ac", "-nolisten", "tcp"});
    }

    /** The XKB keyboard data (assets/xkb.zip, added by CI from the xkb-data package) is unpacked once per version. */
    private void unpackXkb(File dest) throws Exception {
        File mark = new File(dest, ".version");
        if (mark.isFile() && String.valueOf(XKB_VERSION).equals(read(mark))) return;
        deleteTree(dest);
        dest.mkdirs();
        String root = dest.getCanonicalPath() + File.separator;
        try (InputStream in = getAssets().open("xkb.zip"); ZipInputStream z = new ZipInputStream(in)) {
            byte[] buf = new byte[1 << 16];
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                File f = new File(dest, e.getName());
                if (!f.getCanonicalPath().startsWith(root)) continue;      // never write outside dest
                if (e.isDirectory()) { f.mkdirs(); continue; }
                f.getParentFile().mkdirs();
                try (FileOutputStream o = new FileOutputStream(f)) {
                    for (int r; (r = z.read(buf)) > 0; ) o.write(buf, 0, r);
                }
            }
        }
        try (FileOutputStream o = new FileOutputStream(mark)) { o.write(String.valueOf(XKB_VERSION).getBytes()); }
    }

    private static String read(File f) {
        try (java.io.FileInputStream i = new java.io.FileInputStream(f)) {
            byte[] b = new byte[32];
            int n = i.read(b);
            return n > 0 ? new String(b, 0, n).trim() : "";
        } catch (Throwable t) { return ""; }
    }

    private static void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) deleteTree(k);
        f.delete();
    }

    @SuppressWarnings("deprecation")      // Notification.Builder(Context): needed below API 26 (minSdk is 24)
    private Notification buildNotification() {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= 26 && nm != null) {
            nm.createNotificationChannel(new NotificationChannel(CHANNEL_ID, "X11 server", NotificationManager.IMPORTANCE_LOW));
        }
        int piFlags = PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT;
        PendingIntent open = PendingIntent.getActivity(this, 2,
                new Intent().setClassName(getPackageName(), "com.termux.x11.MainActivity"), piFlags);
        PendingIntent stop = PendingIntent.getService(this, 3,
                new Intent(this, X11Service.class).setAction(ACTION_STOP), piFlags);
        Notification.Builder b = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        b.setSmallIcon(R.drawable.ic_stat)
         .setContentTitle("pemuemu X11")
         .setContentText("X server on :0 — tap to open the screen")
         .setContentIntent(open)
         .setOngoing(true)
         .addAction(new Notification.Action.Builder(R.drawable.ic_stat, "Stop", stop).build());
        return b.build();
    }

    @Override
    public IBinder onBind(Intent intent) { return null; }
}
