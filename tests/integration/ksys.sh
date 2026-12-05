#!/bin/sh
# tests/integration/ksys.sh - system calls answered inside pemu (src/proot/ksys.inc.h). usage: ksys.sh OUT
cd "$(dirname "$0")/../.." || exit 2
OUT=${1:-build}; CC=${CC:-gcc}
[ "$(uname -m)" = x86_64 ] || { echo "ksys: x86_64 host required, skipping"; exit 0; }
$CC -O1 -static -o "$OUT/ksys_guest" tests/guests/ksys_guest.c 2>/dev/null || { [ -n "$PEMU_REQUIRE_TESTS" ] && exit 1; echo "ksys: no static libc, skipping"; exit 0; }
fail() { echo "ksys: FAIL: $*"; exit 1; }
for jit in "" -nojit; do
  r=$(env -u PEMU_HOST_SYS -u PEMU_VCPUS -u PEMU_VRAM_MB "$OUT/pemu" $jit "$OUT/ksys_guest") || fail "$r"
  for want in "uname Linux $(uname -n) 6.1.0-pemu x86_64" "ram 2048 MB" "cpus 4" "cpu 1" "ksys ok"; do
    echo "$r" | grep -qx "$want" || fail "missing '$want' in: $r"
  done
done
r=$(PEMU_VCPUS=2 PEMU_VRAM_MB=512 "$OUT/pemu" "$OUT/ksys_guest") || fail "$r"
echo "$r" | grep -qx "cpus 2" && echo "$r" | grep -qx "ram 512 MB" || fail "settings ignored: $r"
echo "ksys: ok"
