#!/bin/sh
# Cross-build GNU bash (with ncurses) with the Android NDK and put it where the APK expects it:
#   app/src/main/jniLibs/arm64-v8a/libbash.so      the shell
#   app/src/main/assets/terminfo/                  the terminfo database (Android has none; the app unpacks it and sets TERMINFO)
# Usage: app/build-bash.sh [bash-5.3.tar.gz [ncurses-6.6.tar.gz]]   (downloaded from ftp.gnu.org when not given)
# Needs ANDROID_NDK_HOME (or ANDROID_NDK_LATEST_HOME; ANDROID_NDK_HOME wins so a pinned NDK is honoured), a host gcc and make. Then: gradle assembleDebug
set -e
cd "$(dirname "$0")/.."
ROOT=$PWD
BASH_VER=5.3
NC_VER=6.6
NDK=${ANDROID_NDK_HOME:-$ANDROID_NDK_LATEST_HOME}
[ -n "$NDK" ] || { echo "set ANDROID_NDK_HOME" >&2; exit 1; }
bin="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
W=$ROOT/build-bash
mkdir -p "$W"

bash_tar=${1:-$W/bash-$BASH_VER.tar.gz}
nc_tar=${2:-$W/ncurses-$NC_VER.tar.gz}
[ -f "$bash_tar" ] || curl -fL -o "$bash_tar" "https://ftp.gnu.org/gnu/bash/bash-$BASH_VER.tar.gz"
[ -f "$nc_tar" ] || curl -fL -o "$nc_tar" "https://ftp.gnu.org/gnu/ncurses/ncurses-$NC_VER.tar.gz"

rm -rf "$W/nc-host" "$W/nc-android" "$W/src" "$W/prefix-host" "$W/prefix-android"
for d in nc-host nc-android src; do mkdir -p "$W/$d"; done
tar -xzf "$nc_tar" -C "$W/nc-host" --strip-components=1
tar -xzf "$nc_tar" -C "$W/nc-android" --strip-components=1
tar -xzf "$bash_tar" -C "$W/src" --strip-components=1

NC_OPTS="--without-shared --with-normal --without-ada --without-cxx --without-cxx-binding --without-manpages --without-tests --without-debug --disable-stripping --disable-widec"

# 1. ncurses for this machine: only for its `tic`, which compiles the terminfo database
(cd "$W/nc-host" && ./configure --prefix="$W/prefix-host" $NC_OPTS && make -j"$(nproc)" && make install)

# 2. ncurses for Android (static library; bash links it for tgetent and friends)
export CC="$bin/aarch64-linux-android24-clang" AR="$bin/llvm-ar" RANLIB="$bin/llvm-ranlib" STRIP="$bin/llvm-strip"
export CC_FOR_BUILD=gcc BUILD_CC=gcc
(cd "$W/nc-android" && ./configure --host=aarch64-linux-android --build="$(gcc -dumpmachine)" --prefix="$W/prefix-android" \
   --with-build-cc=gcc --without-progs $NC_OPTS \
 && make -j"$(nproc)" && make install.libs install.includes)

# 3. bash, linked with that ncurses
# the bash_cv_* values are what configure cannot test when cross-compiling (same answers as Termux's bash package)
cd "$W/src"
# bionic declares mblen() only from a higher API level than 24, and bash's locale.c calls it (clang rejects undeclared functions):
# provide it from mbrtowc, which bionic has
cat > "$W/mblen-compat.h" <<'MBLEN_EOF'
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
static inline int bash_compat_mblen(const char *s, size_t n)
{
  mbstate_t st;
  size_t r;
  if (s == NULL) return 0;
  if (n == 0) return -1;
  memset(&st, 0, sizeof st);
  r = mbrtowc(NULL, s, n, &st);
  if (r == (size_t)-1 || r == (size_t)-2) return -1;
  return (int)r;
}
#define mblen bash_compat_mblen
MBLEN_EOF
# NB: the -include of the compat header (it pulls in string.h) must NOT be in CFLAGS while configure runs: autoconf 2.72 checks that
# `(void) strchr;` FAILS to compile (to learn how the compiler reports undeclared functions), and with string.h force-included it
# compiles, giving "cannot detect ... report undeclared builtins". So it is only added at make time, below.
CFLAGS="-O2" CPPFLAGS="-I$W/prefix-android/include" LDFLAGS="-L$W/prefix-android/lib" ./configure \
  --host=aarch64-linux-android --build="$(gcc -dumpmachine)" \
  --without-bash-malloc --with-curses --disable-nls --disable-rpath --enable-multibyte --disable-progcomp \
  ac_cv_header_grp_h=no bash_cv_termcap_lib=libncurses \
  bash_cv_job_control_missing=present bash_cv_sys_siglist=yes bash_cv_func_sigsetjmp=present \
  bash_cv_unusable_rtsigs=no bash_cv_dev_fd=whacky bash_cv_getcwd_malloc=yes
# -w: bash is third-party code; its (harmless) warnings were hundreds of lines of CI log
make -j"$(nproc)" CFLAGS="-O2 -w -include $W/mblen-compat.h"

cd "$ROOT"
mkdir -p app/src/main/jniLibs/arm64-v8a
"$STRIP" -o app/src/main/jniLibs/arm64-v8a/libbash.so "$W/src/bash"
ls -l app/src/main/jniLibs/arm64-v8a/libbash.so

# 4. the terminfo entries the terminal needs, compiled by the tic of step 1
rm -rf app/src/main/assets/terminfo
mkdir -p app/src/main/assets/terminfo
"$W/prefix-host/bin/tic" -x -e xterm-256color,xterm,xterm-color,screen-256color,linux,vt100,dumb \
  -o app/src/main/assets/terminfo "$W/nc-host/misc/terminfo.src"
find app/src/main/assets/terminfo -type f
