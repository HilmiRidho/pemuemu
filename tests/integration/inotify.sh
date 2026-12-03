#!/bin/sh
# inotify on an image rootfs (src/proot/image_notify.inc.h): the host kernel never sees a file of the image change, so pemu itself says what changed.
# Without it a desktop (GIO / Qt) never learns that a package added a .desktop file to /usr/share/applications or that a file went to the trash:
# the application menu and the trash stay as they were until the desktop is restarted.
#   local   one process watches and changes, every event is checked (create / write / close / rename / chmod / link / unlink / ONESHOT / rm_watch ...)
#   fork    the changes are made by a child process (apt, dpkg: an emitter is not the watcher), the trash scenario, a dead watcher does not hurt
#   burst   200 files faster than the reader: all events, or an honest IN_Q_OVERFLOW, never silence
#   two sessions of one image: one watches, the other changes (the watch table is shared between the processes of every session)
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/inotify.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "inotify: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "inotify: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "inotify: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/ig" tests/guests/inotify_guest.c 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin" "$T/rf/etc" "$T/rf/d"; cp "$T/ig" "$T/rf/bin/inotify_guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "inotify: $1"; rc=1; }
P="$B/pemu"
"$P" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }

# the guest's own checks.  A fresh session for each: the first starts the watch table, the others find it
for m in local fork burst; do
    out=$(timeout 120 "$P" login demo /bin/inotify_guest $m 2>&1)
    echo "$out" | grep -q '^inotify_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "login demo: inotify_guest $m"; }
done

# two sessions of one image: the first watches /d (and waits), the second makes the changes
"$P" login demo /bin/inotify_guest watch /d 7 >"$T/watch.out" 2>&1 & wp=$!
n=0; while [ $n -lt 100 ]; do grep -q '^watching$' "$T/watch.out" 2>/dev/null && break; sleep 0.1; n=$((n+1)); done
grep -q '^watching$' "$T/watch.out" || { cat "$T/watch.out"; fail "the watching session did not start"; }
timeout 60 "$P" login demo /bin/inotify_guest change /d >"$T/change.out" 2>&1 || { cat "$T/change.out"; fail "the changing session failed"; }
n=0; while [ $n -lt 100 ] && kill -0 "$wp" 2>/dev/null; do sleep 0.1; n=$((n+1)); done
kill "$wp" 2>/dev/null; wait "$wp" 2>/dev/null
# create (0x100) one, write (0x2), close (0x8), rename: moved from (0x40) one, moved to (0x80) two, chmod (0x4) two, unlink (0x200) two
printf 'watching\n0x100 one\n0x2 one\n0x8 one\n0x40 one\n0x80 two\n0x4 two\n0x200 two\n' > "$T/want"
cmp -s "$T/watch.out" "$T/want" || { echo "--- got"; cat "$T/watch.out"; echo "--- wanted"; cat "$T/want"; fail "the events of the other session"; }

# another image: its own table and its own socket names, nothing of the first one's watches or instances
"$P" install demo2 "$T/rf.tar" --size 32 >"$T/inst2.out" 2>&1 || { cat "$T/inst2.out"; fail "install of the second image failed"; }
out=$(timeout 120 "$P" login demo2 /bin/inotify_guest local 2>&1)
echo "$out" | grep -q '^inotify_guest: all ok$' || { echo "$out" | grep -v '^ok'; fail "login demo2: inotify_guest local"; }

# the file system must still be consistent
if command -v e2fsck >/dev/null 2>&1; then
    e2fsck -fn "$T/rootfs/demo.img" >"$T/fsck.out" 2>&1 || { cat "$T/fsck.out"; fail "e2fsck found errors in demo.img"; }
else echo "inotify: e2fsck missing, the file system check was skipped"; fi
[ $rc = 0 ] && echo "inotify: ok"
exit $rc
