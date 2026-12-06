#!/bin/sh
# tests/integration/ksys2.sh - personality, mlock*, the NUMA policy calls and PEMU_HOSTNAME (src/proot/ksys.inc.h). usage: ksys2.sh OUT
cd "$(dirname "$0")/../.." || exit 2
OUT=${1:-build}; CC=${CC:-gcc}
[ "$(uname -m)" = x86_64 ] || { echo "ksys2: x86_64 host required, skipping"; exit 0; }
$CC -O1 -static -o "$OUT/ksys2_guest" tests/guests/ksys2_guest.c 2>/dev/null || { [ -n "$PEMU_REQUIRE_TESTS" ] && exit 1; echo "ksys2: no static libc, skipping"; exit 0; }
fail() { echo "ksys2: FAIL: $*"; exit 1; }
DOM=$(cat /proc/sys/kernel/domainname 2>/dev/null || echo "(none)")
for jit in "" -nojit; do
  r=$(env -u PEMU_HOST_SYS -u PEMU_HOSTNAME -u PEMU_DOMAINNAME "$OUT/pemu" $jit "$OUT/ksys2_guest") || fail "$r"
  for want in "node $(uname -n) domain $DOM machine x86_64" "persona-after-exec 8" "ksys2 ok"; do
    echo "$r" | grep -qx "$want" || fail "missing '$want' in: $r"
  done
done
r=$(PEMU_HOSTNAME=virt-box PEMU_DOMAINNAME=pemu.test "$OUT/pemu" "$OUT/ksys2_guest") || fail "$r"
echo "$r" | grep -qx "node virt-box domain pemu.test machine x86_64" || fail "names ignored: $r"
r=$(PEMU_HOSTNAME=$(printf 'n%.0s' $(seq 1 80)) "$OUT/pemu" "$OUT/ksys2_guest") || fail "$r"          # longer than 64: cut
echo "$r" | grep -qx "node $(printf 'n%.0s' $(seq 1 64)) domain $DOM machine x86_64" || fail "long name not cut: $r"
echo "ksys2: ok"
