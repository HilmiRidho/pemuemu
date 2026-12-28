#!/bin/sh
# Fault signals that are only sent (kill, tgkill) reach the guest's handler like any other signal (hsegv, src/os/linux/signal.inc.h): tests/guests/sentfault_guest.c.
# usage: tests/integration/sentfault.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "sentfault: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "sentfault: FAILED (PEMU_REQUIRE_TESTS is set)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "sentfault: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/sentfault_guest.c 2>/dev/null || skip "cannot build a static guest"
for i in 1 2 3; do
    out=$(HOME="$T" timeout 120 "$B/pemu" "$T/g" 2>&1); st=$?
    [ "$st" = 0 ] && [ "$out" = "sentfault: ok" ] || { echo "sentfault: FAILED (exit $st)"; echo "$out"; exit 1; }
done
echo "sentfault: ok"
