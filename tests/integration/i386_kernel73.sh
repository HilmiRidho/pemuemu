#!/bin/sh
# i386 numbers of Linux 7.3.6 (syscall_32.tbl) that were "not translated yet": lsm_get_self_attr, lsm_list_modules and the privileged calls
# (stime, acct, swapon, swapoff, reboot, ioperm, iopl, init_module, delete_module, pivot_root, kexec_load, finit_module), which must be EPERM as for a
# 64-bit guest and never ENOSYS.  The two lsm calls are compared with what the host kernel answers to the same calls (a host without them, or a sandbox
# that filters them, answers ENOSYS / EPERM to both).  The guest is freestanding (no libc-i386 needed). Skips (exit 0) when the compiler cannot build -m32 code.  usage: tests/integration/i386_kernel73.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
CC=${CC:-gcc}
skip() { echo "i386_kernel73: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "i386_kernel73: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -w -o "$T/g" tests/guests/i386_kernel73.c 2>/dev/null || skip "cannot build a -m32 guest"
rc=0
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "i386_kernel73: failed:"; echo "$out"; exit 1; }
# what the host kernel says to the two lsm calls (x86_64 numbers are the same: 459 / 461)
$CC -O1 -w -o "$T/h" -x c - <<'EOC' 2>/dev/null || skip "cannot build the host probe"
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>
int main(void) { long r = syscall(461, 0, 0, 1); printf("%d\n", r == -1 ? errno : 0); return 0; }
EOC
host=$("$T/h")
want_list=$([ "$host" = 0 ] && echo "ret=0" || echo "errno=$host")
printf '%s\n' "$out" | grep -q "^lsm_list_modules $want_list\$" || { echo "i386_kernel73: lsm_list_modules(flags=1) differs from the host answer ($host)"; rc=1; }
printf '%s\n' "$out" | grep -q '^lsm_list_modules_need_ok=1$' || { echo "i386_kernel73: lsm_list_modules did not write the size"; rc=1; }
# lsm_get_self_attr with an unknown attribute: the host's own answer is not known here, but it must not be pemu's "not translated" ENOSYS on a host that has the call
if [ "$host" != 38 ]; then printf '%s\n' "$out" | grep -q '^lsm_get_self_attr errno=38$' && { echo "i386_kernel73: lsm_get_self_attr answered ENOSYS on a host that has it"; rc=1; }; fi
for c in stime acct swapon swapoff reboot ioperm iopl init_module delete_module pivot_root kexec_load finit_module; do
    printf '%s\n' "$out" | grep -q "^$c errno=1\$" || { echo "i386_kernel73: $c: expected errno=1 (EPERM), got: $(printf '%s\n' "$out" | grep "^$c ")"; rc=1; }
done
[ $rc = 0 ] && echo "i386_kernel73: ok"
exit $rc
