#!/bin/sh
# i386 guest: calls refused like for a 64-bit guest (EPERM), pkeys, sched_rr_get_interval, membarrier.  x86_64 host only; usage: tests/integration/misc32.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "misc32: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# unshare(CLONE_FS) is passed to the host. A container's seccomp profile (Docker's default, as in CI) refuses it with EPERM: ask the host first.
printf '%s\n' '#define _GNU_SOURCE' '#include <errno.h>' '#include <sched.h>' 'int main(void) { return unshare(CLONE_FS) && errno == EPERM; }' > "$T/probe.c"
host_unshare=0
if ${CC:-gcc} -o "$T/probe" "$T/probe.c" 2>/dev/null && ! "$T/probe"; then host_unshare=-1; echo "misc32: this host answers EPERM to unshare (seccomp?); expecting that"; fi
${CC:-gcc} -m32 -DHOST_UNSHARE_FS="$host_unshare" -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -static -O1 -o "$T/g" tests/guests/misc32_guest.c 2>/dev/null || { echo "misc32: cannot build a -m32 guest, skipping"; exit 0; }
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "misc32: failed:"; echo "$out"; exit 1; }
echo "$out"
