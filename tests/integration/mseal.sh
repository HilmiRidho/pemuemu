#!/bin/sh
# mseal (462) emulated (Linux 7.3.6 mm/mseal.c and the checks of munmap / mmap / mremap / mprotect / madvise), map_shadow_stack (453) is ENOSYS.  x86_64 host only; usage: tests/integration/mseal.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "mseal: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/mseal_guest.c 2>/dev/null || { echo "mseal: cannot build a static guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "mseal: failed:"; echo "$out"; exit 1; }
echo "mseal: $out"
