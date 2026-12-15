#!/bin/sh
# setxattrat / getxattrat / listxattrat / removexattrat (Linux 6.13+, 463-466), emulated by pemu with the path-based xattr calls.
# x86_64 host only (static x86_64 guest); skips (exit 0) when gcc cannot link statically or no temp directory takes user xattrs.  usage: tests/integration/xattrat.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "xattrat: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/xattrat_guest.c 2>/dev/null || { echo "xattrat: cannot build a static guest, skipping"; exit 0; }
for D in "$T" /dev/shm "$HOME"; do
  [ -d "$D" ] && [ -w "$D" ] || continue
  out=$(timeout 60 "$B/pemu" "$T/g" "$D" 2>&1); rc=$?
  [ $rc = 77 ] && continue
  [ $rc = 0 ] || { echo "xattrat: failed under pemu in $D:"; echo "$out"; exit 1; }
  echo "xattrat: setxattrat / getxattrat / listxattrat / removexattrat: ok"; exit 0
done
echo "xattrat: no writable directory takes user xattrs, skipping"; exit 0
