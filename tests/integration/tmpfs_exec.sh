#!/bin/sh
# mount -t tmpfs before and after an execve (tests/guests/tmpfs_exec_guest.c).  Skips (exit 0) unless the host is x86_64 with a static gcc.
# usage: tests/integration/tmpfs_exec.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "tmpfs_exec: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "tmpfs_exec: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/dev" "$T/rf/proc" "$T/rf/sys" "$T/rf/tmp" "$T/rf/mnt" "$T/rf/etc" "$T/tmp"
gcc -O1 -w -static -o "$T/rf/bin/g" tests/guests/tmpfs_exec_guest.c 2>/dev/null || skip "cannot build a static guest"
export PEMU_ROOTFS_DIR="$T/roots" PEMU_TMPDIR="$T/tmp"
tar -C "$T/rf" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . && "$B/pemu" install t1 "$T/rf.tar" --size 32 > "$T/inst.out" 2>&1 || { echo "tmpfs_exec: cannot make the image rootfs"; cat "$T/inst.out"; exit 1; }
out=$(timeout 60 "$B/pemu" login t1 -- /bin/g 2>&1)
[ "$out" = ok ] || { echo "tmpfs_exec: FAILED: $out"; exit 1; }
echo "tmpfs_exec: ok"
