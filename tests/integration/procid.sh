#!/bin/sh
# The guest's identity in /proc (x86_64 guest under pemu, x86_64 host, plain gcc + static libc):
#   /proc/self/auxv was the HOST's: AT_PHDR / AT_PHNUM / AT_ENTRY of the emulator, the host's vDSO and AT_HWCAP.  It is now the guest's own initial auxv.
#   AT_HWCAP was 0x078bfbff while cpuid(1).EDX said 0x07808111: both are now one macro (PEMU_CPUID1_EDX).
#   With -k, /proc/version and /proc/sys/kernel/{osrelease,ostype,hostname,domainname,version} still showed the host's values while uname(2) said
#   the faked ones; they are now served from the same values, and sethostname shows in /proc/sys/kernel/hostname.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/procid.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "procid: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/procid_guest.c 2>/dev/null || { echo "procid: cannot build a static guest, skipping"; exit 0; }
rc=0
check() {   # check NAME OUTPUT EXPECTED-LINE
    echo "$2" | grep -qxF "$3" || { echo "procid: $1: expected \"$3\" in:"; echo "$2"; rc=1; }
}
out=$(cd "$T" && timeout 60 "$B/pemu" ./g 2>&1)
check "no rootfs" "$out" "auxv: ok"
check "no rootfs" "$out" "hwcap: ok"
echo "$out" | grep -q "^topo: ok" || { echo "procid: topology check failed:"; echo "$out" | grep topo; rc=1; }
out=$(cd "$T" && timeout 60 "$B/pemu" ./g exec 2>&1)
check "after execve" "$out" "auxv: ok"
check "after execve" "$out" "hwcap: ok"
# an image rootfs with -k: install a tiny tarball, log in
mkdir -p "$T/tree/proc" "$T/tree/dev" "$T/tree/sys" "$T/tree/tmp"; cp "$T/g" "$T/tree/g"
tar -C "$T/tree" -cf "$T/tiny.tar" .
export HOME="$T/home" PEMU_ROOTFS_DIR="$T/rootfs"; mkdir -p "$HOME" "$PEMU_ROOTFS_DIR"
if timeout 60 "$B/pemu" install tiny "$T/tiny.tar" 16M >/dev/null 2>&1; then
    out=$(timeout 60 "$B/pemu" login tiny /g 2>&1)
    check "rootfs" "$out" "auxv: ok"
    check "rootfs" "$out" "hwcap: ok"
    out=$(timeout 60 "$B/pemu" login tiny -k 4.19.0 /g uts 2>&1)
    check "rootfs -k" "$out" "uts: ok"
else
    echo "procid: cannot install a tiny rootfs image, skipping the -k part"
fi
[ $rc = 0 ] && echo "procid pemu: ok" || echo "procid pemu: FAILED"
exit $rc
