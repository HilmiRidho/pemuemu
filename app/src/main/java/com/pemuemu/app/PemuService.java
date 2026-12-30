package com.pemuemu.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;

import com.termux.terminal.TerminalSession;
import com.termux.terminal.TerminalSessionClient;

import java.io.File;
import java.util.ArrayList;

/**
 * Owns the pemu terminal session. Runs as a foreground service (notification + wake lock)
 * so the session stays alive when the app is closed or in the background.
 * The activities attach to this session through {@link TerminalPane}.
 */
public class PemuService extends Service {

    static final String ACTION_EXIT = "com.pemuemu.app.EXIT";
    private static final String CHANNEL_ID = "pemuemu_session";
    private static final int NOTIF_ID = 1;

    /** Panes showing the session: the terminal Activity and/or the X screen's Activity. The last one started is the active one. */
    private static final java.util.concurrent.CopyOnWriteArrayList<TerminalPane> panes = new java.util.concurrent.CopyOnWriteArrayList<>();

    static void addPane(TerminalPane p) { panes.remove(p); panes.add(p); }
    static void removePane(TerminalPane p) { panes.remove(p); }
    /** The pane the user is (most recently) looking at, null if none. */
    static TerminalPane activePane() { return panes.isEmpty() ? null : panes.get(panes.size() - 1); }
    static TerminalSession session;
    /** pid of the shell (session/process group leader), set by setTerminalShellPid. */
    static volatile int shellPid = -1;

    private PowerManager.WakeLock wakeLock;

    /** Copies an asset folder (or file) to disk, recursively. */
    private static void copyAssets(android.content.res.AssetManager am, String path, File dst) {
        try {
            String[] list = am.list(path);
            if (list != null && list.length > 0) {
                dst.mkdirs();
                for (String name : list) copyAssets(am, path + "/" + name, new File(dst, name));
            } else {
                try (java.io.InputStream in = am.open(path);
                     java.io.FileOutputStream out = new java.io.FileOutputStream(dst)) {
                    byte[] buf = new byte[4096];
                    int n;
                    while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                }
            }
        } catch (Throwable t) {
            Log.e("pemuemu", "cannot copy asset " + path, t);
        }
    }

    // ------------------------------------------------------------------ session

