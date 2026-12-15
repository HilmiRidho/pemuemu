#!/bin/sh
# IORING_SETUP_SQE_MIXED of Linux 7.3.6: NOP128 / URING_CMD128 take two SQ entries; EINVAL when the second one does not fit or the ring is not mixed.
# The guest (tests/guests/uring_mixed_guest.c) is freestanding; x86_64 host only (run as `pemu guest`, no rootfs).
# usage: tests/integration/uring_mixed.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "uring_mixed: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_mixed: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_mixed: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CCG="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CCG="gcc"
else skip "no clang/lld or gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CCG -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -o "$T/guest" tests/guests/uring_mixed_guest.c
timeout 60 "$B/pemu" "$T/guest" > "$T/out" 2>&1 || true
if diff -u tests/data/uring_mixed.expected "$T/out" >&2; then echo "uring_mixed: ok"; else echo "uring_mixed: FAILED"; exit 1; fi
