# x11/lorie: trimmed Termux:X11

The X server and screen of [Termux:X11](https://github.com/termux/termux-x11) (commit `cde380c2abae`, GPL-3.0), run in its own process (`X11Service` → `PemuX11Starter`).

- **Kept:** the native code (unchanged except one freeform-window JNI block in `activity.cpp`), `LorieView`, input handling with upstream defaults (native resolution, direct touch, linear filtering, clipboard sync, Back toggles keyboard; MIT-SHM with pemu guests through `lorie/shm/pemu_shm.c`), and rewritten, smaller `MainActivity`, `LorieApp`, `CmdEntryPoint`.
- **Dropped:** preferences, extra keys, accessibility, DeX, PiP, multi-display and screen options, notifications, `shell-loader`, `lorie-app`, AppCompat, Kotlin, non-arm64 ABIs.
- **Third-party sources:** not copied; `./fetch-deps.sh` checks out upstream's pinned commits into `lorie/src/main/cpp/` (CI does this).
- **Testing:** when written, the Java side was only syntax-checked. Build with `x11/fetch-deps.sh && gradle assembleRelease` and try `xterm &`, touch and Back on a device.
- `com.termux.view` comes from Termux's terminal-view (Apache-2.0); `onFling` uses `postOnAnimation()`, adapted to terminal-emulator v0.118.0.
- **Layout:** `MainActivity` is the launcher of the app: the host app's pane (`BottomPane`, set by `LorieApp.bottomPane`; pemuemu: its terminal) fills the window and the X screen is drawn above it. The server publishes its mapped top-level windows in the shared state (`lorie_shared_server_state.windows`); the renderer draws only inside them (alpha 0 elsewhere), and `LorieView.isXWindowAt()` sends touches outside them to the pane below. Needs the surface above the window (`setZOrderOnTop`) and an EGL config with alpha.
