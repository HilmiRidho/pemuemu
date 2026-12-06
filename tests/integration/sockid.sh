#!/bin/sh
# Sockets of an image rootfs, as a desktop session needs them (x86_64 guest under pemu, x86_64 host, plain gcc + static libc):
#   - unlink()/rm of a socket left by an earlier run works and the path can be bound again (else dbus-daemon: "Address already in use" for ever);
#   - SO_PEERCRED shows the peer's fake uid: a session bus where client and daemon both run as a normal user (AUTH EXTERNAL), and a daemon that dropped
#     privileges (dbus-daemon -> messagebus) still sees a root client as 0.  Run twice on the same image: the second run starts with the first one's sockets.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/sockid.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "sockid: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "sockid: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "sockid: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/sockid_guest.c 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin" "$T/rf/tmp"; cp "$T/g" "$T/rf/bin/sockid"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T" HOME="$T"
P="$B/pemu"
"$P" install sid "$T/rf.tar" 32M >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "sockid: install failed"; exit 1; }
rc=0
for run in 1 2; do
    out=$(timeout 120 "$P" login sid /bin/sockid 2>&1)
    [ "$out" = ok ] || { echo "sockid: run $run:"; echo "$out"; rc=1; }
done
[ $rc = 0 ] && echo "sockid: ok"
exit $rc
