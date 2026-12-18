#!/bin/sh
# i386 AIO (io_setup, io_submit, io_getevents, io_cancel, io_pgetevents, io_pgetevents_time64, io_destroy; Linux 7.3.6 syscall_32.tbl 245-249, 385, 416) used to be
# ENOSYS.  tests/guests/i386_aio.c is freestanding (no libc-i386): it writes and reads a file through the ring, checks that io_event.obj is the guest's own iocb,
# that the context handle is a readable guest address and that the 32-bit struct __aio_sigset is read as two u32.  Its output must equal tests/data/i386_aio.expected,
# which a native run of the same program on a Linux 6.18 host produced as well (compared again here when the host can do that).
# Skips (exit 0) when the compiler cannot build -m32 code or the host refuses AIO.  usage: tests/integration/i386_aio.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd); S=$(pwd)
CC=${CC:-gcc}
skip() { echo "i386_aio: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_aio: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -w -o "$T/g" tests/guests/i386_aio.c 2>/dev/null || skip "cannot build a -m32 guest"
$CC -O1 -w -o "$T/h" -x c - <<'EOC' 2>/dev/null || skip "cannot build the host probe"
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>
int main(void) { unsigned long ctx = 0; long r = syscall(206, 1, &ctx); if (r == 0) syscall(207, ctx); return r == 0 ? 0 : 1; }
EOC
"$T/h" || skip "the host refuses AIO (container seccomp profile?)"
rc=0
mkdir "$T/w"
(cd "$T/w" && timeout 60 "$B/pemu" "$T/g" > "$T/out" 2> "$T/err") || { echo "i386_aio: pemu failed"; head -5 "$T/err"; rc=1; }
cmp -s "$S/tests/data/i386_aio.expected" "$T/out" || { echo "i386_aio: output differs from tests/data/i386_aio.expected:"; diff "$S/tests/data/i386_aio.expected" "$T/out" | head -20; rc=1; }
if (cd "$T/w" && timeout 60 "$T/g" > "$T/nat" 2>/dev/null); then
    cmp -s "$S/tests/data/i386_aio.expected" "$T/nat" || { echo "i386_aio: the expected file differs from a native run"; rc=1; }
fi
[ $rc = 0 ] && echo "i386_aio: ok"
exit $rc
