package com.pemuemu.app;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.Manifest;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.view.Display;
import android.view.WindowManager;
import android.os.Build;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.inputmethod.InputMethodManager;
import android.widget.LinearLayout;
import android.widget.TextView;

import com.termux.terminal.TerminalSession;
import com.termux.x11.BottomPane;
import com.termux.view.TerminalView;
import com.termux.view.TerminalViewClient;

/**
 * The terminal: the TerminalView plus the row of helper keys (ESC, CTRL, ALT, arrows, ...).
 * Black background, white text. Shown by {@link MainActivity} (alone) and by the X screen's Activity (below the
 * X screen), see {@link com.termux.x11.BottomPane}. All panes show the one session owned by {@link PemuService}.
 */
public class TerminalPane implements TerminalViewClient, BottomPane {

    private static final String TAG = "pemuemu";

    private final Activity host;
    private final LinearLayout root;
    private TerminalView terminalView;
    private TerminalSession session;

    private boolean ctrlOn = false;
    private boolean altOn = false;
    private TextView ctrlButton;
    private TextView altButton;

    private int fontSizePx;

    // Font size like Termux: default 12dp (rounded down to even), 2px steps, saved in preferences.
    private static final String PREFS = "pemuemu";
    private static final String PREF_FONT = "font_px";
    private static final int MIN_FONT_PX = 8;
    private int maxFontPx;

    // Screen updates are coalesced: at most one invalidate per frame.
    private boolean updatePending = false;
    private final Runnable updateRunnable = () -> {
        updatePending = false;
        if (terminalView != null) terminalView.onScreenUpdated();
    };

    // ------------------------------------------------------------------ lifecycle

    public TerminalPane(Activity host) {
        this.host = host;
        maxFontPx = dp(40);
        fontSizePx = clampFont(host.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getInt(PREF_FONT, defaultFontPx()));

        root = new LinearLayout(host);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.BLACK);

        terminalView = new TerminalView(host, null);
        terminalView.setBackgroundColor(Color.BLACK);
        terminalView.setTextSize(fontSizePx);
        terminalView.setTerminalViewClient(this);
        terminalView.setFocusable(true);
        terminalView.setFocusableInTouchMode(true);
        root.addView(terminalView, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        root.addView(buildExtraKeys(), new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        requestHighRefreshRate();
        startSession();
        // Permissions are requested one after another (notifications first, then storage) so the dialogs do not collide.
        if (!requestNotificationPermission()) StorageAccess.request(host);
        terminalView.requestFocus();
        terminalView.postDelayed(this::showKeyboard, 300);
    }

    /** @return true if the notification permission dialog is shown (the result arrives in onRequestPermissionsResult). */
    private boolean requestNotificationPermission() {
        if (Build.VERSION.SDK_INT >= 33
                && host.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            host.requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
            return true;
        }
        return false;
    }

    public void onRequestPermissionsResult(int requestCode) {
        if (requestCode == 1) StorageAccess.request(host);
    }

    public View getView() { return root; }

    public void onDestroy() {
        // The session is NOT killed here: it is owned by PemuService and stays alive in the background.
        PemuService.removePane(this);
        repeatHandler.removeCallbacksAndMessages(null);
    }

    public void onStart() {
        PemuService.addPane(this);
        updatePending = false;
        terminalView.updateSize();      // another pane may have resized the session meanwhile
        terminalView.onScreenUpdated();
    }

    public void onStop() {
        repeatHandler.removeCallbacksAndMessages(null);
    }

    // ------------------------------------------------------------------ session

    private void startSession() {
        session = PemuService.ensureSession(host);

        Intent svc = new Intent(host, PemuService.class);
        if (Build.VERSION.SDK_INT >= 26) host.startForegroundService(svc); else host.startService(svc);

        terminalView.attachSession(session);
    }

    // ------------------------------------------------------------------ called by PemuService

    void onScreenChanged() {
        if (terminalView == null || updatePending) return;
        updatePending = true;
        terminalView.postOnAnimation(updateRunnable);
    }

    void onSessionEnded() { host.finish(); }

    void copyToClipboard(String text) {
        ClipboardManager cm = (ClipboardManager) host.getSystemService(Context.CLIPBOARD_SERVICE);
        if (cm != null) cm.setPrimaryClip(ClipData.newPlainText("pemuemu", text));
    }

    void pasteFromClipboard() {
        ClipboardManager cm = (ClipboardManager) host.getSystemService(Context.CLIPBOARD_SERVICE);
        if (cm == null || !cm.hasPrimaryClip()) return;
        ClipData clip = cm.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) return;
        CharSequence text = clip.getItemAt(0).coerceToText(host);
        TerminalSession cur = terminalView.getCurrentSession();
        if (text != null && text.length() > 0 && cur != null && cur.getEmulator() != null) {
            cur.getEmulator().paste(text.toString());
        }
    }

