#!/bin/sh
# umount of a bind given on the command line (-b) by a child process must remove it for the whole session, as systemd does at shutdown.
# Also after an exec, and it must stay removed.  With many binds: each of them, and mount(2) must still have room.
# usage: tests/integration/bind_umount.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "bind_umount: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "bind_umount: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home" "$T/src"
for c in sh mount umount grep; do
    p=$(command -v $c); cp -L "$p" "$T/rf/bin/$c" || skip "cannot copy $c"
    for l in $(ldd "$p" 2>/dev/null | grep -o '/[^ )]*'); do mkdir -p "$T/rf$(dirname "$l")"; cp -L "$l" "$T/rf$l"; done
done
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 64M >/dev/null 2>&1 || skip "cannot build the image"
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T/src:/sdcard" -b "$T/src:/tmp/.X11-unix" /bin/sh -c '
for m in /sdcard /tmp/.X11-unix; do
    grep -q " $m " /proc/self/mountinfo || exit 11
    /bin/umount $m || exit 12
    ! grep -q " $m " /proc/self/mountinfo || exit 13
    /bin/sh -c "! grep -q \" $m \" /proc/self/mountinfo" || exit 14
done' 2>&1); st=$?
[ "$st" = 0 ] || { echo "bind_umount: FAILED (exit $st)"; echo "$out"; exit 1; }
# 40 binds: more than the 32 entries the shared table had
set --; i=1; while [ $i -le 40 ]; do set -- "$@" -b "$T/src:/b/$i"; i=$((i + 1)); done
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t "$@" /bin/sh -c '
i=1; while [ $i -le 40 ]; do
    /bin/umount /b/$i || exit 21
    ! grep -q " /b/$i " /proc/self/mountinfo || exit 22
    i=$((i + 1))
done
/bin/mount -t tmpfs tmpfs /tmp || exit 23
grep -q " /tmp " /proc/self/mountinfo || exit 24' 2>&1); st=$?
[ "$st" = 0 ] || { echo "bind_umount: FAILED with 40 binds (exit $st)"; echo "$out"; exit 1; }
echo "bind_umount: ok"
