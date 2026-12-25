#!/bin/sh
# The /proc files pemu serves from a memfd are read-only (tests/guests/procro_guest.c), in a PID namespace.  x86_64 host only; usage: tests/integration/procro.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "procro: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "procro: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/home"
gcc -O1 -static -o "$T/rf/bin/g" tests/guests/procro_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . && HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 64M >/dev/null 2>&1 || skip "cannot build the image"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t --no-init /bin/g 2>&1)
[ "$out" = "procro: ok" ] || { echo "procro: FAILED"; echo "$out"; exit 1; }
echo "procro: ok"
