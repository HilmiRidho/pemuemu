#!/bin/sh
# Loop devices as block devices and their partitions (src/proot/loopdev.inc.h): a backing file in the image and one on the host (-b).
# Needs a C compiler that can link statically.  usage: tests/integration/looppart.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "looppart: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "looppart: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "looppart: x86_64 host required, skipping"; exit 0; }   # an arch skip is never a failure
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/bin" "$rf/etc" "$rf/tmp" "$rf/mnt" "$T/host"
gcc -O1 -static -o "$rf/bin/guest" tests/guests/looppart_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$rf" -cf "$T/rf.tar" .
TMPDIR=$T PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lp "$T/rf.tar" --size 64 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "looppart: FAILED, install"; exit 1; }
TMPDIR=$T PEMU_TMPDIR=$T PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lp -b "$T/host:/mnt" -w / /bin/guest /tmp/disk.img /mnt/disk.img > "$T/out" 2>&1 || { cat "$T/out"; echo "looppart: FAILED"; exit 1; }
echo "looppart: ok"
