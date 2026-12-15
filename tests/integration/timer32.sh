#!/bin/sh
# i386 guest: POSIX timers (259-263, 408, 409) incl. SIGEV_SIGNAL delivery.  x86_64 host only; usage: tests/integration/timer32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "timer32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-gcc} -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -o "$T/g" tests/guests/timer32_guest.c 2>/dev/null || { echo "timer32: cannot build a -m32 guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "timer32: failed:"; echo "$out"; exit 1; }
echo "$out"
