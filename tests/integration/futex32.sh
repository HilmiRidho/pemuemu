#!/bin/sh
# i386 guest: futex2, sched_rr_get_interval_time64, semtimedop_time64.  x86_64 host only; usage: tests/integration/futex32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "futex32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-gcc} -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -o "$T/g" tests/guests/futex32_guest.c 2>/dev/null || { echo "futex32: cannot build a -m32 guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "futex32: failed:"; echo "$out"; exit 1; }
echo "$out"
