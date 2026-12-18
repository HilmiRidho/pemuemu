#!/bin/sh
# IORING_REGISTER_MEM_REGION of Linux 7.3.6 as registered wait arguments (IORING_ENTER_EXT_ARG_REG): a region pemu allocates (mmap at IORING_MAP_OFF_PARAM_REGION) and
# one in the program's memory; the errors of io_register_mem_region / io_create_region / io_get_ext_arg_reg.  Guest: tests/guests/uring_region_guest.c (freestanding, x86_64 host only).
# usage: tests/integration/uring_region.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "uring_region: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_region: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_region: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CCG="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CCG="gcc"
else skip "no clang/lld or gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CCG -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -o "$T/guest" tests/guests/uring_region_guest.c
timeout 60 "$B/pemu" "$T/guest" > "$T/out" 2>&1 || true
if diff -u tests/data/uring_region.expected "$T/out" >&2; then echo "uring_region: ok"; else echo "uring_region: FAILED"; exit 1; fi
