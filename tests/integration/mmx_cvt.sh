#!/bin/sh
# cvtpi2ps / cvtpi2pd / cvt(t)ps2pi / cvt(t)pd2pi (0F 2A, 0F 2C, 0F 2D with no prefix or 66) used to end the process with SIGILL ("unsupported instruction (0F/SSE)" in
# pemu.log): a Windows program under Wine hit cvttps2pi.  The guest runs every form on random and edge values; its output under pemu must equal the output of the same
# binary run natively, and no unsupported-insn line may be logged.  usage: tests/integration/mmx_cvt.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "mmx_cvt: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -static -o "$T/g" tests/guests/mmx_cvt.c -lm 2>/dev/null || $CC -O1 -o "$T/g" tests/guests/mmx_cvt.c -lm || { echo "mmx_cvt: cannot build the guest, skipping"; exit 0; }
"$T/g" > "$T/want"
mkdir -p "$T/h"
HOME="$T/h" timeout 120 "$B/pemu" "$T/g" > "$T/got" 2> "$T/err" || { echo "mmx_cvt: FAILED: pemu exited with an error"; cat "$T/err"; exit 1; }
rc=0
cmp -s "$T/want" "$T/got" || { echo "mmx_cvt: FAILED: output differs from the native run:"; diff "$T/want" "$T/got" | head -20; rc=1; }
if grep -q 'unsupported-insn' "$T/h/.pemu/pemu.log" 2>/dev/null; then echo "mmx_cvt: FAILED: an instruction was logged as unsupported"; rc=1; fi
[ "$(grep -c hash "$T/got")" = 10 ] || { echo "mmx_cvt: FAILED: not every form ran"; rc=1; }
[ $rc = 0 ] && echo "mmx_cvt: cvtpi2ps/pd and cvt(t)ps2pi/pd2pi (register and memory forms) equal the native results: ok"
exit $rc
