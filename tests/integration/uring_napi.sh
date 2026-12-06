#!/bin/sh
# IORING_REGISTER_NAPI / IORING_UNREGISTER_NAPI (src/guest/x86_64/linux/uring.inc.h: ur_napi_register): the settings and the static napi ids are kept and
# answered like the kernel does it (old settings written back, MIN_NAPI_ID, EEXIST / ENOENT, the 10 ms cap).  tests/guests/uring_napi.c runs natively first, then
# under pemu, and the two outputs must be equal.
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically (that one fails under PEMU_REQUIRE_TESTS), or the kernel has no io_uring NAPI registration.  usage: tests/integration/uring_napi.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
skip() { echo "uring_napi: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uring_napi: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
# a missing io_uring / NAPI support is a property of the host kernel (Docker's default seccomp profile blocks io_uring), not of a missing tool: always a plain skip
envskip() { echo "uring_napi: $1, skipping"; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "uring_napi: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/uring_napi.c 2>/dev/null || skip "cannot build a static guest"
timeout 60 "$T/g" > "$T/native" 2>&1; rc=$?
[ $rc = 3 ] && envskip "the kernel has no io_uring NAPI registration"
[ $rc = 0 ] || envskip "no io_uring on this kernel"
timeout 60 "$B/pemu" "$T/g" > "$T/pemu" 2>&1
if cmp -s "$T/native" "$T/pemu"; then echo "uring_napi: NAPI registration equals the kernel's: ok"; exit 0; fi
echo "uring_napi: output under pemu differs from the kernel's (< native, > pemu):"; diff "$T/native" "$T/pemu" | sed 's/^/    /'
exit 1
