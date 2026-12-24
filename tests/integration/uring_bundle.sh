#!/bin/sh
# IORING_RECVSEND_BUNDLE of Linux 7.3.6 (several provided buffers in one send / recv, the append-retry of recv, a CQE per send bundle) and SEND with IOSQE_BUFFER_SELECT.
# Guest: tests/guests/uring_bundle_guest.c (freestanding, x86_64 host only, TCP on the loopback).
# usage: tests/integration/uring_bundle.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "uring_bundle: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_bundle: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring_bundle: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CCG="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CCG="gcc"
else skip "no clang/lld or gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CCG -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -o "$T/guest" tests/guests/uring_bundle_guest.c
timeout 60 "$B/pemu" "$T/guest" > "$T/out" 2>&1 || true
if diff -u tests/data/uring_bundle.expected "$T/out" >&2; then echo "uring_bundle: ok"; else echo "uring_bundle: FAILED"; exit 1; fi
