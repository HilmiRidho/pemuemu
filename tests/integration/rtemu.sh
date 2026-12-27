#!/bin/sh
# what rtkit and low-memory-monitor need on a host that refuses it (src/proot/rtemu.inc.h).  The host must refuse real-time scheduling,
# so run as an unprivileged user.
# usage: tests/integration/rtemu.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "rtemu: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "rtemu: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/home"
gcc -O1 -static -pthread -o "$T/rf/bin/g" tests/guests/rtemu_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 32M >/dev/null 2>&1 || skip "cannot build the image"
for avail in 0 90; do
    out=$(HOME="$T/home" PEMU_FAKE_PROC=1 timeout 60 "$B/pemu" login t -e PEMU_PSI_AVAIL=$avail /bin/g 2>&1); st=$?
    [ "$st" = 0 ] || { echo "rtemu: FAILED (available=$avail%, exit $st)"; echo "$out"; exit 1; }
done
echo "rtemu: ok"
