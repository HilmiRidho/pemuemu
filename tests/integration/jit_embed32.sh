#!/bin/sh
# The JIT for i386 guests (docs/COMPAT32.md), checked like tests/integration/jit_embed.sh does the 64-bit one: the guest runs natively, under the interpreter (-nojit) and under the
# AArch64 JIT, whose generated code is executed by the interpreter of tests/oracle/aarch64/ (-DPEMU_JIT_EMBED). All three must print the same.
#   i386.c      every instruction class of 32-bit code (tests/data/i386.expected), static and static-pie;
#   i386_ldt.c  the LDT, lar / lsl / verr / verw and the 0x66 near branches: the JIT must hand them to the interpreter and agree with the native output (tests/data/i386_ldt.expected).
#   i386_jit.c  what only a 32-bit JIT can get wrong: addresses that wrap at 2^32 (negative indexes, displacements and absolute addresses above 2 GiB, %gs with a negative offset),
#               4-byte stack slots (push / pop / call / ret / ret imm / leave), inc / dec, moffs, jecxz, string instructions (tests/data/i386_jit.expected).
# The JIT must really translate them: the instructions that were the interpreter's before (push / pop / call / ret / leave / inc / dec / mov moffs / jecxz) may not show up as executed fallbacks.
# Skips (exit 0) on a host that is not x86_64, or that cannot build -m32 code.  usage: tests/integration/jit_embed32.sh
set -e
cd "$(dirname "$0")/../.."
skip() { echo "jit_embed32: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "jit_embed32: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "jit_embed32: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
F="-m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -w"
cat > "$T/s.c" <<'EOF'
__asm__(".globl _start\n_start: movl $1,%eax; xorl %ebx,%ebx; int $0x80\n");
EOF
$CC $F -static -o "$T/s" "$T/s.c" 2>/dev/null || skip "cannot build a -m32 guest"
echo 'int main(void){return 0;}' > "$T/h.c"
$CC -static -o "$T/h" "$T/h.c" 2>/dev/null || skip "no static libc"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core_embed" "$T/x64.o" "$T/a64.o" -lm -lpthread
rc=0
for g in i386:-O0:-static:a i386:-O2:-static:a i386:-O2:-static-pie\ -fPIE:a i386_jit:-O0:-static: i386_legacy:-O2:-static:a i386_ldt:-O2:-static:a i386_shiftx:-O2:-static: i386_easy:-O1:-static: i386_stackops:-O1:-static\ -mno-sse: i386_sregfast:-O1:-static: i386_medium:-O1:-static\ -mavx2:; do
    if [ "${g%%:*}" = i386_shiftx ] && ! grep -qw bmi2 /proc/cpuinfo; then echo "jit_embed32 i386_shiftx: host lacks bmi2, skipping this guest"; continue; fi
    if [ "${g%%:*}" = i386_medium ] && ! { grep -qw avx2 /proc/cpuinfo && grep -qw rdrand /proc/cpuinfo; }; then echo "jit_embed32 i386_medium: host lacks avx2 / rdrand, skipping this guest"; continue; fi
    IFS=: read -r n o l arg <<EOF
$g
EOF
    exp=tests/data/$n.expected; id="$n$o$(echo "$l" | tr -d ' -')"
    $CC $F $o $l -o "$T/g_$id" "tests/guests/$n.c" 2>/dev/null || skip "cannot build $n ($o $l)"
    timeout 120 "$T/core_embed" -nojit "$T/g_$id" $arg > "$T/nojit-$id" 2>&1 || { echo "jit_embed32 $id: the interpreter run failed"; rc=1; }
    PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g_$id" $arg > "$T/jit-$id" 2> "$T/stats-$id" || { echo "jit_embed32 $id: the JIT run failed"; head -3 "$T/stats-$id"; rc=1; }
    if cmp -s "$exp" "$T/nojit-$id"; then :; else echo "jit_embed32 $id: the interpreter differs from the recorded native output"; diff "$exp" "$T/nojit-$id" | head; rc=1; fi
    if cmp -s "$exp" "$T/jit-$id"; then echo "jit_embed32 $id (jit = native): ok"; else echo "jit_embed32 $id: the JIT differs from the native output"; diff "$exp" "$T/jit-$id" | head -20; rc=1; fi
    if ( "$T/g_$id" $arg > "$T/nat-$id" 2>/dev/null ); then cmp -s "$exp" "$T/nat-$id" || echo "jit_embed32 $id: the expected file differs from a native run (not a failure of the JIT)"; fi
    if ! grep -q 'guest instructions translated' "$T/stats-$id"; then echo "jit_embed32 $id: the JIT translated nothing: FAILED"; rc=1; fi
    # i386_ldt does 0x66 ret / call / jmp on purpose: those are left to the interpreter by design, so the fallback check does not apply to it
    if [ "$n" = i386_shiftx ] && grep 'interpreter fallbacks executed' "$T/stats-$id" | grep -E ' (c0|c1|d0|d1|d2|d3|8f|c4) x' > /dev/null; then
        grep 'interpreter fallbacks executed' "$T/stats-$id"; echo "jit_embed32 $id: shifts / rotates / pop [esp+disp] / BMI still fall back: FAILED"; rc=1
    fi
    if [ "$n" != i386_ldt ] && grep 'interpreter fallbacks executed' "$T/stats-$id" | grep -E ' (4[0-9a-f]|5[0-9a-f]|e8|c3|c8|c9|a[0-3]|e3|9f|f8|d7) x' > /dev/null; then
        grep 'interpreter fallbacks executed' "$T/stats-$id"; echo "jit_embed32 $id: inc / dec / push / pop / call / ret / leave / moffs / jecxz still fall back: FAILED"; rc=1
    fi
done
# sysenter (a copy of __kernel_vsyscall, and a bare one) and syscall (undefined, SIGILL) under the JIT: sysenter ends a block and the interpreter does it, like int 0x80
$CC $F -O2 -static -o "$T/g_legacy" tests/guests/i386_legacy.c 2>/dev/null || skip "cannot build i386_legacy"
for m in s:i386_sysenter n:i386_sysenter_raw; do
    "$T/core_embed" "$T/g_legacy" "${m%%:*}" > "$T/sysenter-out" 2>/dev/null || { echo "jit_embed32 sysenter ${m%%:*}: the JIT run failed"; rc=1; }
    cmp -s "tests/data/${m#*:}.expected" "$T/sysenter-out" && echo "jit_embed32 sysenter ${m%%:*} (jit = native): ok" || { echo "jit_embed32 sysenter ${m%%:*}: the JIT differs"; diff "tests/data/${m#*:}.expected" "$T/sysenter-out" | head; rc=1; }
done
st=0; { "$T/core_embed" "$T/g_legacy" y > "$T/sysenter-out" 2>/dev/null; } 2>/dev/null || st=$?
[ $st = 132 ] && echo "jit_embed32 syscall (SIGILL, jit): ok" || { echo "jit_embed32 syscall: exit status $st, expected 132: FAILED"; rc=1; }
[ $rc = 0 ] && echo "jit_embed32: ok"
exit $rc
