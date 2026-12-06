#!/bin/sh
# Supplementary groups of the fake identity (src/proot/state.inc.h, fake_id / syscall.inc.h): x86_64 guest under pemu on an x86_64 host.
#   setgroups / getgroups are recorded per process (fork and execve keep them), need fake root, and count as the group class for the file permissions of an image rootfs.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/groups.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "groups: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "groups: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "groups: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/gg" tests/guests/groups_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin" "$R/etc" "$R/tmp" "$R/proc"
cp "$T/gg" "$R/bin/groups_guest"; chmod 755 "$R/bin/groups_guest"
echo g > "$R/etc/gfile"; chmod 0640 "$R/etc/gfile"
command -v python3 >/dev/null 2>&1 || skip "python3 missing"
# the image: everything owned by 0:0 except /etc/gfile, root:100 with mode 0640
python3 -I - "$R" "$T/rf.tar" <<'PY' || skip "cannot make the tar"
import os, sys, tarfile
root, out = sys.argv[1], sys.argv[2]
def fix(ti):
    ti.uid = 0; ti.gid = 100 if ti.name.endswith("etc/gfile") else 0; ti.uname = ti.gname = ""; return ti
with tarfile.open(out, "w") as t: t.add(root, arcname=".", filter=fix)
PY
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
P="$B/pemu"; rc=0
fail() { echo "groups: $1"; rc=1; }
exp='parent: n=2 100 200
child: n=2 100 200
exec: n=2 100 200
unprivileged setgroups: Operation not permitted
after: n=2 100 200'
out=$(timeout 60 "$P" -r "$R" --root-id --no-default-binds /bin/groups_guest 2>&1)
[ "$out" = "$exp" ] || { echo "$out"; fail "setgroups / getgroups, fork, execve (rootfs directory)"; }
"$P" install gr "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
chk() {   # name, expected line, then the guest arguments
    name=$1; want=$2; shift 2
    out=$(timeout 60 "$P" login gr --no-default-binds /bin/groups_guest "$@" 2>&1)
    [ "$out" = "$want" ] || { echo "$out"; fail "$name"; }
}
chk "image: no group, no access"   'read: Permission denied' read /etc/gfile
chk "image: group 100 gives access" 'read: ok' read /etc/gfile 100
chk "image: other group, no access" 'read: Permission denied' read /etc/gfile 101
[ $rc = 0 ] && echo "groups: ok"
exit $rc
