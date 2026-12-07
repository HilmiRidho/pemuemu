#!/bin/sh
# /proc/self/maps of a guest on an image rootfs: a mapped file of the image shows its guest path, in this process and in any other (also the program itself, and a path longer than a memfd name), never "/memfd:imgfs-map (deleted)"
# (programs such as VLC find their plugin directory from the path of their own library).
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/maps.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "maps: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "maps: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "maps: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/mg" tests/guests/maps_guest.c 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin"; cp "$T/mg" "$T/rf/bin/maps_guest"
printf 'maps-test-data' > "$T/rf/bin/maps_data"
# a data file below a deep directory tree: its guest path is longer than 230 bytes, which no memfd name can hold
LD=/lib; i=0; while [ $i -lt 9 ]; do LD="$LD/long_directory_name_number_$i""_xxxxxxxxxxxx"; i=$((i+1)); done
mkdir -p "$T/rf$LD"; printf 'maps-long-data' > "$T/rf$LD/maps_long_data"; LONGP="$LD/maps_long_data"
[ ${#LONGP} -gt 250 ] || { echo "maps: test path too short"; exit 1; }
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
P="$B/pemu"
"$P" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "maps: install failed"; exit 1; }
out=$(timeout 60 "$P" login demo /bin/maps_guest "$LONGP" 2>&1); rc=$?
echo "$out"
[ $rc = 0 ] && echo "maps: ok" && exit 0
echo "maps: FAILED"; exit 1
