package com.pemuemu.app;

import com.termux.x11.LorieApp;

/** Tells the X screen's Activity what to show below the X screen: the terminal. */
public class PemuApp extends LorieApp {
    @Override
    public void onCreate() {
        super.onCreate();
        LorieApp.bottomPane = TerminalPane::new;
    }
}
