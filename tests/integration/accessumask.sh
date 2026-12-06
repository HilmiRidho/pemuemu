#!/bin/sh
# Two image-rootfs regressions, x86_64 guest under pemu on an x86_64 host (guest: tests/guests/accessumask_guest.c):
#   - access() / faccessat() answer like open() for a fake non-root user (R_OK / W_OK / X_OK; apt: "mkstemp (13: Permission denied)" on /var/cache/apt);
#   - bind() of an AF_UNIX socket under umask 0177 (ssh-agent): the host mirror directory of the socket must be 0700, not 0600
#     ("unix_listener: cannot bind to path /tmp/ssh-XXXXXX/agent.N: Permission denied"), and one left 0600 by an older pemu is repaired.
# The mode of the mirror directory is checked directly, so the test also fails when the host user is root (root ignores the mode bits).
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/accessumask.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "accessumask: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "accessumask: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "accessumask: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/ag" tests/guests/accessumask_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin" "$R/etc" "$R/priv" "$R/wd" "$R/tmp"
cp "$T/ag" "$R/bin/accessumask_guest"
echo pub > "$R/etc/pub"; echo secret > "$R/etc/secret"
chmod 0644 "$R/etc/pub"; chmod 0600 "$R/etc/secret"; chmod 0700 "$R/priv"; chmod 0755 "$R/wd" "$R/bin/accessumask_guest"; chmod 1777 "$R/tmp"
tar -C "$R" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "accessumask: $1"; rc=1; }
P="$B/pemu"
fresh() { rm -rf "$T/rootfs"; "$P" install am "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }; }
run() {   # name, then the login options and the command
    name=$1; shift
    out=$(timeout 60 "$P" login am "$@" 2>&1); echo "$out" | grep -q '^accessumask_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "$name"; }
}
mirror() { find "$T/rootfs" -type d -name ssh-AAAA 2>/dev/null | head -n 1; }
mode() { stat -c %a "$1" 2>/dev/null; }

fresh; run "fake root (default)"           /bin/accessumask_guest root
fresh; run "fake user, login -i 1000:1000" -i 1000:1000 /bin/accessumask_guest user

# the host directory that stands for /tmp/ssh-AAAA must be usable by its owner whatever the guest's umask was
fresh; run "bind under umask 0177" /bin/accessumask_guest bind
D=$(mirror)
if [ -z "$D" ]; then fail "no mirror directory of /tmp/ssh-AAAA found below the run folder"
else
    [ "$(mode "$D")" = 700 ] || fail "mirror directory has mode $(mode "$D"), expected 700 (the umask of the guest took bits from it)"
    # a directory made 0600 by an older pemu: the next bind repairs it
    chmod 0600 "$D"
    run "bind into a mirror directory left 0600" /bin/accessumask_guest bind
    [ "$(mode "$D")" = 700 ] || fail "a 0600 mirror directory was not repaired (mode $(mode "$D"))"
fi
[ $rc = 0 ] && echo "accessumask: ok"
exit $rc
