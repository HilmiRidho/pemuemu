package com.termux.x11;

import static android.os.Build.VERSION.SDK_INT;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Build.VERSION_CODES;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.Surface;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;

import androidx.annotation.Keep;

import com.termux.x11.input.InputEventSender;
import com.termux.x11.input.TouchInputHandler;

import java.lang.ref.WeakReference;

/**
 * The screen of the X server: a LorieView plus the touch / keyboard handling around it.
 * It finds the server through the broadcast of CmdEntryPoint (see LorieApp), takes the server's X connection
 * and hands over its Surface. Fixed settings: native resolution, direct touch input, no extra-keys bar.
 * The Back key shows / hides the soft keyboard.
 */
public class MainActivity extends Activity {
    public static final Handler handler = new Handler(Looper.getMainLooper());

    private static final long WATCHDOG_INTERVAL_MS = 200, HEARTBEAT_TIMEOUT_MS = 3000;
    private static WeakReference<MainActivity> instance = new WeakReference<>(null);

    public TouchInputHandler mInputHandler;       // also read by LorieView
    protected ICmdEntryInterface service;         // the X server, as long as it is alive
    private View noServerSignal;
    private LorieView lorieView;
    private BottomPane pane;
    private View rootView, paneHolder;
    private int keyboardHeight;
    private boolean externalKeyboardConnected;
    private boolean surfacePending;
    private long lastWatchdogRun;
    /** Written from native code on every heartbeat of the server. */
    @Keep private long lastServerHeartbeat;

    private final Runnable connectRetry = this::tryConnect;
    private final Runnable watchdog = this::checkServerHeartbeat;

    static MainActivity current() { return instance.get(); }

    /** Unwraps the activity a view's Context was inflated with, if any. */
    public static MainActivity findActivity(Context context) {
        while (context instanceof ContextWrapper) {
            if (context instanceof MainActivity)
                return (MainActivity) context;
            context = ((ContextWrapper) context).getBaseContext();
        }
        return null;
    }

    public LorieView getLorieView() { return lorieView; }

    @Override
    @SuppressLint("ClickableViewAccessibility")
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        instance = new WeakReference<>(this);

        requestWindowFeature(Window.FEATURE_NO_TITLE);
        setContentView(R.layout.main_activity);
        if (SDK_INT >= VERSION_CODES.P) {
            WindowManager.LayoutParams a = getWindow().getAttributes();
            a.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_NEVER;
            getWindow().setAttributes(a);
        }

        setUpPane();
        setUpKeyboardInsets();

        noServerSignal = findViewById(R.id.no_server_signal);

        lorieView = findViewById(R.id.lorieView);
        lorieView.setObscuredBottom(keyboardHeight);      // the keyboard may be up already
        lorieView.setXOwnsInput(pane == null);      // with a terminal below, it keeps the keyboard until an X window is touched
        View lorieParent = (View) lorieView.getParent();

        mInputHandler = new TouchInputHandler(this, new InputEventSender(this, lorieView));
        lorieView.setOnKeyListener((v, k, e) -> mInputHandler.sendKeyEvent(e));

