#!/bin/sh
# io_uring registration without a ring (fd == -1): IORING_REGISTER_QUERY and IORING_REGISTER_SEND_MSG_RING, the register opcodes 31..36 on a ring and
# the IORING_REGISTER_LAST limit, as Linux 7.3 answers them (src/guest/x86_64/linux/uring.inc.h).  The guest (tests/guests/uring_query_guest.c) is freestanding,
# so clang or gcc build the same program; x86_64 host only (the guest is run as `pemu guest`, no rootfs).
# usage: tests/integration/uring_query.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "uring_query: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_query: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_query: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CCG="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CCG="gcc"
else skip "no clang/lld or gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CCG -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -o "$T/guest" tests/guests/uring_query_guest.c
timeout 60 "$B/pemu" "$T/guest" > "$T/out" 2>&1 || true
if diff -u tests/data/uring_query.expected "$T/out" >&2; then echo "uring_query: ok"; else echo "uring_query: FAILED"; exit 1; fi