    /** Creates the session if there is none; called from MainActivity. */
    static synchronized TerminalSession ensureSession(Context ctx) {
        if (session != null && session.isRunning()) return session;

        File files = ctx.getFilesDir();
        File home = new File(files, "home");
        File bin = new File(files, "bin");
        File bashRc = new File(files, "bashrc");
        // terminfo database (compiled by app/build-bash.sh): Android has none, and bash's readline needs it for the cursor keys and line editing
        File terminfo = new File(files, "terminfo");
        // libbash.so = GNU bash built by app/build-bash.sh (extracted by Android into the native lib folder, like libpemu.so)
        File bashBin = new File(ctx.getApplicationInfo().nativeLibraryDir, "libbash.so");
        home.mkdirs();
        bin.mkdirs();
        // ~/.pemu is where pemu keeps its rootfs images and temp files
        new File(home, ".pemu/rootfs").mkdirs();
        new File(home, ".pemu/tmp").mkdirs();
        // X11: the socket directory is shared with the guest as /tmp/.X11-unix (see bashrc)
        File x11 = X11Service.x11Dir(ctx);
        new File(x11, ".X11-unix").mkdirs();
        // virgl (GPU for guests): the vtest server's socket and pid file live here; `pemu login` shares the socket as /tmp/.virgl_test (see bashrc)
        File virgl = new File(home, ".pemu/virgl");
        virgl.mkdirs();

        // PulseAudio (sound for guests): libraries and modules come from assets/pulse.zip (see bashrc: pulse)
        File pulse = new File(home, ".pemu/pulse");
        unpackPulse(ctx, pulse);

        // libpemu.so = the pemu binary (extracted by Android into the native lib folder, executable)
        String pemuBin = ctx.getApplicationInfo().nativeLibraryDir + "/libpemu.so";

        // `pemu` command in PATH
        try {
            File link = new File(bin, "pemu");
            link.delete();
            android.system.Os.symlink(pemuBin, link.getAbsolutePath());
        } catch (Throwable ignored) { }

        // shell config (prompt, startup output)
        try (java.io.InputStream in = ctx.getAssets().open("bashrc");
             java.io.FileOutputStream out = new java.io.FileOutputStream(bashRc)) {
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        } catch (Throwable t) {
            Log.e("pemuemu", "cannot write bashrc", t);
        }

        copyAssets(ctx.getAssets(), "terminfo", terminfo);

        ArrayList<String> env = new ArrayList<>();
        env.add("TERM=xterm-256color");
        env.add("COLORTERM=truecolor");
        env.add("LANG=en_US.UTF-8");
        env.add("HOME=" + home.getAbsolutePath());
        env.add("PWD=" + home.getAbsolutePath());
        env.add("USER=pemu");
        env.add("SHELL=" + bashBin.getAbsolutePath());
        env.add("PATH=" + bin.getAbsolutePath() + ":/system/bin:/system/xbin");
        env.add("TMPDIR=" + ctx.getCacheDir().getAbsolutePath());
        env.add("HISTFILE=" + new File(files, "bash_history").getAbsolutePath());
        env.add("TERMINFO=" + terminfo.getAbsolutePath());
        env.add("PEMU_BIN=" + pemuBin);
        // keep translated code between runs (less re-translation when a program starts again); pemu creates the folder (0700)
        env.add("PEMU_JIT_CACHE=" + new File(home, ".pemu/jit").getAbsolutePath());
        env.add("PEMU_X11_DIR=" + x11.getAbsolutePath());
        // libvirgl_test_server.so = virglrenderer's vtest server (extracted by Android into the native lib folder, like libpemu.so)
        env.add("PEMU_VIRGL_BIN=" + ctx.getApplicationInfo().nativeLibraryDir + "/libvirgl_test_server.so");
        env.add("PEMU_VIRGL_DIR=" + virgl.getAbsolutePath());

        env.add("PEMU_PULSE_BIN=" + ctx.getApplicationInfo().nativeLibraryDir + "/libpulseaudio_server.so");
        env.add("PEMU_PULSE_DIR=" + pulse.getAbsolutePath());

        String[] args = new String[]{"bash", "--noprofile", "--rcfile", bashRc.getAbsolutePath(), "-i"};
        session = new TerminalSession(bashBin.getAbsolutePath(), home.getAbsolutePath(), args,
                env.toArray(new String[0]), 2000, CLIENT);
        return session;
    }

    /** Unpacks assets/pulse.zip once per installed APK; without the asset nothing happens. */
    private static void unpackPulse(Context ctx, File dir) {
        try {
            long apk = ctx.getPackageManager().getPackageInfo(ctx.getPackageName(), 0).lastUpdateTime;
            File stamp = new File(dir, ".stamp-" + apk);
            if (stamp.exists()) return;
            new File(dir, "run").mkdirs();
            new File(dir, "state").mkdirs();
            try (java.util.zip.ZipInputStream zip = new java.util.zip.ZipInputStream(ctx.getAssets().open("pulse.zip"))) {
                java.util.zip.ZipEntry e;
                byte[] buf = new byte[65536];
                while ((e = zip.getNextEntry()) != null) {
                    File out = new File(dir, e.getName());
                    if (!out.getCanonicalPath().startsWith(dir.getCanonicalPath() + File.separator) || e.isDirectory()) continue;
                    out.getParentFile().mkdirs();
                    out.delete();   // a running server keeps the old file
                    try (java.io.FileOutputStream o = new java.io.FileOutputStream(out)) {
                        int n;
                        while ((n = zip.read(buf)) > 0) o.write(buf, 0, n);
                    }
                }
            }
            stamp.createNewFile();
        } catch (Throwable t) {
            Log.w("pemuemu", "PulseAudio not unpacked", t);
        }
    }

    /**
     * Kills the shell AND its child process (pemu). finishIfRunning() alone only kills the shell,
     * so pemu could keep running as an orphan after Exit (wasting CPU/battery).
     * Order: SIGHUP first (the shell forwards it to its jobs), then SIGKILL if still alive.
     */
    private static void killSession() {
        final int pid = shellPid;
        shellPid = -1;
        if (pid <= 0) {
            if (session != null) session.finishIfRunning();
            return;
        }
        try { Os.kill(-pid, OsConstants.SIGHUP); } catch (Throwable ignored) { }
        try { Os.kill(pid, OsConstants.SIGHUP); } catch (Throwable ignored) { }
        new Thread(() -> {
            try { Thread.sleep(800); } catch (InterruptedException ignored) { }
            try { Os.kill(-pid, OsConstants.SIGKILL); } catch (Throwable ignored) { }
            try { Os.kill(pid, OsConstants.SIGKILL); } catch (Throwable ignored) { }
        }, "pemuemu-kill").start();
    }

