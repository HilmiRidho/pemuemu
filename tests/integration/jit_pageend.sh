#!/bin/sh
# Code in the last 15 bytes of a page (tests/guests/i386_pageend.c): the JIT translates it (it used to interpret it instruction by instruction) without reading the page behind it, which
# is PROT_NONE there, and runs an instruction that crosses the page end in the interpreter. The guest prints the same natively, under the interpreter (-nojit) and under the AArch64 JIT
# executed by tests/oracle/aarch64/ (-DPEMU_JIT_EMBED). The profile (-DPEMU_JIT_PROF) has to show the loop as translated guest instructions.
# Skips (exit 0) on a host that is not x86_64 or cannot build -m32 code.  usage: tests/integration/jit_pageend.sh
set -e
cd "$(dirname "$0")/../.."
skip() { echo "jit_pageend: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "jit_pageend: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "jit_pageend: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -w -O1 -static -o "$T/g" tests/guests/i386_pageend.c 2>/dev/null || skip "cannot build a -m32 guest"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -DPEMU_JIT_PROF -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core" "$T/x64.o" "$T/a64.o" -lm -lpthread
exp=tests/data/i386_pageend.expected; rc=0
timeout 120 "$T/core" -nojit "$T/g" > "$T/nojit" 2>&1 || { echo "jit_pageend: the interpreter run failed"; rc=1; }
cmp -s "$exp" "$T/nojit" || { echo "jit_pageend: the interpreter differs from the expected output"; diff "$exp" "$T/nojit" | head; rc=1; }
PEMU_JIT_PROF=1 timeout 300 "$T/core" "$T/g" > "$T/jit" 2> "$T/prof" || { echo "jit_pageend: the JIT run failed"; head -3 "$T/prof"; rc=1; }
if cmp -s "$exp" "$T/jit"; then echo "jit_pageend (jit = native): ok"; else echo "jit_pageend: the JIT differs from the expected output"; diff "$exp" "$T/jit" | head; rc=1; fi
if ( "$T/g" > "$T/nat" 2>/dev/null ); then cmp -s "$exp" "$T/nat" || echo "jit_pageend: the expected file differs from a native run (not a failure of the JIT)"; fi
g=$(sed -n 's/.*translated blocks for \([0-9]*\) guest.*/\1/p' "$T/prof" | head -1)
if [ "${g:-0}" -ge 3500 ]; then echo "jit_pageend: the page-end loop is translated ($g guest instructions): ok"; else echo "jit_pageend: the page-end code is still interpreted (${g:-0} translated guest instructions): FAILED"; rc=1; fi
[ $rc = 0 ] && echo "jit_pageend: ok"
exit $rc
