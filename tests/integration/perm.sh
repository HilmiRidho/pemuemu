#!/bin/sh
# File permissions of the image rootfs for a fake non-root user (src/proot/image_vfs.inc.h: vfs_perm and friends), x86_64 guest under pemu on an x86_64 host:
#   pemu login -i 1000:1000   and   setuid(1000) inside the guest   are held to the mode bits (EACCES / EPERM);   fake root and the default are not.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/perm.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "perm: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "perm: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "perm: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/pg" tests/guests/perm_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin" "$R/etc" "$R/priv" "$R/wd" "$R/tmp"
cp "$T/pg" "$R/bin/perm_guest"
echo pub > "$R/etc/pub"; echo secret > "$R/etc/secret"; echo world > "$R/etc/world"; echo f > "$R/priv/f"; echo v > "$R/wd/victim"; echo m > "$R/wd/mv"; echo r > "$R/tmp/rootfile"
chmod 0644 "$R/etc/pub"; chmod 0600 "$R/etc/secret"; chmod 0666 "$R/etc/world"; chmod 0700 "$R/priv"; chmod 0755 "$R/wd" "$R/bin/perm_guest"; chmod 1777 "$R/tmp"
tar -C "$R" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "perm: $1"; rc=1; }
P="$B/pemu"
run() {   # name, then the login options and the command; every run gets a fresh image (the root run deletes files)
    name=$1; shift
    rm -f "$T/rootfs/perm.img"
    "$P" install perm "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
    out=$(timeout 60 "$P" login perm "$@" 2>&1); echo "$out" | grep -q '^perm_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "$name"; }
}
run "fake root (default)"             /bin/perm_guest root
run "fake user, login -i 1000:1000"   -i 1000:1000 /bin/perm_guest user
run "setuid(1000) inside the guest"   /bin/perm_guest drop
[ $rc = 0 ] && echo "perm: ok"
exit $rc
