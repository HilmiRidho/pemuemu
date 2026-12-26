#!/bin/sh
# The same program as number 1 of a real PID namespace (the host kernel) and of pemu's: the two outputs must be identical.
# Needs x86_64 and the right to `unshare -pf --mount-proc` (root), else skipped even with PEMU_REQUIRE_TESTS.  usage: tests/integration/pidns_diff.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "pidns_diff: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "pidns_diff: x86_64 host required, skipping"; exit 0; }
unshare -pf --mount-proc true 2>/dev/null || { echo "pidns_diff: no real PID namespace to compare with, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home"
gcc -O1 -static -pthread -o "$T/d" tests/guests/pidns_diff_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 64M >/dev/null 2>&1 || skip "cannot build the image"
timeout 60 unshare -pf --mount-proc "$T/d" >"$T/real" 2>&1; echo "exit $?" >>"$T/real"
HOME="$T/home" timeout 60 "$B/pemu" login t --no-init -b "$T:/mnt" /mnt/d >"$T/emu" 2>&1; echo "exit $?" >>"$T/emu"
if diff "$T/real" "$T/emu"; then echo "pidns_diff: ok"; else echo "pidns_diff: FAILED (< kernel, > pemu)"; exit 1; fi