        lorieParent.setOnTouchListener((v, e) -> {
            // A touch that starts outside every X window (the transparent part) is not ours: returning false hands it
            // (and the rest of its gesture) to the terminal below.
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                boolean inXWindow = lorieView.isXWindowAt(e.getX(), e.getY());
                if (pane != null)
                    lorieView.setXOwnsInput(inXWindow);      // the keyboard follows the last touch: X window or terminal
                if (!inXWindow) {
                    if (pane != null)
                        pane.getView().requestFocus();
                    return false;
                }
            }
            // Avoid batched MotionEvent objects and reduce latency.
            if (e.getAction() == MotionEvent.ACTION_DOWN)
                lorieParent.requestUnbufferedDispatch(e);
            return mInputHandler.handleTouchEvent(lorieParent, lorieView, e);
        });
        lorieParent.setOnHoverListener((v, e) -> mInputHandler.handleTouchEvent(lorieParent, lorieView, e));
        lorieParent.setOnGenericMotionListener((v, e) -> mInputHandler.handleTouchEvent(lorieParent, lorieView, e));
        if (SDK_INT >= VERSION_CODES.O) {
            lorieView.setOnCapturedPointerListener((v, e) -> mInputHandler.handleTouchEvent(lorieView, lorieView, e));
            lorieParent.setOnCapturedPointerListener((v, e) -> mInputHandler.handleTouchEvent(lorieView, lorieView, e));
        }
        lorieView.setCallback((w, h, transform) -> mInputHandler.handleInputTransformChanged(w, h, transform));

        mInputHandler.applyDefaults();
        lorieView.applyDefaults();

        LorieApp app = (LorieApp) getApplication();
        IBinder pending = app.pendingConnection;
        app.pendingConnection = null;
        if (pending != null)
            connectToService(pending);
        tryConnect();
    }

    /** The host app's pane (terminal) fills the window; the X screen is drawn above it. */
    private void setUpPane() {
        BottomPane.Factory factory = LorieApp.bottomPane;
        if (factory == null)
            return;
        pane = factory.create(this);
        ((android.view.ViewGroup) findViewById(R.id.bottomPane)).addView(pane.getView(),
                new android.view.ViewGroup.LayoutParams(-1, -1));
    }

    /**
     * The window is not resized for the soft keyboard (windowSoftInputMode adjustNothing): a resize would change the size of the X screen.
     * The keyboard height is read from the insets instead. The X picture is told how much of its bottom is covered
     * (LorieView.setObscuredBottom), and the terminal pane, which does reflow for the keyboard, gets it as bottom padding.
     */
    private void setUpKeyboardInsets() {
        rootView = findViewById(R.id.root);
        paneHolder = findViewById(R.id.bottomPane);
        rootView.setOnApplyWindowInsetsListener((v, insets) -> {
            WindowInsets result = v.onApplyWindowInsets(insets);      // the default handling: fitsSystemWindows (status and navigation bars)
            if (SDK_INT >= VERSION_CODES.R)
                // the keyboard inset starts at the screen's bottom edge, the root is already padded by the navigation bar
                setKeyboardHeight(insets.getInsets(WindowInsets.Type.ime()).bottom - v.getPaddingBottom());
            return result;
        });
        if (SDK_INT < VERSION_CODES.R) {
            // Before API 30 the keyboard is not part of the insets unless the window is resized: look at what is left visible.
            final Rect visible = new Rect();
            final int[] location = new int[2];
            rootView.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
                rootView.getWindowVisibleDisplayFrame(visible);
                rootView.getLocationOnScreen(location);
                setKeyboardHeight(location[1] + rootView.getHeight() - rootView.getPaddingBottom() - visible.bottom);
            });
        }
    }

    private void setKeyboardHeight(int height) {
        height = Math.max(0, height);
        if (height == keyboardHeight)
            return;
        keyboardHeight = height;
        paneHolder.setPadding(0, 0, 0, height);
        if (lorieView != null)
            lorieView.setObscuredBottom(height);
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (pane != null) pane.onRequestPermissionsResult(requestCode);
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (pane != null) pane.onStart();
    }

    @Override
    protected void onStop() {
        if (pane != null) pane.onStop();
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        if (pane != null) pane.onDestroy();
        handler.removeCallbacks(watchdog);
        handler.removeCallbacks(connectRetry);
        if (mInputHandler != null)
            mInputHandler.onDestroy();
        if (instance.get() == this)
            instance = new WeakReference<>(null);
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        lorieView.requestFocus();
        lastServerHeartbeat = lastWatchdogRun = SystemClock.uptimeMillis();
        handler.postDelayed(watchdog, WATCHDOG_INTERVAL_MS);
        tryConnect();           // picks the retry loop up again (onPause stopped it); returns at once when connected
    }

    @Override
    protected void onPause() {
        lorieView.setKeyboardVisible(false);
        handler.removeCallbacks(watchdog);
        handler.removeCallbacks(connectRetry);      // no 250 ms polling for a missing server while the screen is in the background
        noServerSignal.setVisibility(View.GONE);
        super.onPause();
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        lorieView.setKeyboardVisible(false);
    }

    /** Back is a key event for the X server (see TouchInputHandler); the system's own handling is off. */
    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() { }

    // ---- connection to the X server ---------------------------------------------------------------

    void connectToService(IBinder binder) {
        service = ICmdEntryInterface.Stub.asInterface(binder);
        try {
            if (service != null && service.asBinder().isBinderAlive()) {
                ParcelFileDescriptor logcat = service.getLogcatOutput();
                if (logcat != null)
                    lorieView.startLogcat(logcat.detachFd());
                tryConnect();
            }
        } catch (Exception e) {
            Log.e("MainActivity", "Cannot establish the connection", e);
        }
    }

    boolean tryConnect() {
        if (lorieView.connected()) {
            handler.removeCallbacks(connectRetry);
            return false;
        }

        if (service == null) {
            lorieView.requestConnection();      // knocks on the server's port; it answers with the broadcast
            scheduleConnect();
            return true;
        }

        try {
            ParcelFileDescriptor fd = service.getXConnection();
            if (fd != null) {
                lorieView.connect(fd.detachFd());
                clientConnectedStateChanged();
                lorieView.sendSurface();
                lorieView.triggerCallback();
                lorieView.applyDefaults();
            } else
                scheduleConnect();
        } catch (Exception e) {
            Log.e("MainActivity", "Cannot establish the connection", e);
            service = null;
            scheduleConnect();
        }
        return false;
    }

    private void scheduleConnect() {
        handler.removeCallbacks(connectRetry);
        // no server yet (X11 off): poll slowly, the server's broadcast connects at once anyway
        handler.postDelayed(connectRetry, service == null ? 1000 : 250);
    }

    void disconnectService() {
        service = null;
        runOnUiThread(() -> { lorieView.connect(-1); clientConnectedStateChanged(); });
    }

    /** The X server draws into the surface itself. */
    void windowChanged(Surface surface) {
        // The call waits for the server to take the surface, which a stalled server never does.
        surfacePending = serverStalled();
        if (service == null || surfacePending)
            return;
        try {
            service.windowChanged(surface);
        } catch (RemoteException e) {
            Log.e("MainActivity", "Cannot hand the surface to the X server", e);
        }
    }

    void cursorWindowChanged(Surface surface) {
        if (service == null || serverStalled())
            return;
        try {
            service.cursorWindowChanged(surface);
        } catch (RemoteException e) {
            Log.e("MainActivity", "Cannot hand the cursor surface to the X server", e);
        }
    }

    /** Called from native code when a client connects to or disconnects from the server. */
    @Keep
    void clientConnectedStateChanged() {
        runOnUiThread(() -> {
            boolean connected = lorieView.connected();
            lastServerHeartbeat = SystemClock.uptimeMillis();
            if (!connected)
                setCapturingEnabled(false);

            noServerSignal.setVisibility(View.GONE);
            lorieView.setVisibility(connected ? View.VISIBLE : View.INVISIBLE);

            // Recover the connection if its file descriptor was broken for some reason.
            if (!connected)
                tryConnect();
            else
                lorieView.setPointerIcon(PointerIcon.getSystemIcon(this, PointerIcon.TYPE_NULL));
        });
    }

    // ---- server watchdog: a stalled server must not freeze the UI -----------------------------------

    private boolean serverStalled() {
        return lorieView.connected() && SystemClock.uptimeMillis() - lastServerHeartbeat > HEARTBEAT_TIMEOUT_MS;
    }

    private void checkServerHeartbeat() {
        long now = SystemClock.uptimeMillis();
        // A late run means this thread was stalled, so queued heartbeats have not been read yet.
        if (now - lastWatchdogRun > HEARTBEAT_TIMEOUT_MS / 2)
            lastServerHeartbeat = now;
        lastWatchdogRun = now;

        boolean stalled = serverStalled();
        if (surfacePending && !stalled)
            lorieView.sendSurface();
        noServerSignal.setVisibility(stalled ? View.VISIBLE : View.GONE);
        handler.postDelayed(watchdog, WATCHDOG_INTERVAL_MS);
    }

    // ---- used by LorieView / the input handlers ---------------------------------------------------

    @SuppressWarnings("deprecation")      // Display.getRealMetrics: the replacement needs API 30, minSdk is 24
    public void getRealMetrics(DisplayMetrics m) {
        if (lorieView != null && lorieView.getDisplay() != null)
            lorieView.getDisplay().getRealMetrics(m);
    }

    public void setCapturingEnabled(boolean enabled) {
        if (mInputHandler != null)
            mInputHandler.setCapturingEnabled(enabled);
    }

    public void setExternalKeyboardConnected(boolean connected) {
        externalKeyboardConnected = connected;
        if (connected)
            lorieView.setKeyboardVisible(false);
        lorieView.requestFocus();
    }

    public boolean handleKey(android.view.KeyEvent e) {
        return mInputHandler.sendKeyEvent(e);
    }

    public void toggleKeyboardVisibility() {
        if (externalKeyboardConnected)
            lorieView.setKeyboardVisible(false);
        else
            lorieView.toggleKeyboardVisible();
    }
}
