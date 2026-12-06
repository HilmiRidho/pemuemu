#!/bin/sh
# flock, POSIX record locks and OFD locks on files of an image rootfs (src/proot/image_lock.inc.h): they exclude, between processes and between sessions of an
# image, and are released as the kernel releases them.  The guest (tests/guests/lock_guest.c) runs natively first, so every expectation is Linux's own.
# x86_64 guest under pemu, x86_64 host, plain gcc + static libc.  usage: tests/integration/locks.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "locks: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "locks: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "locks: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/lg" tests/guests/lock_guest.c 2>/dev/null || skip "cannot build a static guest"
rc=0
fail() { echo "locks: $1"; rc=1; }
mkdir -p "$T/native" "$T/rf/bin" "$T/rf/data" "$T/rf/tmp"; cp "$T/lg" "$T/rf/bin/lock_guest"
out=$(timeout 120 "$T/lg" "$T/native" 2>&1); echo "$out" | grep -q '^lock_guest: all ok$' || { echo "$out"; fail "the NATIVE run failed: the expectations are wrong, or the host cannot lock in $T"; }

tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
P="$B/pemu"
"$P" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
out=$(timeout 180 "$P" login demo /bin/lock_guest /data 2>&1); echo "$out" | grep -q '^lock_guest: all ok$' || { echo "$out"; fail "in the image"; }

# two sessions of one image
mkfifo "$T/in"
"$P" login demo /bin/lock_guest hold /data < "$T/in" > "$T/hold.out" 2>&1 & hp=$!
exec 8> "$T/in"
n=0; while [ $n -lt 100 ] && ! grep -q held "$T/hold.out"; do sleep 0.1; n=$((n+1)); done
grep -q held "$T/hold.out" || { cat "$T/hold.out"; fail "the first session did not get its locks"; }
out=$(timeout 60 "$P" login demo /bin/lock_guest probe /data 2>&1); [ "$out" = "flock busy, record busy" ] || fail "second session while the first holds: $out"
exec 8>&-; wait $hp || fail "the holding session failed"
out=$(timeout 60 "$P" login demo /bin/lock_guest probe /data 2>&1); [ "$out" = "flock free, record free" ] || fail "after the first session ended: $out"
[ -e "$T/rootfs/.demo.run/.pemu-lk" ] && fail "the lock files stayed after the last session"

if command -v e2fsck >/dev/null 2>&1; then
    e2fsck -fn "$T/rootfs/demo.img" >"$T/fsck.out" 2>&1 || { cat "$T/fsck.out"; fail "e2fsck found errors in demo.img"; }
fi
[ $rc = 0 ] && echo "locks: ok"
exit $rc
