#!/bin/sh
# i386 guest: POSIX message queues (277-282, 418, 419).  x86_64 host only; skips when no -m32 build or the host has no message queues.
# usage: tests/integration/mq32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "mq32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CC:-gcc} -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -o "$T/g" tests/guests/mq32_guest.c 2>/dev/null || { echo "mq32: cannot build a -m32 guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1); rc=$?
[ $rc = 77 ] && { echo "mq32: the host has no message queues, skipping"; exit 0; }
[ $rc = 0 ] || { echo "mq32: failed:"; echo "$out"; exit 1; }
echo "$out"
