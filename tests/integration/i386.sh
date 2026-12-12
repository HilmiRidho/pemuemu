#!/bin/sh
# 32-bit (i386) guest under pemu (docs/COMPAT32.md): tests/guests/i386.c, a freestanding static and static-pie binary; its output must equal tests/data/i386.expected,
# which was recorded on a CPU running it natively (and is compared with a native run again here when the host can do that).
# Skips (exit 0) when the compiler cannot build -m32 code.  usage: tests/integration/i386.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
CC=${CC:-gcc}
skip() { echo "i386: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
SRC="$(pwd)/tests/guests/i386.c"; EXP="$(pwd)/tests/data/i386.expected"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rc=0
F="-m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib"
for v in "-O0 -static" "-O2 -static" "-O2 -msse2 -mfpmath=sse -static" "-O2 -static-pie -fPIE"; do
    $CC $F $v -o "$T/g" "$SRC" 2>/dev/null || skip "cannot build a -m32 guest"
    (cd "$T" && "$B/pemu" ./g a > emu.txt 2> emu.err) || { echo "i386: $v: exit status $?"; rc=1; }
    cmp -s "$EXP" "$T/emu.txt" || { echo "i386: $v: output differs"; diff "$EXP" "$T/emu.txt" | head -20; head -5 "$T/emu.err"; rc=1; }
    if (cd "$T" && ./g a > nat.txt 2>/dev/null); then cmp -s "$EXP" "$T/nat.txt" || { echo "i386: $v: the expected file differs from a native run"; rc=1; }; fi
done
[ $rc = 0 ] && echo "i386: ok"
exit $rc
