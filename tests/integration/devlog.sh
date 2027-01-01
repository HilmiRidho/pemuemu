#!/bin/sh
# /dev/log in `pemu login` on a host that has none: a real datagram socket, PEMU_SYSLOG, takeover by a guest daemon, execve.
# x86_64 host, static gcc.  usage: tests/integration/devlog.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "devlog: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "devlog: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "devlog: x86_64 host required, skipping"; exit 0; }
[ ! -e /dev/log ] || skip "the host has its own /dev/log"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/dev" "$T/rf/proc"
gcc -O1 -static -o "$T/rf/bin/devlog" tests/guests/devlog_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
"$B/pemu" install dl "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "devlog: install failed"; exit 1; }
out=$(PEMU_SYSLOG="$T/syslog" timeout 90 "$B/pemu" login dl -- /bin/devlog 2>&1 </dev/null)
case "$out" in *"devlog: all ok"*) ;; *) echo "devlog: FAILED:"; echo "$out"; exit 1 ;; esac
for m in connected sendto; do grep -qx "<14>$m" "$T/syslog" || { echo "devlog: FAILED: $m not in PEMU_SYSLOG"; exit 1; }; done
[ ! -e /dev/log ] || { echo "devlog: FAILED: the host got a /dev/log"; exit 1; }
echo "devlog: ok"
