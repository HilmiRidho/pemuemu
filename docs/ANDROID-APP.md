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

- It is one app and one window: the terminal fills it until you run `x11`, then X11 appears on top, a drag handle in the middle (resizes both; the X screen takes the new size when you let go, the position is remembered), terminal at the bottom. Tapping the bottom part types into the terminal; Back toggles the keyboard as before. With the soft keyboard open the window shrinks and both parts shrink with it.
- Start both **before** `pemu login`. `DISPLAY=:0` and the sockets are set up automatically.
- With virgl the guest uses Mesa `virpipe` (`GALLIUM_DRIVER=virpipe`, `MESA_GL_VERSION_OVERRIDE=4.0`; your own `-e` wins), otherwise software rendering. Nothing shows without X11.
- Server log: `~/.pemu/virgl/log`.
- Build: `app/build-virgl.sh` (needs `meson`, `ninja`). Source is `third_party/virglrenderer` if present (reproducible), else the `main` branch of github.com/Container-On-Android/virglrenderer. Variables: `VIRGL_SRC`, `VIRGL_REF` (pin), `EPOXY_REF`, `ANDROID_API` (24).
