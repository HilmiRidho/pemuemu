#!/bin/sh
# Capabilities of other processes and per thread under a fake root (src/proot/fake_cap.inc.h): capget(pid) of a child / another thread, a thread's own sets,
# the setxid broadcast, and (inside a PID namespace) the Cap* lines of /proc/<pid>/status of another process.  Every line of the guest must be "ok".
# x86_64 host, plain gcc, run as an unprivileged user (as real root the host does not refuse the chown).  Skips otherwise.
# usage: tests/integration/caps4.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "caps4: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -pthread -o "$T/g" tests/guests/caps4_guest.c 2>/dev/null || { echo "caps4: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/tmp"; : > "$T/f"; chmod -R a+rwX "$T"; chmod 777 "$T/tmp"; export PEMU_TMPDIR="$T/tmp"
if [ "$(id -u)" = 0 ]; then
    command -v setpriv >/dev/null 2>&1 || { echo "caps4: setpriv missing, skipping"; exit 0; }
    RUN="setpriv --reuid=1000 --regid=1000 --clear-groups"
    cp "$B/pemu" "$T/pemu"; chmod 755 "$T/pemu"; P="$T/pemu"
else RUN=""; P="$B/pemu"; fi
rc=0
check() {   # $1 label, $2 expected number of ok lines, rest: guest arguments
    l=$1; want=$2; shift 2
    out=$($RUN timeout 20 "$P" --root-id "$T/g" "$@" 2>&1); st=$?
    n=$(printf '%s\n' "$out" | grep -c '^ok ')
    if [ $st = 0 ] && [ "$n" = "$want" ] && ! printf '%s\n' "$out" | grep -q '^FAIL'; then echo "caps4 $l: ok"
    else echo "caps4 $l: FAILED (exit $st, $n of $want ok)"; printf '%s\n' "$out" | grep -v '^ok '; rc=1; fi
}
check "other process, threads" 20 plain "$T/f"
check "setxid broadcast" 2 setxid "$T/f"
check "PID namespace, /proc/<pid>/status" 8 ns "$T/f"
exit $rc
