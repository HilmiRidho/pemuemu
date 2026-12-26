#!/bin/sh
# What systemd (pemu login NAME -- /sbin/init) needs from an image rootfs, three things that failed at boot:
#   - /proc/self/fdinfo/<pidfd> answers with the numbers of the reader's PID namespace ("Can't determine if process N is our child"; the units then hung)
#   - mount --bind of a file of the image over another one ("Failed to mount /run/machine-id on /etc/machine-id") and the read-only bind remount
#   - AF_UNIX sockets of an earlier boot do not make bind() fail with "Address already in use": the next session starts with none
# x86_64 host, plain gcc + static libc.  usage: tests/integration/systemd_boot.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "systemd_boot: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "systemd_boot: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "systemd_boot: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/run" "$T/rf/etc" "$T/rf/proc"
gcc -O1 -static -o "$T/rf/bin/sb" tests/guests/systemd_boot_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
P="$B/pemu"; rc=0
fail() { echo "systemd_boot: $1"; rc=1; }
"$P" install sd "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
for mode in pidfd bind xattr; do
    out=$(timeout 90 "$P" login sd /bin/sb $mode 2>&1)
    echo "$out" | grep -q '^systemd_boot: all ok$' && ! echo "$out" | grep -q '^FAIL' || { echo "$out" | grep -v '^ok '; fail "$mode"; }
done
# a PID namespace of its own, so the numbers differ from the host's
out=$(timeout 90 "$P" login sd -- /bin/sb pidfd 2>&1)
echo "$out" | grep -q '^systemd_boot: all ok$' || { echo "$out" | grep -v '^ok '; fail "pidfd (login --)"; }
out=$(timeout 90 "$P" login sd /bin/sb sock 2>&1)
echo "$out" | grep -q '^systemd_boot: all ok$' || { echo "$out" | grep -v '^ok '; fail "first bind"; }
n=$(find "$T/rootfs"/.sd.run -type s 2>/dev/null | wc -l)
[ "$n" = 0 ] || fail "$n socket file(s) left below the run directory after the last session"
# a leftover of a crashed boot (made by hand) must not break the next session either
mkdir -p "$T/rootfs/.sd.run/run/systemd"
python3 -I -c "import socket,sys; s=socket.socket(socket.AF_UNIX); s.bind(sys.argv[1])" "$T/rootfs/.sd.run/run/systemd/private" 2>/dev/null || skip "python3 cannot make a socket"
[ -S "$T/rootfs/.sd.run/run/systemd/private" ] || fail "test setup: no leftover socket"
out=$(timeout 90 "$P" login sd /bin/sb sock2 2>&1)
echo "$out" | grep -q '^systemd_boot: all ok$' || { echo "$out" | grep -v '^ok '; fail "bind after a leftover socket"; }
[ "$rc" = 0 ] && echo "systemd_boot: ok"
exit $rc
