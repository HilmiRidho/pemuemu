#!/bin/sh
# Inside `pemu login` (an emulated PID namespace) /proc/sys/kernel/pid_max, /proc/sys/kernel/ns_last_pid and /proc/sys/vm/memfd_noexec are the
# namespace's own (pns_proc_file, src/os/linux/pidns.inc.h); with --host-pids they are the host's files.  ns_last_pid can be written.  usage: tests/integration/pidns_sysctl.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "pidns_sysctl: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "pidns_sysctl: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home"
for c in sh cat; do
    p=$(command -v $c); cp -L "$p" "$T/rf/bin/$c" || skip "cannot copy $c"
    for l in $(ldd "$p" 2>/dev/null | grep -o '/[^ )]*'); do mkdir -p "$T/rf$(dirname "$l")"; cp -L "$l" "$T/rf$l"; done
done
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 256M >/dev/null 2>&1 || skip "cannot build the image"
cat > "$T/rf.sh" <<'EOS'
echo "pid_max=$(cat /proc/sys/kernel/pid_max)"
echo "last=$(cat /proc/sys/kernel/ns_last_pid)"      # sh is 2, the cat of this line 3
echo "last2=$(cat /proc/sys/kernel/ns_last_pid)"     # one more task in between: 5 ($(...) forks, then cat)
echo "noexec=$(cat /proc/sys/vm/memfd_noexec)"
( echo x > /proc/sys/kernel/ns_last_pid ) 2>/dev/null && echo "FAIL ns_last_pid accepts text"
( echo 99999999 > /proc/sys/kernel/ns_last_pid ) 2>/dev/null && echo "FAIL ns_last_pid accepts a number above pid_max"
echo 6999 > /proc/sys/kernel/ns_last_pid || echo "FAIL ns_last_pid write"
echo "child=$(sh -c 'echo $$')"                       # the next task gets 7000 ($(...) forks, then sh)
echo "after=$(cat /proc/sys/kernel/ns_last_pid)"
echo 1000 > /proc/sys/kernel/pid_max || echo "FAIL pid_max write"
echo "pmax=$(cat /proc/sys/kernel/pid_max)"
( echo 300 > /proc/sys/kernel/pid_max ) 2>/dev/null && echo "FAIL pid_max accepts a value inside the reserved range"
( echo 5000000 > /proc/sys/kernel/pid_max ) 2>/dev/null && echo "FAIL pid_max accepts a value above PID_MAX_LIMIT"
echo 1000 > /proc/sys/kernel/ns_last_pid || echo "FAIL ns_last_pid rejects pid_max"
echo 2000 > /proc/sys/kernel/pid_max || echo "FAIL pid_max cannot be raised again"
echo 1000 > /proc/sys/kernel/pid_max
echo 999 > /proc/sys/kernel/ns_last_pid
echo "wrapped=$(sh -c 'echo $$')"                     # 1000 is not a number any more: the counter wraps to the reserved limit, 300
exit 0
EOS
rc=0
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T:/mnt" /bin/sh /mnt/rf.sh 2>/dev/null)
echo "$out" | grep -q '^pid_max=4194304$' || { echo "pidns_sysctl: pid_max: FAILED"; rc=1; }
echo "$out" | grep -q '^noexec=0$' || { echo "pidns_sysctl: memfd_noexec: FAILED"; rc=1; }
l1=$(echo "$out" | sed -n 's/^last=//p'); l2=$(echo "$out" | sed -n 's/^last2=//p')
[ "${l1:-0}" -ge 3 ] && [ "${l2:-0}" -gt "${l1:-0}" ] || { echo "pidns_sysctl: ns_last_pid: FAILED ($l1, $l2)"; rc=1; }
c=$(echo "$out" | sed -n 's/^child=//p'); a=$(echo "$out" | sed -n 's/^after=//p')
[ "${c:-0}" -ge 7000 ] && [ "${c:-0}" -lt 7010 ] && [ "${a:-0}" -ge "${c:-0}" ] && [ "${a:-0}" -lt 7020 ] || { echo "pidns_sysctl: ns_last_pid write: FAILED (child $c, after $a)"; rc=1; }
[ "$(echo "$out" | sed -n 's/^pmax=//p')" = 1000 ] || { echo "pidns_sysctl: pid_max write: FAILED"; rc=1; }
w=$(echo "$out" | sed -n 's/^wrapped=//p')
[ "${w:-0}" -ge 300 ] && [ "${w:-0}" -lt 330 ] || { echo "pidns_sysctl: pid_max wrap: FAILED ($w)"; rc=1; }
echo "$out" | grep -q FAIL && { echo "pidns_sysctl: FAILED"; rc=1; }
[ $rc = 0 ] || echo "$out"
# a fake non-root user may not write it
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -i 1000:1000 /bin/sh -c 'echo 5 > /proc/sys/kernel/ns_last_pid && echo FAIL' 2>/dev/null)
[ -z "$out" ] || { echo "pidns_sysctl: ns_last_pid as a fake non-root user: FAILED ($out)"; rc=1; }
# vm/memfd_noexec is writable by fake root and changes memfd_create
if gcc -O1 -static -o "$T/mf" tests/guests/memfd_noexec_guest.c 2>/dev/null; then
    out=$(HOME="$T/home" timeout 60 "$B/pemu" login t -b "$T:/mnt" /mnt/mf 2>&1)
    [ "$out" = "memfd_noexec: ok" ] || { echo "pidns_sysctl: memfd_noexec write: FAILED"; echo "$out"; rc=1; }
else echo "pidns_sysctl: no static C guest, memfd_noexec write not tested"; fi
# the initial namespace (--host-pids) keeps the host's value
h=$(cat /proc/sys/kernel/pid_max)
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t --host-pids -b "$T:/mnt" /bin/sh -c 'cat /proc/sys/kernel/pid_max' 2>/dev/null)
[ "$out" = "$h" ] || { echo "pidns_sysctl: --host-pids pid_max: FAILED ($out, host $h)"; rc=1; }
[ $rc = 0 ] && echo "pidns_sysctl: ok"
exit $rc
