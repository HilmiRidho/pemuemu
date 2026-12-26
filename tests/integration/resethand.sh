#!/bin/sh
# SA_RESETHAND restores the default action on the host as well (x86_64 and, where it can be built, i386 guest).  usage: tests/integration/resethand.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "resethand: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
for m in -m64 -m32; do
    gcc $m -O1 -static -o "$T/g" tests/guests/resethand_guest.c 2>/dev/null || { echo "resethand $m: cannot build a static guest, skipping"; continue; }
    out=$(timeout 30 "$B/pemu" "$T/g" 2>/dev/null); st=$?
    if [ "$st" = 143 ] && [ "$out" = reset ]; then echo "resethand $m: ok"; else echo "resethand $m: FAILED (exit $st, $out)"; rc=1; fi
done
exit $rc
