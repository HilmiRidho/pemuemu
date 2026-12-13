#!/bin/sh
# x87 behaviour (tests/guests/x87_guest.c): the guest is run natively and under pemu (interpreter); every output line must be identical.
# Covers: denormals stored as 80-bit, fprem/fprem1 remainder + quotient bits, precision control 24/53/64, tag word (fnstenv, fxsave), ffreep and the 8087 nops.
# The bit-level paths (PEMU_X87_LEAN=1, tests/unit/test_x87_lean.c compares them with the general code) are checked against the FPU as well.
# Also: fpatan under all rounding modes, an addition / subtraction with a denormal operand under every exception mask, rounding control (down / up / toward zero) with overflow, denormal results and exact zeros, an unmasked IE / ZE / DE leaving the stack alone, scaled results for an unmasked OE / UE, stores that must not happen, exception flags (IE DE ZE OE UE PE SF, C1), sin/cos/tan with the CPU's 66-bit pi, SIGFPE for unmasked exceptions, random + - * / under all precision controls.
# x86_64 host with gcc and a static libc.  usage: tests/integration/x87.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
OUT=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "x87: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -static -o "$T/g" tests/guests/x87_guest.c 2>/dev/null || { echo "x87: no static libc, skipping"; exit 0; }
"$T/g" > "$T/native"
timeout 120 "$OUT/pemu" "$T/g" > "$T/pemu" 2>&1 || true
if diff -u "$T/native" "$T/pemu"; then echo "x87 (pemu = native, $(wc -l < "$T/native") lines): ok"; else echo "x87: FAILED"; exit 1; fi
# the bit-level paths (xl_* in x87.inc.h) are what an aarch64 host runs by default; here they are forced on, on the FPU's own 80-bit format, and must give the FPU's results too
PEMU_X87_LEAN=1 timeout 120 "$OUT/pemu" "$T/g" > "$T/pemu1" 2>&1 || true
if diff -u "$T/native" "$T/pemu1"; then echo "x87 (pemu with the bit-level paths = native): ok"; else echo "x87 (bit-level paths): FAILED"; exit 1; fi
# fld / fild / fst / fist / fcom / fcomi on values around every format boundary, in every rounding control (tests/guests/jit_x87.c)
$CC -O1 -w -static -o "$T/jx" tests/guests/jit_x87.c 2>/dev/null && "$T/jx" > "$T/jx.native" || { echo "x87: cannot build tests/guests/jit_x87.c, skipping that part"; exit 0; }
for L in 0 1; do
    PEMU_X87_LEAN=$L timeout 300 "$OUT/pemu" "$T/jx" > "$T/jx.pemu" 2>&1 || true
    if diff -u "$T/jx.native" "$T/jx.pemu" > "$T/jx.diff"; then echo "x87 conversions and compares (bit-level paths $L, $(wc -l < "$T/jx.native") lines): ok"; else head -20 "$T/jx.diff"; echo "x87 conversions and compares (bit-level paths $L): FAILED"; exit 1; fi
done
