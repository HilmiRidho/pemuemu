#!/bin/sh
# The LDT and the other 32-bit CPU details under pemu (docs/COMPAT32.md): modify_ldt, fs / gs / ds / ss loaded from the LDT, lar / lsl / verr / verw, the null ss, int 3 as CD 03
# and int1 (SIGTRAP), sysexit, and the near ret / call / jmp / jcc with a 0x66 prefix (16-bit offset, eip cut to 16 bits).
# tests/guests/i386_ldt.c is freestanding; its output must equal tests/data/i386_ldt.expected, which was recorded on a CPU running it natively (and is compared with a native run
# again here when the host can do that). Faults run in forked children that report the signal, eip and the stack movement.
# Skips (exit 0) when the compiler cannot build -m32 code.  usage: tests/integration/i386_ldt.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
CC=${CC:-gcc}
skip() { echo "i386_ldt: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_ldt: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
SRC="$(pwd)/tests/guests/i386_ldt.c"; EXP="$(pwd)/tests/data/i386_ldt.expected"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
F="-m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib"
for v in "-O0 -static" "-O2 -static"; do
    $CC $F $v -o "$T/g" "$SRC" 2>/dev/null || skip "cannot build a -m32 guest"
    for jit in "" "-nojit"; do          # -nojit is the only mode on an x86_64 host; on aarch64 the JIT hands what it does not translate to the interpreter: both must agree
        (cd "$T" && "$B/pemu" $jit ./g a > emu.txt 2> emu.err) || { echo "i386_ldt: $v $jit: exit status $?"; head -5 "$T/emu.err"; rc=1; }
        cmp -s "$EXP" "$T/emu.txt" || { echo "i386_ldt: $v $jit: output differs"; diff "$EXP" "$T/emu.txt" | head -20; head -5 "$T/emu.err"; rc=1; }
    done
    # sysexit at CPL 3 is #GP (SIGSEGV) on Intel but #UD (SIGILL) on AMD, so the signal that follows "sysexit" is not compared with a native run (pemu follows Intel, see docs/COMPAT32.md)
    if (cd "$T" && ./g a > nat.txt 2>/dev/null); then
        norm() { awk 'p { print "  signal (vendor specific)"; p = 0; next } { print } $0 == "sysexit" { p = 1 }' "$1"; }
        norm "$EXP" > "$T/exp.norm"; norm "$T/nat.txt" > "$T/nat.norm"
        cmp -s "$T/exp.norm" "$T/nat.norm" || { echo "i386_ldt: $v: the expected file differs from a native run"; diff "$T/exp.norm" "$T/nat.norm" | head -10; rc=1; }
    fi
done
[ $rc = 0 ] && echo "i386_ldt: modify_ldt, LDT segments, lar / lsl / verr / verw, int 3 / int1, 16-bit near branches: ok"
exit $rc
