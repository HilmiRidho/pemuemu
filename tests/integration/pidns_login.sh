#!/bin/sh
# `pemu login` runs in its own PID namespace (pns_session, src/os/linux/pidns.inc.h): the guest sees no host process, a small init is
# number 1 and the command number 2 (--no-init: the command is number 1); --host-pids restores host numbering.  usage: tests/integration/pidns_login.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "pidns_login: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "pidns_login: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); V=; trap '[ -n "$V" ] && kill $V 2>/dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home"
for c in sh cat ls ln sleep; do
    p=$(command -v $c); cp -L "$p" "$T/rf/bin/$c" || skip "cannot copy $c"
    for l in $(ldd "$p" 2>/dev/null | grep -o '/[^ )]*'); do mkdir -p "$T/rf$(dirname "$l")"; cp -L "$l" "$T/rf$l"; done
done
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 256M >/dev/null 2>&1 || skip "cannot build the image"
sleep 60 & V=$!
cat > "$T/rf.sh" <<'EOS'
V=$1
echo "self=$$ ppid=$PPID"
[ -e /proc/$V ] && echo "FAIL host pid listed"
kill -0 $V 2>/dev/null && echo "FAIL host pid signalled"
ln -s /proc/$V/status /tmp/l; cat /tmp/l >/dev/null 2>&1 && echo "FAIL host pid through a symlink"
cd /proc/self; cat ../$V/status >/dev/null 2>&1 && echo "FAIL host pid through .."
kill -9 1; kill -TERM $$; echo alive
exit 7
EOS
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t --no-init -b "$T:/mnt" /bin/sh /mnt/rf.sh $V 2>/dev/null); st=$?
want='self=1 ppid=0
alive'
rc=0
[ "$st" = 7 ] && [ "$out" = "$want" ] || { echo "pidns_login: FAILED (exit $st)"; echo "$out"; rc=1; }
# default: a small init is number 1, the command is number 2 and an ordinary process (SIGTERM at SIG_DFL ends it)
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t /bin/sh -c 'echo $$ $PPID; kill -TERM $$; echo alive' 2>/dev/null); st=$?
[ "$st" = 143 ] && [ "$out" = "2 1" ] || { echo "pidns_login: default init: FAILED (exit $st, $out)"; rc=1; }
# the default init passes the waiting pemu's signals on to the command (timeout --foreground: the signal reaches pemu only, not the command through the process group)
HOME="$T/home" timeout --foreground 60 "$B/pemu" login t /bin/sh -c 'trap "exit 5" TERM; echo up; i=0; while [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done' >"$T/fw" 2>/dev/null & W=$!
i=0; while [ $i -lt 300 ] && ! grep -q up "$T/fw" 2>/dev/null; do sleep 0.1; i=$((i+1)); done
kill -TERM $W 2>/dev/null; wait $W; st=$?
[ "$st" = 5 ] || { echo "pidns_login: default init signal forwarding: FAILED (exit $st)"; rc=1; }
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t --host-pids /bin/sh -c 'echo $$' 2>/dev/null)
[ "${out:-0}" -gt 2 ] || { echo "pidns_login: --host-pids: FAILED ($out)"; rc=1; }
# PI / robust mutexes, loadavg, sysinfo, environment
gcc -O1 -static -pthread -o "$T/f" tests/guests/pidns_futex_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T:/mnt" /mnt/f 2>&1) || { echo "pidns_login: futex guest: FAILED"; echo "$out"; rc=1; }
gcc -O1 -static -o "$T/um" tests/guests/unshare_mnt_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -b "$T:/mnt" /mnt/um 2>&1)
[ "$out" = "unshare_mnt: ok" ] || { echo "pidns_login: unshare(CLONE_NEWNS): FAILED"; echo "$out"; rc=1; }
# SIGCHLD siginfo of a nested init ended by reboot(2), seen from inside a namespace
gcc -O1 -static -o "$T/rb" tests/guests/pidns_reboot_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -b "$T:/mnt" /mnt/rb 2>&1)
[ "$out" = "ok reboot siginfo" ] || { echo "pidns_login: reboot siginfo: FAILED"; echo "$out"; rc=1; }
# the rules for the command as init
gcc -O1 -static -pthread -o "$T/p1" tests/guests/pidns_init_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t --no-init -b "$T:/mnt" /mnt/p1 2>&1); st=$?
[ "$st" = 0 ] && [ "$out" = "pid1: ok" ] || { echo "pidns_login: init rules: FAILED (exit $st)"; echo "$out"; rc=1; }
# a host SIGTERM (forwarded by the waiting pemu) is dropped by an init without a handler; the command's exit status comes through
HOME="$T/home" timeout 60 "$B/pemu" login t --no-init -b "$T:/mnt" /mnt/p1 wait >"$T/up" 2>/dev/null & W=$!
i=0; while [ $i -lt 300 ] && ! grep -q up "$T/up" 2>/dev/null; do sleep 0.1; i=$((i+1)); done
# $W is timeout(1): it passes the SIGTERM on to pemu
kill -TERM $W 2>/dev/null; wait $W; st=$?
[ "$st" = 9 ] || { echo "pidns_login: init with host SIGTERM: FAILED (exit $st)"; rc=1; }
HOME="$T/home" timeout 60 "$B/pemu" login t --no-init -b "$T:/mnt" /mnt/p1 reboot >/dev/null 2>&1; st=$?
[ "$st" = 129 ] || { echo "pidns_login: reboot by init: FAILED (exit $st)"; rc=1; }
for m in mainexit:11 lastexit:5; do
    HOME="$T/home" timeout 60 "$B/pemu" login t --no-init -b "$T:/mnt" /mnt/p1 ${m%:*} >/dev/null 2>&1; st=$?
    [ "$st" = ${m#*:} ] || { echo "pidns_login: init ${m%:*}: FAILED (exit $st)"; rc=1; }
done
# pemu started with SIGCHLD ignored still reports the command's status (mini init and --no-init)
if command -v python3 >/dev/null; then
    for o in --init-default --no-init; do
        [ $o = --init-default ] && o=
        HOME="$T/home" timeout 60 python3 -c 'import os,signal,sys; signal.signal(signal.SIGCHLD,signal.SIG_IGN); os.execv(sys.argv[1],sys.argv[1:])' "$B/pemu" login t $o /bin/sh -c 'exit 7' >/dev/null 2>&1; st=$?
        [ "$st" = 7 ] || { echo "pidns_login: SIGCHLD ignored ${o:-default init}: FAILED (exit $st)"; rc=1; }
    done
fi
[ $rc = 0 ] && echo "pidns_login: ok"
exit $rc
