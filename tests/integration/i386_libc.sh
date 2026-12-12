#!/bin/sh
# i386 guests built against a real glibc (docs/COMPAT32.md): signals (old and rt frames, SA_ONSTACK, faults), threads (pthread, futex, TLS, cancel), sockets (socketcall or the
# direct calls, SCM_RIGHTS, sendmmsg / recvmmsg), select / epoll / wait4 / mremap / timers / locks, System V IPC.  Each is a static -m32 program whose output must equal
# tests/data/i386_<name>.expected, which was recorded from a native i386 run (and is compared with a native run again here when the host can do that).
# Skips (exit 0) when the compiler cannot build static -m32 programs with a libc (libc6-dev-i386).  usage: tests/integration/i386_libc.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
CC=${CC:-gcc}
skip() { echo "i386_libc: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_libc: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf '#include <stdio.h>\nint main(){puts("x");return 0;}\n' > "$T/p.c"
$CC -m32 -static -o "$T/p" "$T/p.c" 2>/dev/null || skip "cannot build a static -m32 program with a libc"
rc=0
for n in sig sig2 thr sock sys ipc; do
    $CC -m32 -static -O1 -pthread -o "$T/$n" "tests/guests/i386_$n.c" 2>/dev/null || { echo "i386_libc: $n: does not build"; rc=1; continue; }
    (cd "$T" && timeout 60 "$B/pemu" "./$n" > "$n.emu" 2> "$n.err") || { echo "i386_libc: $n: exit status $?"; head -5 "$T/$n.err"; rc=1; }
    cmp -s "tests/data/i386_$n.expected" "$T/$n.emu" || { echo "i386_libc: $n: output differs"; diff "tests/data/i386_$n.expected" "$T/$n.emu" | head -20; rc=1; }
    if (cd "$T" && timeout 60 "./$n" > "$n.nat" 2>/dev/null); then cmp -s "tests/data/i386_$n.expected" "$T/$n.nat" || echo "i386_libc: $n: a native run differs from the expected file (not a failure of pemu)"; fi
done
[ $rc = 0 ] && echo "i386_libc: ok"
exit $rc
