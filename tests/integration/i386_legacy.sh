#!/bin/sh
# Legacy 32-bit instructions under pemu (docs/COMPAT32.md): 16-bit addressing (0x67), bound, arpl, into, salc, les / lds / lss / lfs, far call / jmp / retf, the 0x82 alias.
# tests/guests/i386_legacy.c is freestanding; its output must equal tests/data/i386_legacy.expected, which was recorded on a CPU running it natively (and is compared
# with a native run again here when the host can do that). A failing bound and an into with OF set end in SIGSEGV, which the guest catches (the same on a real kernel).
# Skips (exit 0) when the compiler cannot build -m32 code.  usage: tests/integration/i386_legacy.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
CC=${CC:-gcc}
skip() { echo "i386_legacy: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_legacy: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
SRC="$(pwd)/tests/guests/i386_legacy.c"; EXP="$(pwd)/tests/data/i386_legacy.expected"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
F="-m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib"
for v in "-O0 -static" "-O2 -static"; do
    $CC $F $v -o "$T/g" "$SRC" 2>/dev/null || skip "cannot build a -m32 guest"
    for jit in "" "-nojit"; do          # the JIT hands these instructions to the interpreter: both must agree (-nojit is the only mode on an x86_64 host)
        (cd "$T" && "$B/pemu" $jit ./g a > emu.txt 2> emu.err) || { echo "i386_legacy: $v $jit: exit status $?"; head -5 "$T/emu.err"; rc=1; }
        cmp -s "$EXP" "$T/emu.txt" || { echo "i386_legacy: $v $jit: output differs"; diff "$EXP" "$T/emu.txt" | head -20; head -5 "$T/emu.err"; rc=1; }
        for m in b i; do
            (cd "$T" && "$B/pemu" $jit ./g $m > f.txt 2>/dev/null)
            [ "$(cat "$T/f.txt")" = SIGSEGV ] || { echo "i386_legacy: $v $jit: '$m' did not end in SIGSEGV: $(cat "$T/f.txt")"; rc=1; }
        done
        # sysenter: through a copy of __kernel_vsyscall (also run natively below), and a bare one; syscall is undefined: the process dies of SIGILL (132)
        for m in s n; do
            E="$(pwd)/tests/data/i386_sysenter.expected"; [ $m = n ] && E="$(pwd)/tests/data/i386_sysenter_raw.expected"
            (cd "$T" && "$B/pemu" $jit ./g $m > f.txt 2>f.err) || { echo "i386_legacy: $v $jit: '$m' exit status $?"; head -3 "$T/f.err"; rc=1; }
            cmp -s "$E" "$T/f.txt" || { echo "i386_legacy: $v $jit: '$m' output differs"; diff "$E" "$T/f.txt" | head; rc=1; }
        done
        { (cd "$T" && "$B/pemu" $jit ./g y > f.txt 2>/dev/null); } 2>/dev/null; st=$?
        { [ $st = 132 ] && [ ! -s "$T/f.txt" ]; } || { echo "i386_legacy: $v $jit: 'y' (syscall) exit status $st, expected 132 (SIGILL)"; rc=1; }
    done
    if (cd "$T" && ./g a > nat.txt 2>/dev/null); then cmp -s "$EXP" "$T/nat.txt" || { echo "i386_legacy: $v: the expected file differs from a native run"; rc=1; }; fi
    if (cd "$T" && ./g s > nat.txt 2>/dev/null); then cmp -s "$(pwd)/tests/data/i386_sysenter.expected" "$T/nat.txt" || { echo "i386_legacy: $v: the sysenter expected file differs from a native run"; rc=1; }; fi
done
[ $rc = 0 ] && echo "i386_legacy: ok"
exit $rc
