#!/bin/sh
# IORING_SETUP_REGISTERED_FD_ONLY (src/guest/x86_64/linux/uring.inc.h: ur_setup): the ring has no descriptor, io_uring_setup returns the index of a registered
# ring fd (NO_MMAP is required) and io_uring_enter takes it with IORING_ENTER_REGISTERED_RING.  Run under pemu only: the answers are the ones of Linux >= 6.5.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/uring_regonly.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_regonly: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/uring_regonly.c 2>/dev/null || { echo "uring_regonly: cannot build a static guest, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1)
rc=0
has() { echo "$out" | grep -q -x -- "$1" || { echo "uring_regonly: expected the line '$1'"; rc=1; }; }
has "without NO_MMAP: Invalid argument"
has "descriptor taken by setup: no"
has "enter: 1"
has "cqe: yes user_data=42 res=0"
has "enter by plain fd: Bad file descriptor"
[ $rc = 0 ] && echo "uring_regonly: REGISTERED_FD_ONLY: ok" || echo "$out" | sed 's/^/    /'
exit $rc
