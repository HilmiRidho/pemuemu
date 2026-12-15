#!/bin/sh
# The i386 instructions the JIT translates instead of interpreting (tests/guests/i386_jit_seg.c): pushf / popf, mov to / from a segment register, push / pop of es / cs / ss / ds,
# cmpxchg8b, iret, and the #GP paths (a bad selector leaves the guest state, ESP included, unchanged). The guest runs under the interpreter (-nojit) and under the AArch64 JIT,
# whose code is executed by tests/oracle/aarch64/ (-DPEMU_JIT_EMBED); both must print tests/data/i386_jit_seg.expected, which is the output of a native run.
# x86_64 host with gcc that can build -m32.  usage: tests/integration/jit_seg32.sh
set -e
cd "$(dirname "$0")/../.."
skip() { echo "jit_seg32: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "jit_seg32: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "jit_seg32: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -ffreestanding -fno-stack-protector -fno-builtin -fno-pic -no-pie -nostdlib -static -w -O1 -o "$T/g" tests/guests/i386_jit_seg.c 2>/dev/null || skip "cannot build a -m32 guest"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core_embed" "$T/x64.o" "$T/a64.o" -lm -lpthread
exp=tests/data/i386_jit_seg.expected
rc=0
timeout 120 "$T/core_embed" -nojit "$T/g" > "$T/nojit" 2>&1 || { echo "jit_seg32: the interpreter run failed"; rc=1; }
PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g" > "$T/jit" 2> "$T/stats" || { echo "jit_seg32: the JIT run failed"; head -3 "$T/stats"; rc=1; }
cmp -s "$exp" "$T/nojit" || { echo "jit_seg32: the interpreter differs from the recorded native output"; diff "$exp" "$T/nojit" | head -20; rc=1; }
cmp -s "$exp" "$T/jit" || { echo "jit_seg32: the JIT differs from the recorded native output"; diff "$exp" "$T/jit" | head -20; rc=1; }
grep -q 'guest instructions translated' "$T/stats" || { echo "jit_seg32: the JIT translated nothing: FAILED"; rc=1; }
# pushf / popf / mov r/m, Sreg / cmpxchg8b never raise here, so they may not run through the interpreter at all (mov Sreg, pop Sreg and iret do, once per #GP test)
if grep 'executed fallback variants' "$T/stats" | grep -E '\[(66 )?(f0 )?(9c|9d|8c|0f c7)[] /]' > /dev/null; then
    grep 'executed fallback variants' "$T/stats"; echo "jit_seg32: a translated instruction still falls back: FAILED"; rc=1
fi
[ $rc = 0 ] && echo "jit_seg32: ok"
exit $rc
