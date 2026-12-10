# x11/lorie: Termux:X11, only the essence

A trimmed copy of [Termux:X11](https://github.com/termux/termux-x11) (commit `cde380c2abae`, GPL-3.0): the X server
("lorie", native) and the Activity that shows its screen. pemuemu starts the server in its own process
(`X11Service` -> `PemuX11Starter`), so everything that made Termux:X11 a standalone app is gone.

## Kept
- All of the native side, unchanged (`src/main/cpp`: lorie, xserver patches, CMake recipes), except one JNI block
  for the freeform-window launch hack in `activity.cpp`.
- `LorieView` (the surface, soft keyboard / IME, clipboard) and the touch / mouse / stylus / keyboard handling
  (`input/`), with the settings that upstream reads from its preferences fixed to its defaults: native
  resolution, direct touch input (upstream's "Touch" mode; a hardware touchpad still moves a pointer), linear
  filtering, clipboard sync on, Back toggles the keyboard. The X server starts without MIT-SHM
  (`-extension MIT-SHM`, see `X11Service`).
- `MainActivity` (rewritten, 1364 -> 309 lines): connect to the server, hand over the Surface, watchdog for a
  stalled server, "Not connected" screen. `LorieApp` and `CmdEntryPoint` (rewritten, 212 -> 51 and 215 -> 84):
  the "server is ready" broadcast only.

## Dropped
- Preferences screen and everything generated from it (`androidx.preference`, `Prefs`, `preferences.xml`, 14 string arrays).
- Extra-keys bar, its ViewPager and config; mouse-helper and stylus buttons.
- Accessibility `KeyInterceptor`, Samsung DeX hooks, picture-in-picture, multi-display / tagged activities,
  fullscreen / orientation / cutout / screen-idle options, notification and its user actions.
- `shell-loader` (app_process launcher, companion package) and its hidden-API stub module, `lorie-app`,
  Gradle wrapper, signing keys, launcher icons, screenshots, upstream CI.
- AppCompat, Kotlin stdlib and lifecycle: the library needs only `androidx.core` and `androidx.annotation`.
- Native ABIs other than arm64-v8a are not built (pemu is aarch64 only).

## Third-party sources
Upstream pins xserver, pixman, libx11 ... as git submodules and its patches apply to those exact commits.
They are not copied here. `./fetch-deps.sh` reads the pins from Termux:X11 at the commit above and checks every
repository out into `lorie/src/main/cpp/` (git-ignored). CI runs it before `gradle assembleRelease`.

## Not built or run yet
The Java side could only be checked for syntax here (no Android SDK / NDK in that environment). Build it once
(`x11/fetch-deps.sh && gradle assembleRelease`) and try: start X11, `xterm &` in a rootfs, touch, Back key.
