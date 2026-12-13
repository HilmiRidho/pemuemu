#!/bin/sh
# Privileged 0F instructions (rdmsr, wrmsr, rdpmc, mov cr, clts, invd, wbinvd, lgdt) raise #GP -> SIGSEGV for the guest, like in/out/cli/hlt, not SIGILL:
# pemu.log used to say "unsupported-insn: 0f 32 ... -> SIGILL" for the rdmsr that Wine programs probe.  x86_64 host with gcc and a static libc.
# usage: tests/integration/priv_insn.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "priv_insn: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -w -static -o "$T/g" tests/guests/priv_guest.c 2>/dev/null || { echo "priv_insn: no static libc, skipping"; exit 0; }
mkdir -p "$T/h"; HOME="$T/h" timeout 60 "$B/pemu" "$T/g" > "$T/out" 2>&1 || true
rc=0
for n in rdmsr wrmsr rdpmc movcr0 clts wbinvd invd lgdt; do
    grep -q "^$n segv\$" "$T/out" || { echo "priv_insn $n: FAILED, expected SIGSEGV"; rc=1; }
done
if grep -q 'unsupported-insn' "$T/h/.pemu/pemu.log" 2>/dev/null; then echo "priv_insn: FAILED, a privileged instruction is logged as unsupported-insn"; rc=1; fi
[ $rc = 0 ] && echo "priv_insn: rdmsr / wrmsr / rdpmc / mov cr / clts / invd / wbinvd / lgdt give SIGSEGV (#GP): ok"
[ $rc = 0 ] || { cat "$T/out"; }
exit $rc
