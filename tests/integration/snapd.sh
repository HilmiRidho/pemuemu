#!/bin/sh
# snapd's kernel side (src/proot/loopdev.inc.h, squashfs.inc.h): /dev/loop-control + loop device + `mount -t squashfs` of a .snap kept in the image, tmpfs, propagation
# and pseudo file systems accepted, /proc/mounts / mountinfo / filesystems, umount with autoclear, and that no directory is left in TMPDIR.
# Needs gcc or clang and python3.  usage: tests/integration/snapd.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "snapd: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "snapd: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "snapd: x86_64 host required, skipping"; exit 0; }
command -v python3 >/dev/null || skip "no python3"
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CC="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CC=gcc
else skip "no clang/lld and no gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/etc" "$rf/tmp" "$rf/bin" "$rf/var/lib/snapd/snaps"
$CC -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -fno-pic -no-pie -o "$rf/bin/guest" tests/guests/snapd_guest.c 2>/dev/null || { echo "snapd: FAILED, compile"; exit 1; }
printf 'welcome\n' > "$rf/etc/motd"
for c in xz; do python3 tests/guests/mksquashfs_min.py "$rf/var/lib/snapd/snaps/demo_1.snap" --comp $c --bs 4096 > /dev/null; done
tar -C "$rf" -cf "$T/rf.tar" . || { echo "snapd: FAILED, tar"; exit 1; }
TMPDIR=$T PEMU_ROOTFS_DIR=$T/img "$B/pemu" install snapd "$T/rf.tar" --size 64 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "snapd: FAILED, install"; exit 1; }
TMPDIR=$T PEMU_TMPDIR=$T PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login snapd -w / /bin/guest > "$T/out" 2>&1 || true
if grep -q 'snapd: .*FAILED' "$T/out" || ! grep -q 'snapd: all ok' "$T/out"; then cat "$T/out"; echo "snapd: FAILED"; exit 1; fi
if ls -A "$T" | grep -q '^\.pemu-fuse'; then echo "snapd: FAILED, a cache directory was left in TMPDIR"; ls -A "$T"; exit 1; fi
echo "snapd: ok ($(grep -c ': ok' "$T/out") checks)"
