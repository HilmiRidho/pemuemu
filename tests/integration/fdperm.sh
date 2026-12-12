#!/bin/sh
# chmod / chown of an open file of an image rootfs through its fd: fchmodat("/proc/self/fd/N"), fchownat(fd, "", AT_EMPTY_PATH),
# fchmodat2(fd, "", AT_EMPTY_PATH).  systemd-sysusers (fwupd's postinst) copies the mode and owner of /etc/group to its temp file this way;
# before, the calls never reached the file ("Failed to copy permissions from /etc/group to /etc/.#group...: Permission denied").
# usage: tests/integration/fdperm.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "fdperm: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "fdperm: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "fdperm: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/pg" tests/guests/fdperm_guest.c 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin" "$T/rf/tmp" "$T/rf/etc"; cp "$T/pg" "$T/rf/bin/fdperm_guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T" HOME="$T"
"$B/pemu" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "fdperm: install failed"; exit 1; }
out=$(timeout 60 "$B/pemu" login demo /bin/fdperm_guest 2>&1)
echo "$out" | grep -q '^fdperm_guest: all ok$' || { echo "$out"; echo "fdperm: FAILED"; exit 1; }
echo "fdperm: ok"
