#!/bin/sh
# What systemd as PID 1 needs (tests/guests/pid1_guest.c, in an image rootfs): O_PATH reopen through /proc/self/fd, FIFOs of the image, epoll on mountinfo, execve of
# /proc/self/fd/N, tmpfs magic in statfs, listed pseudo mounts, and the guest's own cgroup2 (PEMU_FAKE_CGROUP=1).  Skips (exit 0) unless the host is x86_64 with a static gcc.
# usage: tests/integration/pid1.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd); S=$(pwd)
skip() { echo "pid1: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "pid1: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "pid1: x86_64 host required, skipping"; exit 0; }   # an arch skip is never a failure, whatever PEMU_REQUIRE_TESTS says
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/pid1_guest.c 2>/dev/null || skip "cannot build a static guest"
echo 'int main(void) { return 0; }' > "$T/t.c"; gcc -O1 -w -static -o "$T/true" "$T/t.c" 2>/dev/null || skip "cannot build a static guest"
export PEMU_ROOTFS_DIR="$T/roots" PEMU_TMPDIR="$T/tmp"; mkdir -p "$PEMU_TMPDIR" "$T/rf/bin" "$T/rf/usr/bin" "$T/rf/etc" "$T/rf/run" "$T/rf/mnt" "$T/rf/dev" "$T/rf/sys" "$T/rf/proc" "$T/rf/tmp"
cp "$T/g" "$T/rf/bin/g"; echo pid1 > "$T/rf/etc/hostname"; cp "$T/true" "$T/rf/usr/bin/true"; chmod 0755 "$T/rf/bin/g" "$T/rf/usr/bin/true"
tar -C "$T/rf" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . && "$B/pemu" install p1 "$T/rf.tar" --size 32 > "$T/inst.out" 2>&1 || { echo "pid1: cannot make the image rootfs"; cat "$T/inst.out"; exit 1; }
PEMU_FAKE_CGROUP=1 timeout 60 "$B/pemu" login p1 -- /bin/g > "$T/out" 2>&1
grep -v ': ok$' "$T/out" > "$T/bad"
if [ -s "$T/bad" ] || [ "$(grep -c ': ok$' "$T/out")" -lt 19 ]; then echo "pid1: FAILED"; sed 's/^/    /' "$T/out"; exit 1; fi
echo "pid1: ok"
