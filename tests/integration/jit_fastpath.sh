#!/bin/sh
# Forms the JIT of 32-bit code translates without a helper call (tests/guests/i386_fastpath.c): shld / shrd of 32-bit registers when nothing reads the flags, jb / jae on the CF that
# inc / dec leave alone, ptest + jb / jae / je / jne. The guest prints the same natively, under the interpreter (-nojit) and under the AArch64 JIT executed by tests/oracle/aarch64/
# (-DPEMU_JIT_EMBED). The profile (-DPEMU_JIT_PROF) must show shld / shrd by an immediate without host calls.
# Skips (exit 0) on a host that is not x86_64 or cannot build -m32 code.  usage: tests/integration/jit_fastpath.sh
set -e
cd "$(dirname "$0")/../.."
skip() { echo "jit_fastpath: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "jit_fastpath: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "jit_fastpath: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -msse2 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -w -O1 -static -o "$T/g" tests/guests/i386_fastpath.c 2>/dev/null || skip "cannot build a -m32 guest"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -DPEMU_JIT_PROF -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core" "$T/x64.o" "$T/a64.o" -lm -lpthread
exp=tests/data/i386_fastpath.expected; rc=0
timeout 300 "$T/core" -nojit "$T/g" > "$T/nojit" 2>&1 || { echo "jit_fastpath: the interpreter run failed"; rc=1; }
cmp -s "$exp" "$T/nojit" || { echo "jit_fastpath: the interpreter differs from the expected output"; diff "$exp" "$T/nojit" | head; rc=1; }
PEMU_JIT_PROF=1 timeout 600 "$T/core" "$T/g" > "$T/jit" 2> "$T/prof" || { echo "jit_fastpath: the JIT run failed"; head -3 "$T/prof"; rc=1; }
if cmp -s "$exp" "$T/jit"; then echo "jit_fastpath (jit = native): ok"; else echo "jit_fastpath: the JIT differs from the expected output"; diff "$exp" "$T/jit" | head; rc=1; fi
if ( "$T/g" > "$T/nat" 2>/dev/null ); then cmp -s "$exp" "$T/nat" || echo "jit_fastpath: the expected file differs from a native run (not a failure of the JIT)"; fi
if grep -E '^prof: 0f (a4|ac)/' "$T/prof" | awk '$NF != 0 { bad = 1 } END { exit !bad }'; then
    grep -E '^prof: 0f (a4|ac)/' "$T/prof"; echo "jit_fastpath: shld / shrd by an immediate still call a helper: FAILED"; rc=1
else echo "jit_fastpath: shld / shrd by an immediate without a helper call: ok"; fi
[ $rc = 0 ] && echo "jit_fastpath: ok"
exit $rc
