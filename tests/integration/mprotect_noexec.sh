#!/usr/bin/env bash
# mprotect(PROT_EXEC) of a mapped image file when the image lives on a noexec file system (Wine: "noexec filesystem?").  Needs root (to mount a
# noexec tmpfs), x86_64 and a static libc; otherwise it skips.  usage: tests/integration/mprotect_noexec.sh [BUILD_DIR]
set -u
cd "$(dirname "$0")/../.."
B=${1:-build}; CC=${CC:-gcc}
[ "$(uname -m)" = x86_64 ] || { echo "mprotect_noexec: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'umount "$T/nx" 2>/dev/null; rm -rf "$T"' EXIT
mkdir "$T/root" "$T/nx"
$CC -O1 -static -o "$T/root/g" tests/guests/mprotect_noexec_guest.c 2>/dev/null || { echo "mprotect_noexec: no static libc, skipping"; exit 0; }
mount -t tmpfs -o noexec none "$T/nx" 2>/dev/null || { echo "mprotect_noexec: cannot mount noexec, skipping"; exit 0; }
tar -C "$T/root" -cf "$T/r.tar" .
PEMU_ROOTFS_DIR="$T/nx" "$B/pemu" install x "$T/r.tar" 64M >/dev/null 2>&1 || { echo "mprotect_noexec: install: FAILED"; exit 1; }
out=$(PEMU_ROOTFS_DIR="$T/nx" "$B/pemu" login x -- /g 2>&1)
[ "$out" = "mprotect_noexec: ok" ] && { echo "mprotect_noexec: ok"; exit 0; }
echo "$out"; echo "mprotect_noexec: FAILED"; exit 1
