#!/bin/sh
# 32-bit iret (src/guest/x86_64/cpu/interp32.inc.h): Wine's i386 syscall dispatcher and context restore leave the kernel emulation with it.  It used to be an
# undefined instruction (SIGILL, "unsupported-insn ... cf b8 0d 00 00 c0" in pemu.log), so every 32-bit Wine process died.
#   iret32.s        iret to a flat CS (0x23): exactly three stack slots are popped, EFLAGS come back (CF)         -> exit 0
#   iret32_badcs.s  iret to CS 0x33 (64-bit code): a mode switch pemu does not make                                -> #GP, SIGSEGV (not run as 64-bit code)
# Needs `as --32` and `ld -m elf_i386` (binutils) on an x86_64 host; skips otherwise.  usage: tests/integration/i386_iret.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "i386_iret: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_iret: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "i386_iret: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
for g in iret32 iret32_badcs; do
    as --32 "tests/guests/$g.s" -o "$T/$g.o" 2>/dev/null && ld -m elf_i386 -static "$T/$g.o" -o "$T/$g" 2>/dev/null || skip "no 32-bit assembler / linker"
done
rc=0
(cd "$T" && HOME="$T" "$B/pemu" ./iret32 >/dev/null 2>&1); r=$?
[ $r = 0 ] || { echo "i386_iret: iret32 exited with $r (expected 0)"; rc=1; }
{ (cd "$T" && HOME="$T" "$B/pemu" ./iret32_badcs >/dev/null 2>&1); r=$?; } 2>/dev/null
[ $r = 139 ] || { echo "i386_iret: iret32_badcs exited with $r (expected 139, SIGSEGV)"; rc=1; }
[ $rc = 0 ] && echo "i386_iret: iret pops eip, cs, eflags; a 64-bit CS faults: ok"
exit $rc
