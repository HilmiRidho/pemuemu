#!/bin/sh
# Cross-build pemu with the Android NDK and put it where the APK expects it (app/src/main/jniLibs/arm64-v8a/libpemu.so).
# Needs ANDROID_NDK_HOME (or ANDROID_NDK_LATEST_HOME; ANDROID_NDK_HOME wins). Then: gradle assembleDebug
set -e
cd "$(dirname "$0")/.."
NDK=${ANDROID_NDK_HOME:-$ANDROID_NDK_LATEST_HOME}   # ANDROID_NDK_HOME wins so a pinned NDK is honoured (as in build-bash.sh)
[ -n "$NDK" ] || { echo "set ANDROID_NDK_HOME" >&2; exit 1; }
bin="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
CC="$bin/aarch64-linux-android24-clang" ARCH=aarch64 OUT=build-android SKIP_TESTS=1 ./build.sh
mkdir -p app/src/main/jniLibs/arm64-v8a
"$bin/llvm-strip" -o app/src/main/jniLibs/arm64-v8a/libpemu.so build-android/pemu
ls -l app/src/main/jniLibs/arm64-v8a/libpemu.so
