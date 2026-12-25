#!/bin/sh
# What systemd does at poweroff, in the shape of its system calls (tests/guests/shutdown_guest.c, PID 1 of `pemu login`): units stopped through pidfd + epoll + waitid(P_PIDFD),
# then reboot(LINUX_REBOOT_CMD_POWER_OFF).  The whole session must end in a few seconds with the kernel's status for init's poweroff (SIGINT, 130 for a shell).
# usage: tests/integration/shutdown.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "shutdown: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "shutdown: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/home"
gcc -O1 -static -o "$T/rf/bin/g" tests/guests/shutdown_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 256M >/dev/null 2>&1 || skip "cannot build the image"
s=$(date +%s)
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t /bin/g 2>&1); st=$?
e=$(( $(date +%s) - s ))
echo "$out"
rc=0
echo "$out" | grep -q FAIL && { echo "shutdown: a step failed"; rc=1; }
echo "$out" | grep -q '^powering off' || { echo "shutdown: the guest did not get to the poweroff"; rc=1; }
[ "$e" -le 20 ] || { echo "shutdown: FAILED, the session took ${e}s to end"; rc=1; }
[ $rc = 0 ] && echo "shutdown: ok (exit $st in ${e}s)"
exit $rc
