#!/bin/sh
# FUSE (src/proot/fuse.inc.h): a guest that is a FUSE server (forked child: opens /dev/fuse, mounts, serves with the real protocol) and its own client
# (parent, forked BEFORE the mount, like the AppImage runtime).  Checks mount, INIT, LOOKUP, READDIR, READLINK, OPEN/READ, mmap, execve from the mount,
# laziness (what nobody touched is never asked of the server), a server that never answers (ETIMEDOUT), /dev/fuse slots freed by close / followed through dup and fcntl(F_DUPFD), umount and that no cache is left in TMPDIR.  Needs gcc or clang.  usage: tests/integration/fuse.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "fuse: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "fuse: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "fuse: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CC="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CC=gcc
else skip "no clang/lld and no gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/etc" "$rf/tmp" "$rf/bin"
$CC -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -fno-pic -no-pie -o "$rf/bin/guest" tests/guests/fuse_guest.c 2>/dev/null || { echo "fuse: FAILED, compile"; exit 1; }
printf 'welcome\n' > "$rf/etc/motd"
tar -C "$rf" -cf "$T/rf.tar" . || { echo "fuse: FAILED, tar"; exit 1; }
TMPDIR=$T PEMU_ROOTFS_DIR=$T/img "$B/pemu" install fuse "$T/rf.tar" --size 32 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "fuse: FAILED, install"; exit 1; }
PEMU_FUSE_CACHE_MAX=400k PEMU_FUSE_EVICT_GRACE=0 PEMU_FUSE_TIMEOUT=2 PEMU_FAKE_PROC=1 TMPDIR=$T PEMU_TMPDIR=$T PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login fuse -w / /bin/guest > "$T/out" 2>&1 || true
if grep -q 'fuse: FAILED' "$T/out" || ! grep -q 'fuse: all ok' "$T/out"; then cat "$T/out"; echo "fuse: FAILED"; exit 1; fi
if ls -A "$T" | grep -q '^\.pemu-fuse'; then echo "fuse: FAILED, a cache directory was left in TMPDIR"; ls -A "$T"; exit 1; fi
echo "fuse: ok ($(grep -c ': ok' "$T/out") checks)"