    /** Session client: forwards events to the visible activity, if any. */
    private static final TerminalSessionClient CLIENT = new TerminalSessionClient() {
        public void onTextChanged(TerminalSession s) {
            for (TerminalPane a : panes) a.onScreenChanged();
        }
        public void onTitleChanged(TerminalSession s) {
            // the `x11` command of bashrc sets the title "pemuemu-x11-<number>"
            String t = s.getTitle();
            TerminalPane a = activePane();
            if (t != null && t.startsWith("pemuemu-x11-") && a != null) a.startX11();
        }
        public void onSessionFinished(TerminalSession s) {
            if (session != null && s != session) return;   // old session; a new one already exists
            session = null;
            shellPid = -1;
            for (TerminalPane a : panes) a.onSessionEnded();
            if (appContext != null) appContext.stopService(new Intent(appContext, PemuService.class));
        }
        public void onCopyTextToClipboard(TerminalSession s, String text) {
            TerminalPane a = activePane();
            if (a != null) a.copyToClipboard(text);
        }
        public void onPasteTextFromClipboard(TerminalSession s) {
            TerminalPane a = activePane();
            if (a != null) a.pasteFromClipboard();
        }
        public void onBell(TerminalSession s) { }
        public void onColorsChanged(TerminalSession s) { }
        public void onTerminalCursorStateChange(boolean state) { }
        public void setTerminalShellPid(TerminalSession s, int pid) { shellPid = pid; }
        public Integer getTerminalCursorStyle() { return null; }

        public void logError(String tag, String message) { Log.e(tag, message); }
        public void logWarn(String tag, String message) { Log.w(tag, message); }
        public void logInfo(String tag, String message) { Log.i(tag, message); }
        public void logDebug(String tag, String message) { Log.d(tag, message); }
        public void logVerbose(String tag, String message) { Log.v(tag, message); }
        public void logStackTraceWithMessage(String tag, String message, Exception e) { Log.e(tag, message, e); }
        public void logStackTrace(String tag, Exception e) { Log.e(tag, "error", e); }
    };

    private static volatile Context appContext;

    // ------------------------------------------------------------------ service

    @Override
    public void onCreate() {
        super.onCreate();
        appContext = getApplicationContext();

        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (pm != null) {
            wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "pemuemu:session");
            wakeLock.setReferenceCounted(false);
            wakeLock.acquire();
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_EXIT.equals(intent.getAction())) {
            killSession();
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
            return START_NOT_STICKY;
        }

        Notification n = buildNotification();
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTIF_ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } else {
            startForeground(NOTIF_ID, n);
        }
        return START_NOT_STICKY;   // the session lives in process memory; it cannot be restored if the process dies
    }

    @SuppressWarnings("deprecation")      // Notification.Builder(Context): needed below API 26 (minSdk is 24)
    private Notification buildNotification() {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= 26 && nm != null) {
            NotificationChannel ch = new NotificationChannel(CHANNEL_ID, "pemu session",
                    NotificationManager.IMPORTANCE_LOW);
            nm.createNotificationChannel(ch);
        }

        int piFlags = PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT;
        PendingIntent open = PendingIntent.getActivity(this, 0,
                new Intent().setClassName(getPackageName(), "com.termux.x11.MainActivity").addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP), piFlags);
        PendingIntent exit = PendingIntent.getService(this, 1,
                new Intent(this, PemuService.class).setAction(ACTION_EXIT), piFlags);

        Notification.Builder b = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        b.setSmallIcon(R.drawable.ic_stat)
         .setContentTitle("pemuemu")
         .setContentText("pemu is running in the background \u2014 tap to open")
         .setContentIntent(open)
         .setOngoing(true)
         .addAction(new Notification.Action.Builder(R.drawable.ic_stat, "Exit", exit).build());
        return b.build();
    }

    @Override
    public void onDestroy() {
        if (wakeLock != null && wakeLock.isHeld()) wakeLock.release();
        // Exit or end of the shell: the X server goes too (no-op if it is not running)
        stopService(new Intent(this, X11Service.class));
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) { return new android.os.Binder(); }   // X11Service watches this process
}