    // ------------------------------------------------------------------ extra keys

    private View buildExtraKeys() {
        LinearLayout bar = new LinearLayout(host);
        bar.setOrientation(LinearLayout.VERTICAL);
        bar.setBackgroundColor(Color.BLACK);

        LinearLayout r1 = row();
        r1.addView(key("ESC", () -> sendKey(KeyEvent.KEYCODE_ESCAPE)));
        r1.addView(key("/", () -> writeText("/")));
        r1.addView(key("-", () -> writeText("-")));
        r1.addView(key("HOME", () -> sendKey(KeyEvent.KEYCODE_MOVE_HOME)));
        r1.addView(repeatKey("\u2191", () -> sendKey(KeyEvent.KEYCODE_DPAD_UP)));
        r1.addView(key("END", () -> sendKey(KeyEvent.KEYCODE_MOVE_END)));
        r1.addView(repeatKey("PGUP", () -> sendKey(KeyEvent.KEYCODE_PAGE_UP)));
        r1.addView(key("|", () -> writeText("|")));

        LinearLayout r2 = row();
        r2.addView(key("TAB", () -> sendKey(KeyEvent.KEYCODE_TAB)));
        ctrlButton = key("CTRL", () -> { ctrlOn = !ctrlOn; refreshToggles(); });
        r2.addView(ctrlButton);
        altButton = key("ALT", () -> { altOn = !altOn; refreshToggles(); });
        r2.addView(altButton);
        r2.addView(repeatKey("\u2190", () -> sendKey(KeyEvent.KEYCODE_DPAD_LEFT)));
        r2.addView(repeatKey("\u2193", () -> sendKey(KeyEvent.KEYCODE_DPAD_DOWN)));
        r2.addView(repeatKey("\u2192", () -> sendKey(KeyEvent.KEYCODE_DPAD_RIGHT)));
        r2.addView(repeatKey("PGDN", () -> sendKey(KeyEvent.KEYCODE_PAGE_DOWN)));
        r2.addView(key("~", () -> writeText("~")));

        bar.addView(r1);
        bar.addView(r2);
        return bar;
    }

    /** Starts the X server (process :x11); its screen appears above the terminal as soon as it is up. */
    void startX11() {
        try {
            Intent svc = new Intent(host, X11Service.class);
            if (Build.VERSION.SDK_INT >= 26) host.startForegroundService(svc); else host.startService(svc);
        } catch (Throwable t) {
            Log.e(TAG, "cannot start X11", t);
        }
    }

    private LinearLayout row() {
        LinearLayout l = new LinearLayout(host);
        l.setOrientation(LinearLayout.HORIZONTAL);
        return l;
    }

