#!/bin/sh
# Cross-build virglrenderer's vtest server (virgl_test_server) with the Android NDK and put it where the APK expects it:
#   app/src/main/jniLibs/arm64-v8a/libvirgl_test_server.so
# It is an executable named .so, like libpemu.so and libbash.so (Android only extracts and execs files from the native lib folder).
# libepoxy (EGL only) and libvirglrenderer are linked in statically, so this one file is all the app needs; the GL/EGL
# libraries of the phone are opened at run time (libepoxy dlopen()s libEGL.so / libGLESv2.so).
#
# Usage: app/build-virgl.sh
# Needs: ANDROID_NDK_HOME (or ANDROID_NDK_LATEST_HOME), meson, ninja, python3, git (git only when a source is not given).
# Environment (all optional):
#   VIRGL_SRC    virglrenderer source tree (default: third_party/virglrenderer if present, else a shallow clone of VIRGL_REF)
#   VIRGL_REF    branch or tag to clone (default: main = NOT reproducible; give a tag to pin it. A bare commit id cannot be used: it is cloned with --branch)
#   VIRGL_URL    where to clone it from (default: github.com/Container-On-Android/virglrenderer, a third-party Android fork;
#                upstream is gitlab.freedesktop.org/virgl/virglrenderer)
#   EPOXY_SRC    libepoxy source tree (default: shallow clone of EPOXY_REF)
#   EPOXY_REF    libepoxy branch, tag or commit id (default: the commit of 1.5.10)
#   ANDROID_API  API level to compile for (default: 24 = minSdk of the app)
set -e
cd "$(dirname "$0")/.."
ROOT=$PWD
NDK=${ANDROID_NDK_HOME:-$ANDROID_NDK_LATEST_HOME}
[ -n "$NDK" ] || { echo "set ANDROID_NDK_HOME" >&2; exit 1; }
for t in meson ninja python3; do command -v "$t" >/dev/null || { echo "$t not found" >&2; exit 1; }; done
API=${ANDROID_API:-24}
VIRGL_REF=${VIRGL_REF:-main}
VIRGL_URL=${VIRGL_URL:-https://github.com/Container-On-Android/virglrenderer.git}
EPOXY_REF=${EPOXY_REF:-c84bc9459357a40e46e2fec0408d04fbdde2c973}   # the commit of libepoxy 1.5.10 (the tag is an annotated one)
EPOXY_URL=${EPOXY_URL:-https://github.com/anholt/libepoxy.git}
bin="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
W=$ROOT/build-virgl
PREFIX=$W/prefix

clone() {   # clone URL REF DIR; REF is a branch, a tag or a full 40-digit commit id
    [ -d "$3/.git" ] && return 0
    rm -rf "$3"
    if printf %s "$2" | grep -Eq '^[0-9a-f]{40}$'; then
        # a commit id is fetched by itself: `git clone --branch` on an annotated tag prints "refs/tags/X is not a commit!"
        git init -q "$3" && git -C "$3" remote add origin "$1" &&
        git -C "$3" -c advice.detachedHead=false fetch -q --depth 1 origin "$2" &&
        git -C "$3" -c advice.detachedHead=false checkout -q FETCH_HEAD
    else
        git clone -q --depth 1 --branch "$2" "$1" "$3"
    fi
}
mkdir -p "$W"
# the copy kept in the repo (third_party/virglrenderer) is used when it is there; else upstream is cloned
if [ -z "$VIRGL_SRC" ] && [ -f "$ROOT/third_party/virglrenderer/meson.build" ]; then VIRGL_SRC=$ROOT/third_party/virglrenderer; fi
[ -n "$VIRGL_SRC" ] || { VIRGL_SRC=$W/src/virglrenderer; clone "$VIRGL_URL" "$VIRGL_REF" "$VIRGL_SRC"; }
[ -n "$EPOXY_SRC" ] || { EPOXY_SRC=$W/src/libepoxy; clone "$EPOXY_URL" "$EPOXY_REF" "$EPOXY_SRC"; }
[ -f "$VIRGL_SRC/meson.build" ] || { echo "no meson.build in VIRGL_SRC=$VIRGL_SRC" >&2; exit 1; }
[ -f "$EPOXY_SRC/meson.build" ] || { echo "no meson.build in EPOXY_SRC=$EPOXY_SRC" >&2; exit 1; }

# the Meson cross file (written here, so no path of one machine is baked in)
cat > "$W/cross.txt" <<CROSS_EOF
[binaries]
c = '$bin/aarch64-linux-android$API-clang'
cpp = '$bin/aarch64-linux-android$API-clang++'
ar = '$bin/llvm-ar'
ranlib = '$bin/llvm-ranlib'
strip = '$bin/llvm-strip'
pkg-config = 'pkg-config'

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'

[properties]
needs_exe_wrapper = true
# only the libraries built below are found through pkg-config, never those of this machine
pkg_config_libdir = '$PREFIX/lib/pkgconfig'

[built-in options]
c_link_args = ['-Wl,-z,max-page-size=16384']
CROSS_EOF

rm -rf "$W/epoxy-b" "$W/virgl-b" "$PREFIX"

# 1. libepoxy: static, EGL only (no GLX, no X11), the GL entry points are looked up in the phone's libEGL / libGLESv2
meson setup "$W/epoxy-b" "$EPOXY_SRC" --cross-file "$W/cross.txt" --prefix "$PREFIX" --libdir lib \
    --buildtype release -Ddefault_library=static -Degl=yes -Dglx=no -Dx11=false -Dtests=false
ninja -C "$W/epoxy-b" install

# 2. virglrenderer: static, EGL (no GBM / DRM: they do not exist for an app), GLES on the host side, no Venus / video / tests.
#    check-gl-errors=false: a GL error of the phone's driver must not end the server.
meson setup "$W/virgl-b" "$VIRGL_SRC" --cross-file "$W/cross.txt" --prefix "$PREFIX" --libdir lib \
    --buildtype release -Ddefault_library=static -Dplatforms=egl -Dvenus=false -Dvideo=false -Dtests=false \
    -Dtracing=none -Dcheck-gl-errors=false
ninja -C "$W/virgl-b"

mkdir -p app/src/main/jniLibs/arm64-v8a
"$bin/llvm-strip" -o app/src/main/jniLibs/arm64-v8a/libvirgl_test_server.so "$W/virgl-b/vtest/virgl_test_server"
ls -l app/src/main/jniLibs/arm64-v8a/libvirgl_test_server.so
