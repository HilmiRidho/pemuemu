#!/bin/sh
# IORING_OP_NOP flags of Linux 7.3.6 (io_uring/nop.c): INJECT_RESULT, FILE, FIXED_FILE, FIXED_BUFFER, TW, CQE32, EINVAL for an unknown bit or for CQE32
# on a ring with 16-byte CQEs.  The guest (tests/guests/uring_nop_guest.c) is freestanding; x86_64 host only (run as `pemu guest`, no rootfs).
# usage: tests/integration/uring_nop.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "uring_nop: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_nop: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_nop: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CCG="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CCG="gcc"
else skip "no clang/lld or gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CCG -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -o "$T/guest" tests/guests/uring_nop_guest.c
timeout 60 "$B/pemu" "$T/guest" > "$T/out" 2>&1 || true
if diff -u tests/data/uring_nop.expected "$T/out" >&2; then echo "uring_nop: ok"; else echo "uring_nop: FAILED"; exit 1; fi
