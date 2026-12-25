#!/bin/sh
# cachestat(2) and the futex2 calls futex_wake / futex_wait / futex_requeue / futex_waitv (src/guest/x86_64/linux/newcalls.inc.h), emulated: the output of
# tests/guests/newcalls_guest.c is tests/data/newcalls.expected (what Linux 6.18 answers, checked against the 7.3.6 sources), and it is the same when the host calls
# are answered ENOSYS by a seccomp filter (tests/guests/hostfilter.c), i.e. when the host kernel does not have them.  futex_waitv with SEVERAL futexes still needs
# the host's call: those two lines ("waitv two") are left out.  The i386 numbers are steps 8 to 10 of tests/guests/linux7_i386.s (run by linux7.sh).
# Skips (exit 0) unless the host is x86_64 with a static gcc.  usage: tests/integration/newcalls.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd); S=$(pwd)
skip() { echo "newcalls: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "newcalls: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "newcalls: x86_64 host required, skipping"; exit 0; }   # an arch skip is never a failure, whatever PEMU_REQUIRE_TESTS says
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -pthread -o "$T/g" tests/guests/newcalls_guest.c 2>/dev/null || skip "cannot build a static guest"
gcc -O1 -w -o "$T/hf" tests/guests/hostfilter.c 2>/dev/null || skip "cannot build the seccomp helper"
mkdir -p "$T/a" "$T/b"; rc=0
grep -v '^waitv two' "$S/tests/data/newcalls.expected" > "$T/expected"
(cd "$T/a" && timeout 60 "$B/pemu" "$T/g") 2>&1 | grep -v '^waitv two' > "$T/plain.out"
diff "$T/expected" "$T/plain.out" > "$T/diff" || { echo "newcalls: differs from tests/data/newcalls.expected"; sed 's/^/    /' "$T/diff"; rc=1; }
(cd "$T/b" && timeout 60 "$T/hf" 449,451,454,455,456 "$B/pemu" "$T/g") 2>&1 | grep -v '^waitv two' > "$T/filtered.out"
if grep -q '^seccomp' "$T/filtered.out"; then echo "newcalls: no seccomp here, the host-free run skipping"
else diff "$T/expected" "$T/filtered.out" > "$T/diff" || { echo "newcalls: differs when the host does not have the calls"; sed 's/^/    /' "$T/diff"; rc=1; }; fi
[ "$rc" = 0 ] && echo "newcalls: ok"
exit $rc
