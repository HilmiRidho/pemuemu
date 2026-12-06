#!/bin/sh
# Shared memory without the host (src/proot/shm.inc.h): System V shm (shmget / shmat / shmdt / shmctl) and /dev/shm as a guest sees them.
#  1. the whole suite of tests/guests/sysvshm_guest.c prints the SAME lines under pemu as natively: the host kernel is the oracle
#  2. isolation: a segment made on the host is not visible in the guest and the other way round; --host-ipc brings the host's key space back
#  3. /dev/shm is a directory of the session: a file of the host's /dev/shm is not in it; --host-shm gives the host's back
#  4. the session's directories (<tmp>/.pemu-shm-*, .pemu-ipc-*) are gone when the session ends
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically, or the host kernel has no System V shm.  usage: tests/integration/shm.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "shm: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/sysvshm_guest.c 2>/dev/null || { echo "shm: cannot build a static guest, skipping"; exit 0; }
"$T/g" create 0x70650001 >/dev/null 2>&1 || { echo "shm: the host kernel has no System V shm, skipping"; exit 0; }
"$T/g" rm 0x70650001
mkdir -p "$T/rf" "$T/tmp"; cp "$T/g" "$T/rf/g"
rc=0
fail() { echo "shm: $*"; rc=1; }
run() { PEMU_TMPDIR="$T/tmp" timeout 120 "$B/pemu" -r "$T/rf" "$@"; }

# 1. the suite, host vs pemu
"$T/g" > "$T/native" 2>&1
run /g > "$T/pemu" 2>&1
tail -1 "$T/pemu" | grep -qx done || fail "the suite did not finish with 'done':"
diff "$T/native" "$T/pemu" > "$T/diff" || { fail "output differs from the host's (< host, > pemu):"; cat "$T/diff"; }

# 2. isolation
K=0x7065f001
"$T/g" create $K > /dev/null
[ "$(run /g probe $K 2>&1)" = "probe enoent" ] || fail "a segment of the host is visible in the guest"
[ "$(run /g create $K 2>&1)" = "created" ] || fail "the guest cannot use a key that the host uses"
[ "$("$T/g" probe $K)" = "probe found" ] || fail "the host's segment vanished"
"$T/g" rm $K
K2=0x7065f002
run /g create $K2 > /dev/null 2>&1
[ "$("$T/g" probe $K2)" = "probe enoent" ] || { fail "a segment made by the guest is visible on the host"; "$T/g" rm $K2; }
"$T/g" create $K2 > /dev/null
[ "$(run --host-ipc /g probe $K2 2>&1)" = "probe found" ] || fail "--host-ipc: the host's segment is not seen"
"$T/g" rm $K2

# 3. /dev/shm
if [ -d /dev/shm ] && [ -w /dev/shm ]; then
  M=pemu-shm-test-marker-$$; : > "/dev/shm/$M"
  run /g devshm 2>&1 | grep -qx "$M" && fail "a file of the host's /dev/shm is in the guest's /dev/shm"
  run --host-shm /g devshm 2>&1 | grep -qx "$M" || fail "--host-shm: the host's /dev/shm is not seen"
  rm -f "/dev/shm/$M"
else echo "shm: no writable /dev/shm on the host, skipping the /dev/shm isolation check"; fi

# 4. nothing is left behind
left=$(ls -A "$T/tmp" | grep '^\.pemu-\(shm\|ipc\)-' | head -3)
[ -z "$left" ] || fail "session directories left in the temp dir: $left"
[ "$rc" = 0 ] && echo "shm: ok"
exit $rc
