#!/bin/sh
# Init's end (all members gone before the parent's wait returns), SA_NOCLDWAIT / SA_NOCLDSTOP and sigsetsize.  usage: tests/integration/sigrules.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "sigrules: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/sigrules_guest.c 2>/dev/null || { echo "sigrules: cannot build a static guest, skipping"; exit 0; }
out=$(timeout 80 "$B/pemu" --root-id "$T/g" 2>&1); st=$?
if [ "$st" = 0 ] && [ "$(printf '%s\n' "$out" | grep -c '^ok ')" = 8 ]; then echo "sigrules: ok"; else echo "sigrules: FAILED (exit $st)"; echo "$out"; exit 1; fi
