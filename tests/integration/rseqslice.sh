#!/bin/sh
# rseq_slice_yield (471) and PR_RSEQ_SLICE_EXTENSION of Linux 7.3.6 for a guest that has no rseq area (pemu declines rseq).  x86_64 host only; usage: tests/integration/rseqslice.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "rseqslice: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/rseqslice_guest.c 2>/dev/null || { echo "rseqslice: cannot build a static guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "rseqslice: failed:"; echo "$out"; exit 1; }
echo "rseqslice: rseq_slice_yield and PR_RSEQ_SLICE_EXTENSION: ok"
