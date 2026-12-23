#!/bin/sh
# `pemu login` runs in its own PID namespace (pns_session, src/os/linux/pidns.inc.h): the guest sees no host process, pemu's init is
# number 1, the command is number 2; --host-pids restores host numbering.  usage: tests/integration/pidns_login.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "pidns_login: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "pidns_login: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); V=; trap '[ -n "$V" ] && kill $V 2>/dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home"
for c in sh cat ls ln; do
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
cat /proc/1/environ >/dev/null 2>&1 && echo "FAIL init environment readable"
echo "init=$(cat /proc/1/cmdline)"
kill -9 1; echo alive
exit 7
EOS
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T:/mnt" /bin/sh /mnt/rf.sh $V 2>/dev/null); st=$?
want='self=2 ppid=1
init=pemu-init
alive'
rc=0
[ "$st" = 7 ] && [ "$out" = "$want" ] || { echo "pidns_login: FAILED (exit $st)"; echo "$out"; rc=1; }
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t --host-pids /bin/sh -c 'echo $$' 2>/dev/null)
[ "${out:-0}" -gt 2 ] || { echo "pidns_login: --host-pids: FAILED ($out)"; rc=1; }
# PI / robust mutexes, reboot, loadavg, sysinfo, environment
gcc -O1 -static -pthread -o "$T/f" tests/guests/pidns_futex_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T:/mnt" /mnt/f 2>&1) || { echo "pidns_login: futex guest: FAILED"; echo "$out"; rc=1; }
gcc -O1 -static -o "$T/um" tests/guests/unshare_mnt_guest.c 2>/dev/null || skip "cannot build a static guest"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -b "$T:/mnt" /mnt/um 2>&1)
[ "$out" = "unshare_mnt: ok" ] || { echo "pidns_login: unshare(CLONE_NEWNS): FAILED"; echo "$out"; rc=1; }
[ $rc = 0 ] && echo "pidns_login: ok"
exit $rc