    private TextView key(String label, Runnable action) {
        TextView t = new TextView(host);
        t.setText(label);
        t.setTextColor(Color.WHITE);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        t.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        t.setGravity(Gravity.CENTER);
        t.setSingleLine(true);
        t.setBackground(keyBackground(false));
        t.setClickable(true);
        t.setFocusable(false);
        t.setOnClickListener(v -> action.run());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(44), 1f);
        lp.setMargins(dp(1), dp(1), dp(1), dp(1));
        t.setLayoutParams(lp);
        return t;
    }

    private final Handler repeatHandler = new Handler(Looper.getMainLooper());

    /** A key that repeats its action while held down (arrows, PGUP, PGDN). */
    private TextView repeatKey(String label, Runnable action) {
        TextView t = key(label, action);
        final Runnable[] loop = new Runnable[1];
        loop[0] = () -> {
            action.run();
            repeatHandler.postDelayed(loop[0], 60);
        };
        t.setOnClickListener(null);
        t.setClickable(true);
        t.setOnTouchListener((v, e) -> {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    v.setPressed(true);
                    action.run();
                    repeatHandler.postDelayed(loop[0], 400);
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    v.setPressed(false);
                    repeatHandler.removeCallbacks(loop[0]);
                    break;
                default:
                    break;
            }
            return true;
        });
        return t;
    }

    private StateListDrawable keyBackground(boolean active) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{android.R.attr.state_pressed}, new ColorDrawable(0xFF333333));
        s.addState(new int[]{}, new ColorDrawable(active ? 0xFFFFFFFF : 0xFF000000));
        return s;
    }

    private void refreshToggles() {
        ctrlButton.setBackground(keyBackground(ctrlOn));
        ctrlButton.setTextColor(ctrlOn ? Color.BLACK : Color.WHITE);
        altButton.setBackground(keyBackground(altOn));
        altButton.setTextColor(altOn ? Color.BLACK : Color.WHITE);
    }

    private void resetModifiers() {
        ctrlOn = false;
        altOn = false;
        if (ctrlButton != null) refreshToggles();
    }

    private void sendKey(int keyCode) {
        long now = SystemClock.uptimeMillis();
        terminalView.onKeyDown(keyCode, new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0));
        terminalView.onKeyUp(keyCode, new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0));
        resetModifiers();
    }

    private void writeText(String s) {
        TerminalSession cur = terminalView.getCurrentSession();
        if (cur != null) cur.write(s);
        resetModifiers();
    }

    // ------------------------------------------------------------------ helpers

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v,
                host.getResources().getDisplayMetrics());
    }

    private void showKeyboard() {
        InputMethodManager imm = (InputMethodManager) host.getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) imm.showSoftInput(terminalView, InputMethodManager.SHOW_IMPLICIT);
    }

    /** 12dp, rounded down to even: the same as Termux's initial size. */
    private int defaultFontPx() {
        int px = Math.round(dp(12));
        return (px % 2 == 1) ? px - 1 : px;
    }

    private int clampFont(int px) {
        return Math.max(MIN_FONT_PX, Math.min(maxFontPx, px));
    }

    private void changeFontSize(boolean increase) {
        fontSizePx = clampFont(fontSizePx + (increase ? 2 : -2));
        terminalView.setTextSize(fontSizePx);
        host.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt(PREF_FONT, fontSizePx).apply();
    }

    /** Requests the display mode with the highest refresh rate (same resolution) for smoother scrolling. */
    @SuppressWarnings("deprecation")
    private void requestHighRefreshRate() {
        if (Build.VERSION.SDK_INT < 23) return;
        try {
            Display d = host.getWindowManager().getDefaultDisplay();
            Display.Mode cur = d.getMode();
            Display.Mode best = cur;
            for (Display.Mode m : d.getSupportedModes()) {
                if (m.getPhysicalWidth() == cur.getPhysicalWidth()
                        && m.getPhysicalHeight() == cur.getPhysicalHeight()
                        && m.getRefreshRate() > best.getRefreshRate()) best = m;
            }
            if (best.getModeId() != cur.getModeId()) {
                WindowManager.LayoutParams lp = host.getWindow().getAttributes();
                lp.preferredDisplayModeId = best.getModeId();
                host.getWindow().setAttributes(lp);
            }
        } catch (Throwable ignored) { }
    }

    // ------------------------------------------------------------------ TerminalViewClient

    public float onScale(float scale) {
        if (scale < 0.9f || scale > 1.1f) {
            changeFontSize(scale > 1f);
            return 1.0f;
        }
        return scale;
    }

    public void onSingleTapUp(MotionEvent e) { terminalView.requestFocus(); showKeyboard(); }
    public boolean shouldBackButtonBeMappedToEscape() { return false; }
    public boolean shouldEnforceCharBasedInput() { return true; }
    public boolean shouldUseCtrlSpaceWorkaround() { return false; }
    public boolean isTerminalViewSelected() { return true; }
    public void copyModeChanged(boolean copyMode) { }
    public boolean onKeyDown(int keyCode, KeyEvent e, TerminalSession s) { return false; }
    public boolean onKeyUp(int keyCode, KeyEvent e) { return false; }
    public boolean onLongPress(MotionEvent event) { return false; }

    public boolean readControlKey() { return ctrlOn; }
    public boolean readAltKey() { return altOn; }
    public boolean readShiftKey() { return false; }
    public boolean readFnKey() { return false; }

    public boolean onCodePoint(int codePoint, boolean ctrlDown, TerminalSession s) {
        // Helper-key modifiers apply to a single keypress only.
        if (ctrlOn || altOn) terminalView.post(this::resetModifiers);
        return false;
    }

    public void onEmulatorSet() { }

    // ------------------------------------------------------------------ logging

    public void logError(String tag, String message) { Log.e(tag, message); }
    public void logWarn(String tag, String message) { Log.w(tag, message); }
    public void logInfo(String tag, String message) { Log.i(tag, message); }
    public void logDebug(String tag, String message) { Log.d(tag, message); }
    public void logVerbose(String tag, String message) { Log.v(tag, message); }
    public void logStackTraceWithMessage(String tag, String message, Exception e) { Log.e(tag, message, e); }
    public void logStackTrace(String tag, Exception e) { Log.e(tag, "error", e); }
}
