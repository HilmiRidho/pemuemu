# pemuemu Android app

A terminal that only runs `pemu` (helper keys at the bottom). Code: `app/` (Java, Termux terminal-view, Apache-2.0).

## Build

- **CI:** push, then Actions → *build-deb* → artifact `apk-android-arm64`; `v*` tags attach it to the Release. The `apk` job packs the `android` job's binary (NDK, arm64-v8a, API 24) as `libpemu.so`.
- **Local** (Gradle 8.9+, JDK 17, SDK 34):

      export ANDROID_NDK_HOME=/path/to/ndk
      app/build-native.sh
      gradle assembleRelease     # app/build/outputs/apk/release/app-release.apk

The APK is signed with the public debug key `app/pemuemu.keystore`; replace it for a real release.

## X11 and GPU

    x11                  # X server
    virgl                # optional GPU server; `virgl stop` stops it
    pemu login debian
    apt install xterm mesa-utils && glxinfo -B    # in the guest

- It is one app and one window: the terminal fills it, and `x11` draws the X screen on top of it. The X screen is transparent outside the X windows, so the terminal shows through and windows (and a window manager) float above it. A touch on a window goes to X11, a touch anywhere else goes to the terminal. Back toggles the keyboard for X11 as before. The on-screen keyboard never resizes the X screen: the window is resized for the keyboard (`adjustResize`, so it works on every Android version) but the X screen's frame keeps its full height, the picture keeps its size, scale and position, and the keyboard just covers its bottom. The terminal pane reflows with the window, so it ends above the keyboard.
- Start both **before** `pemu login`. `DISPLAY=:0` and the sockets are set up automatically.
- With virgl the guest uses Mesa `virpipe` (`GALLIUM_DRIVER=virpipe`, `MESA_GL_VERSION_OVERRIDE=4.0`; your own `-e` wins), otherwise software rendering. Nothing shows without X11.
- Server log: `~/.pemu/virgl/log`.

## Sound (PulseAudio)

    pulse                # start before `pemu login`; `pulse stop` stops it
    pemu login debian
    apt install pulseaudio-utils && pactl info    # in the guest

- The server also stops when the terminal session ends (Exit, `exit`) or the app dies.
- The server listens on a Unix socket, not on a TCP port. Its directory (`~/.pemu/pulse/sock`) appears in the guest as `/tmp/.pulse-server`, and `PULSE_SERVER=unix:/tmp/.pulse-server/native` is set automatically. Playback only.
- No password: the socket is inside the app's private directory, which other apps cannot reach.
- Server log: `~/.pemu/pulse/log`. Build: `app/build-pulse.sh`.
- Build: `app/build-virgl.sh` (needs `meson`, `ninja`). Source is `third_party/virglrenderer` if present (reproducible), else the `main` branch of github.com/Container-On-Android/virglrenderer. Variables: `VIRGL_SRC`, `VIRGL_REF` (pin), `EPOXY_REF`, `ANDROID_API` (24).
