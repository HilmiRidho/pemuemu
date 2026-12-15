# pemuemu Android app

An Android terminal that only runs `pemu` (black background, white text, helper keys at the bottom).
The app code is in `app/` (Java, terminal-view from Termux, Apache-2.0).

## Build the APK

**GitHub Actions (no PC needed):** push to the repo, then *Actions* tab -> *build-deb* -> artifact `apk-android-arm64`
(`pemu_<version>_android_arm64.apk`). On `v*` tags the APK is also attached to the Release.
The `apk` job uses the pemu binary produced by the `android` job (NDK, arm64-v8a, API 24) as `libpemu.so`.

**Local:**

    export ANDROID_NDK_HOME=/path/to/ndk
    app/build-native.sh        # build pemu -> app/src/main/jniLibs/arm64-v8a/libpemu.so
    gradle assembleRelease     # Gradle 8.9+, JDK 17, Android SDK 34 (output: app/build/outputs/apk/release/app-release.apk)

## GPU for the guest (virgl)

The APK ships the vtest server from virglrenderer (`libvirgl_test_server.so`, built by `app/build-virgl.sh`; in CI the *Build virgl server* step).
That server renders with the phone's GPU through EGL/GLES; the guest (x86_64) uses Mesa's `virpipe` driver. `pemu` itself is unchanged.

    x11                          # X server (screen)
    virgl                        # virgl server; `virgl stop` to stop it
    pemu login debian            # the socket appears as /tmp/.virgl_test, GALLIUM_DRIVER=virpipe is set automatically
    apt install mesa-utils && glxinfo -B     # in the guest: "virgl" / "virpipe" in OpenGL renderer

- Run `virgl` before `pemu login`; if the server is not running, the guest uses software rendering as usual.
- `MESA_GL_VERSION_OVERRIDE=4.0` is also set; an `-e` option you pass yourself wins.
- Server log: `~/.pemu/virgl/log`.
- virglrenderer source: the `third_party/virglrenderer` folder if present (recommended, so the build is exactly reproducible); otherwise it is cloned from the fork github.com/Container-On-Android/virglrenderer (branch main). Build variables: `VIRGL_SRC` (your own source tree), `VIRGL_REF` (tag/branch; set it to a tag/commit to pin it), `EPOXY_REF`, `ANDROID_API` (default 24). Requires `meson` and `ninja`.

## Notes
- The APK is signed with `app/pemuemu.keystore` (a public debug key in the repo; replace it for a real release).
