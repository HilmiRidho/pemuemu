#!/bin/sh
# AVX / AVX2 / FMA / F16C / XSAVE (src/guest/x86_64/cpu/avx.inc.h): the guest runs natively and under pemu (PEMU_AVX=1); the output must be identical.
#   avx_diff_gen.py generates ~2100 instruction forms x 6 random inputs, each printed as a hash of ymm0-15, flags and rax;
#   avx_state.c checks cpuid / xgetbv, xsave / xsavec / xrstor, ymm state across a signal handler and rdfsbase.
# Skips (exit 0) when the host is not x86_64 with AVX2 + FMA + F16C, or has no python3 / static libc.  usage: tests/integration/avx.sh [builddir]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "avx: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "avx: FAILED (PEMU_REQUIRE_TESTS is set)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || skip "x86_64 host required"
for f in avx2 fma f16c; do grep -qw $f /proc/cpuinfo || skip "host lacks $f"; done
command -v python3 >/dev/null || skip "no python3"
OUT=${1:-${OUT:-build}}; CC=${CC:-gcc}; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
G=$(pwd)/tests/guests; (cd "$T" && python3 "$G/avx_diff_gen.py" >/dev/null 2>&1) || skip "generator failed"
$CC -O1 -static -o "$T/avxt" "$T/avxt.c" 2>/dev/null || skip "cannot build the instruction test"
$CC -O1 -mavx2 -static -o "$T/state" tests/guests/avx_state.c 2>/dev/null || skip "cannot build the state test"
rc=0
"$T/avxt" > "$T/n1"; PEMU_AVX=1 "$OUT/pemu" "$T/avxt" > "$T/p1" || rc=1
cmp -s "$T/n1" "$T/p1" || { echo "avx: instruction results differ"; diff "$T/n1" "$T/p1" | head; rc=1; }
"$T/state" | grep -v '^xcr0' > "$T/n2"; PEMU_AVX=1 "$OUT/pemu" "$T/state" | grep -v '^xcr0' > "$T/p2" || rc=1
cmp -s "$T/n2" "$T/p2" || { echo "avx: state test differs"; diff "$T/n2" "$T/p2"; rc=1; }
[ $rc = 0 ] && echo "avx: ok" || { echo "avx: FAILED"; exit 1; }
