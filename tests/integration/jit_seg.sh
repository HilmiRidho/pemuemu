#!/bin/sh
# cmpxchg16b and iretq under the JIT (tests/guests/jit_cx16.c): the guest runs natively, under the interpreter (-nojit) and under the AArch64 JIT, whose code is
# executed by tests/oracle/aarch64/ (-DPEMU_JIT_EMBED). All three must print the same, and neither instruction may run through the interpreter under the JIT.
# x86_64 host with gcc and a static libc.  usage: tests/integration/jit_seg.sh
set -e
cd "$(dirname "$0")/../.."
skip() { echo "jit_seg: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "jit_seg: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "jit_seg: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -w -mno-red-zone -mcx16 -static -o "$T/g" tests/guests/jit_cx16.c 2>/dev/null || skip "no static libc"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core_embed" "$T/x64.o" "$T/a64.o" -lm -lpthread
rc=0
"$T/g" > "$T/native" || { echo "jit_seg: the native run failed"; exit 1; }
timeout 120 "$T/core_embed" -nojit "$T/g" > "$T/nojit" 2>&1 || { echo "jit_seg: the interpreter run failed"; rc=1; }
PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g" > "$T/jit" 2> "$T/stats" || { echo "jit_seg: the JIT run failed"; head -3 "$T/stats"; rc=1; }
cmp -s "$T/native" "$T/nojit" || { echo "jit_seg: the interpreter differs from the native output"; diff "$T/native" "$T/nojit" | head -20; rc=1; }
cmp -s "$T/native" "$T/jit" || { echo "jit_seg: the JIT differs from the native output"; diff "$T/native" "$T/jit" | head -20; rc=1; }
grep -q 'guest instructions translated' "$T/stats" || { echo "jit_seg: the JIT translated nothing: FAILED"; rc=1; }
if grep 'executed fallback variants' "$T/stats" | grep -E '\[(f0 )?(4[0-9a-f] )?(cf|0f c7)[] /]' > /dev/null; then
    grep 'executed fallback variants' "$T/stats"; echo "jit_seg: cmpxchg16b or iretq still falls back: FAILED"; rc=1
fi
[ $rc = 0 ] && echo "jit_seg: ok"
exit $rc
