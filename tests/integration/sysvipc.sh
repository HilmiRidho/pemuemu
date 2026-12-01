#!/bin/sh
# System V semaphores, message queues and munmap accounting without the host (src/proot/sysv_ipc.inc.h, src/proot/shm.inc.h), with and without a rootfs.
#  1. tests/guests/sysvipc_guest.c prints the SAME lines under pemu as natively: the host kernel is the oracle (semaphores, message queues, nattch after munmap / mremap)
#  2. the same without a rootfs (pemu PROGRAM): the session is made by the launching pemu all the same
#  3. isolation: semaphores and queues of the host are not visible in the guest (and the other way round); --host-ipc brings the host's key space back
#  4. no rootfs: a child that outlives the launching pemu still finds its session; the directory goes when the last process is gone
#  5. nobody is left to remove the session directory: the last member was killed (SIGKILL) after the launcher left, or the launcher itself was killed.
#     The next pemu that makes a session in the same temp dir removes such a directory; one whose member still lives is left alone
#  6. no descriptor of pemu leaks into the guest through fork: the first open() of a child returns the number the parent gets (the number itself differs by one
#     with a rootfs on the original code too: pemu keeps a descriptor of its own there)
#  7. the session's directories (<tmp>/.pemu-shm-*, .pemu-ipc-*) are gone at the end
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically, or the host kernel has no System V IPC.  usage: tests/integration/sysvipc.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "sysvipc: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/sysvipc_guest.c 2>/dev/null || { echo "sysvipc: cannot build a static guest, skipping"; exit 0; }
"$T/g" sem >/dev/null 2>&1 && "$T/g" msg >/dev/null 2>&1 || { echo "sysvipc: the host kernel has no (usable) System V semaphores / message queues, skipping"; exit 0; }
mkdir -p "$T/rf" "$T/tmp"; cp "$T/g" "$T/rf/g"
rc=0
fail() { echo "sysvipc: $*"; rc=1; }
runr() { PEMU_TMPDIR="$T/tmp" timeout 180 "$B/pemu" -r "$T/rf" "$@"; }       # with a rootfs
runn() { PEMU_TMPDIR="$T/tmp" timeout 180 "$B/pemu" "$@"; }                  # without

# 1 + 2. the suite, host vs pemu
"$T/g" > "$T/native" 2>&1
tail -1 "$T/native" | grep -qx done || fail "the suite does not pass on the host kernel itself (the oracle):"
runr /g > "$T/pemu1" 2>&1
tail -1 "$T/pemu1" | grep -qx done || fail "rootfs: the suite did not finish with 'done':"
diff "$T/native" "$T/pemu1" > "$T/diff" || { fail "rootfs: output differs from the host's (< host, > pemu):"; cat "$T/diff"; }
runn "$T/g" > "$T/pemu2" 2>&1
tail -1 "$T/pemu2" | grep -qx done || fail "no rootfs: the suite did not finish with 'done':"
diff "$T/native" "$T/pemu2" > "$T/diff" || { fail "no rootfs: output differs from the host's (< host, > pemu):"; cat "$T/diff"; }

# 3. isolation (a semaphore set and a queue with the same key on the host and in the guest)
cat > "$T/iso.c" <<'EOC'
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/msg.h>
int main(int c, char **v) {
    key_t k = (key_t) strtol(v[2], NULL, 0); int s, q;
    if (!strcmp(v[1], "create")) { s = semget(k, 1, IPC_CREAT | IPC_EXCL | 0600); q = msgget(k, IPC_CREAT | IPC_EXCL | 0600); printf("%s %s\n", s >= 0 ? "sem-created" : "sem-failed", q >= 0 ? "msg-created" : "msg-failed"); return 0; }
    if (!strcmp(v[1], "probe")) { s = semget(k, 0, 0); q = msgget(k, 0); printf("%s %s\n", s >= 0 ? "sem-found" : "sem-enoent", q >= 0 ? "msg-found" : "msg-enoent"); return 0; }
    s = semget(k, 0, 0); q = msgget(k, 0); if (s >= 0) semctl(s, 0, IPC_RMID); if (q >= 0) msgctl(q, IPC_RMID, NULL); return 0;
}
EOC
gcc -O1 -static -o "$T/iso" "$T/iso.c" 2>/dev/null || { fail "cannot build the isolation helper"; }
cp "$T/iso" "$T/rf/iso"
K=0x7065f201
"$T/iso" create $K >/dev/null
[ "$(runr /iso probe $K)" = "sem-enoent msg-enoent" ] || fail "rootfs: a semaphore set / queue of the host is visible in the guest"
[ "$(runn "$T/iso" probe $K)" = "sem-enoent msg-enoent" ] || fail "no rootfs: a semaphore set / queue of the host is visible in the guest"
[ "$(runr /iso create $K)" = "sem-created msg-created" ] || fail "rootfs: the guest cannot use a key that the host uses"
[ "$("$T/iso" probe $K)" = "sem-found msg-found" ] || fail "the host's objects vanished"
"$T/iso" rm $K
K2=0x7065f202
runr /iso create $K2 >/dev/null 2>&1
[ "$("$T/iso" probe $K2)" = "sem-enoent msg-enoent" ] || { fail "objects made by the guest are visible on the host"; "$T/iso" rm $K2; }
"$T/iso" create $K2 >/dev/null
[ "$(runr --host-ipc /iso probe $K2)" = "sem-found msg-found" ] || fail "--host-ipc: the host's objects are not seen"
"$T/iso" rm $K2

