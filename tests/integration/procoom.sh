#!/bin/sh
# Fake /proc files: inotify / fanotify limits and the OOM files of a process (PEMU_FAKE_PROC=1 serves them even where the host has the real ones).
# x86_64 host only; builds an image rootfs; usage: tests/integration/procoom.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "procoom: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/procoom_guest.c 2>/dev/null || { echo "procoom: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf/tmp" && cp "$T/g" "$T/rf/g" && tar -C "$T/rf" -cf "$T/rf.tar" . 2>/dev/null
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T"
"$B/pemu" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { echo "procoom: cannot make an image, skipping"; exit 0; }
out=$(PEMU_FAKE_PROC=1 timeout 60 "$B/pemu" login demo /g 2>&1) || { echo "procoom: failed:"; echo "$out"; exit 1; }
echo "$out" | grep -q 'procoom: ok' || { echo "procoom: failed:"; echo "$out"; exit 1; }
echo "procoom: inotify limits and OOM files: ok"
