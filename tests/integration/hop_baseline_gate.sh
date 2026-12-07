#!/bin/sh
# The gate of tools/check_hop_baseline.py must really close: an unlisted HOP_, a [new] entry without a reason, a name in both sections, and a
# re-freeze that must keep the reasons.  Works on a scratch copy of the tree (src/ + the list), no pemu needed.   usage: tests/integration/hop_baseline_gate.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
command -v python3 >/dev/null || { echo "hop_baseline_gate: python3 missing, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/src" "$T/tests/data"
printf 'int a(void){ return hs(HOP_openat,0,0,0,0,0,0) + hs(HOP_read,0,0,0,0,0,0); }\n' > "$T/src/a.h"
C="python3 tools/check_hop_baseline.py $T"
rc=0
fail() { echo "hop_baseline_gate: $1"; rc=1; }
$C --freeze >/dev/null || fail "--freeze failed"
$C >/dev/null || fail "a fresh freeze does not pass"
printf 'int b(void){ return hs(HOP_getpid,0,0,0,0,0,0); }\n' > "$T/src/b.h"
$C >/dev/null 2>&1 && fail "a new HOP_ without an entry passed"
printf 'getpid\n' >> "$T/tests/data/hop_allow.txt"
$C >/dev/null 2>&1 && fail "an entry after the last section header must still be judged (it sits under [new] without a reason)"
sed -i '$d' "$T/tests/data/hop_allow.txt"
printf 'getpid | short\n' >> "$T/tests/data/hop_allow.txt"
$C >/dev/null 2>&1 && fail "a too-short reason passed"
sed -i '$d' "$T/tests/data/hop_allow.txt"
printf 'getpid | the guest asks for its pid and only the host knows it\n' >> "$T/tests/data/hop_allow.txt"
$C >/dev/null 2>&1 || fail "a new HOP_ with a reason was refused"
$C --freeze >/dev/null
grep -q 'getpid | the guest asks' "$T/tests/data/hop_allow.txt" || fail "--freeze threw the [new] reason away"
printf 'read | listed again on purpose, the check must notice it twice\n' >> "$T/tests/data/hop_allow.txt"
$C >/dev/null 2>&1 && fail "a name in both [baseline] and [new] passed"
[ $rc = 0 ] && echo "hop_baseline_gate: ok" || echo "hop_baseline_gate: FAILED"
exit $rc