# 4. no rootfs: the child outlives the launching pemu (run several times: it was a race)
n=0; while [ $n -lt 4 ]; do
  n=$((n+1)); rm -f "$T/out"
  runn "$T/g" orphan "$T/out"
  sleep 3
  [ "$(cat "$T/out" 2>/dev/null)" = "child sees 'parent' semop=0 nattch=2" ] || { fail "no rootfs, run $n: the child that outlived the launcher lost its session: '$(cat "$T/out" 2>/dev/null)'"; break; }
done
sleep 1
left=$(ls -A "$T/tmp" | grep '^\.pemu-\(shm\|ipc\)-' | head -3)
[ -z "$left" ] || fail "no rootfs: the session directory stayed after the last process left: $left"

# 5. directories that nobody removed
ipcdirs() { ls -A "$T/tmp" | grep '^\.pemu-ipc-' | wc -l | tr -d ' '; }
trigger() { runn "$T/g" fdnum >/dev/null 2>&1; }            # any run makes a session, and so sweeps the stale ones
# 5a. a member lives, the launcher is gone: the directory must stay, also across a new session
rm -f "$T/pid"; runn "$T/g" daemon "$T/pid"; sleep 1
kid=$(cat "$T/pid" 2>/dev/null)
[ -n "$kid" ] && kill -0 "$kid" 2>/dev/null || fail "5a: the daemon child is not running"
[ "$(ipcdirs)" = 1 ] || fail "5a: the directory of a session with a live member is gone"
trigger
[ "$(ipcdirs)" = 1 ] || fail "5a: a new session swept the directory of a live member"
# 5b. the last member is killed: nobody removes the directory ...
kill -9 "$kid" 2>/dev/null; sleep 1
[ "$(ipcdirs)" = 1 ] || fail "5b: expected the directory of the dead session to be left (nothing could remove it), found $(ipcdirs)"
# ... and the next session does
trigger
[ "$(ipcdirs)" = 0 ] || fail "5b: the next session did not sweep the directory of the killed one"
# 5c. the launcher itself is killed
runn "$T/g" hang & hp=$!; sleep 1
[ "$(ipcdirs)" = 1 ] || fail "5c: no session directory while the guest runs"
lp=$(ls -A "$T/tmp" | sed -n 's/^\.pemu-ipc-[0-9]*-//p' | head -1)      # the directory is named after the launching pemu, which is not $hp (that is timeout(1))
[ -n "$lp" ] && kill -9 "$lp" 2>/dev/null
kill -9 $hp 2>/dev/null; wait $hp 2>/dev/null; sleep 0.5
trigger
[ "$(ipcdirs)" = 0 ] || fail "5c: the next session did not sweep the directory of the killed launcher"

# 6. descriptors: a child's first open() == its parent's, with and without a rootfs
fdcheck() {   # $1 label, rest: the command
  l=$1; shift
  "$@" > "$T/fd" 2>&1
  c=$(sed -n 's/^child first fd //p' "$T/fd"); p=$(sed -n 's/^parent first fd //p' "$T/fd")
  { [ -n "$c" ] && [ "$c" = "$p" ]; } || fail "$l: a descriptor leaked into the forked child (child's first fd '$c', parent's '$p')"
}
fdcheck "rootfs" runr /g fdnum
fdcheck "no rootfs" runn "$T/g" fdnum
"$T/g" fdnum > "$T/fd"; [ "$(sed -n 's/^child first fd //p' "$T/fd")" = "$(sed -n 's/^parent first fd //p' "$T/fd")" ] || fail "the host itself disagrees: the check is wrong"

# 7. nothing is left behind
left=$(ls -A "$T/tmp" | grep '^\.pemu-\(shm\|ipc\)-' | head -3)
[ -z "$left" ] || fail "session directories left in the temp dir: $left"
[ "$rc" = 0 ] && echo "sysvipc: ok"
exit $rc
