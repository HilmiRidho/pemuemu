#!/bin/sh
# PID namespaces (src/os/linux/pidns.inc.h): numbering, init, orphans, signals, wait, /proc, clone / unshare / setns / reboot, without and
# with a rootfs.  Every line of the guests must be "ok".  usage: tests/integration/pidns.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "pidns: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf"
gcc -O1 -static -pthread -DUNDER_PEMU -o "$T/rf/g1" tests/guests/pidns_guest.c 2>/dev/null && gcc -O1 -static -o "$T/rf/g2" tests/guests/pidns2_guest.c 2>/dev/null && gcc -O1 -static -o "$T/rf/g3" tests/guests/pidns3_guest.c 2>/dev/null &&
    gcc -O1 -static -o "$T/rf/g4" tests/guests/pidns4_guest.c 2>/dev/null && gcc -O1 -static -o "$T/rf/rb" tests/guests/pidns_reboot_guest.c 2>/dev/null ||
    { echo "pidns: cannot build a static guest, skipping"; exit 0; }
rc=0
check() {   # $1 label, $2 expected number of ok lines, rest: command
    l=$1; want=$2; shift 2
    out=$(timeout 90 "$@" 2>&1); st=$?
    n=$(printf '%s\n' "$out" | grep -c '^ok ')
    if [ $st = 0 ] && [ "$n" = "$want" ] && ! printf '%s\n' "$out" | grep -q '^FAIL'; then echo "pidns $l: ok"
    else echo "pidns $l: FAILED (exit $st, $n of $want ok)"; printf '%s\n' "$out" | grep -v '^ok '; rc=1; fi
}
check "one namespace" 32 "$B/pemu" --root-id "$T/rf/g1"
check "clone, exec, setns" 8 "$B/pemu" --root-id "$T/rf/g2"
check "clone3 set_tid" 10 "$B/pemu" --root-id "$T/rf/g3"
check "signalfd, SysV IPC, pidfd" 20 "$B/pemu" --root-id "$T/rf/g4"
check "one namespace in a rootfs" 32 "$B/pemu" -r "$T/rf" --root-id -b /proc /g1
check "clone, exec, setns in a rootfs" 8 "$B/pemu" -r "$T/rf" --root-id -b /proc /g2
check "clone3 set_tid in a rootfs" 10 "$B/pemu" -r "$T/rf" --root-id -b /proc /g3
check "signalfd, SysV IPC, pidfd in a rootfs" 20 "$B/pemu" -r "$T/rf" --root-id -b /proc /g4
check "reboot siginfo" 1 "$B/pemu" --root-id "$T/rf/rb"
check "reboot siginfo in a rootfs" 1 "$B/pemu" -r "$T/rf" --root-id -b /proc /rb
# without (fake) root it is refused, as for an unprivileged process
if [ "$(id -u)" != 0 ]; then
    "$B/pemu" "$T/rf/g1" 2>&1 | grep -q '^FAIL unshare(CLONE_NEWPID).*Operation not permitted' || { echo "pidns: unshare without root must be EPERM"; rc=1; }
fi
exit $rc
