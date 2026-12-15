#!/bin/sh
# i386 guest: setxattrat / getxattrat / listxattrat / removexattrat (463-466).  x86_64 host only; skips when no -m32 build or no directory takes user xattrs.
# usage: tests/integration/xattrat32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "xattrat32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-gcc} -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -o "$T/g" tests/guests/xattrat32_guest.c 2>/dev/null || { echo "xattrat32: cannot build a -m32 guest, skipping"; exit 0; }
for D in "$T" /dev/shm "$HOME"; do
  [ -d "$D" ] && [ -w "$D" ] || continue
  out=$(timeout 60 "$B/pemu" "$T/g" "$D" 2>&1); rc=$?
  [ $rc = 77 ] && continue
  [ $rc = 0 ] || { echo "xattrat32: failed under pemu in $D:"; echo "$out"; exit 1; }
  echo "$out"; exit 0
done
echo "xattrat32: no writable directory takes user xattrs, skipping"; exit 0
