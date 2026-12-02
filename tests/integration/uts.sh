#!/bin/sh
# sethostname / setdomainname without -k: the names belong to the session, are seen by every process of it (a child's change reaches its parent,
# a pemu started by execve), never reach the host and never leak into the next session; who may set them; when they stay refused.
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically or tar is missing.  usage: tests/integration/uts.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "uts: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "uts: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "uts: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/uts_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin"; cp "$T/g" "$R/bin/uts_guest"; chmod 0755 "$R/bin/uts_guest"
tar -C "$R" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" PEMU_TMPDIR="$T/tmp" TMPDIR="$T"; mkdir -p "$PEMU_TMPDIR"
"$B/pemu" install ut "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "uts: install failed"; exit 1; }
host_before=$(uname -n)
rc=0
fail() { echo "uts: $1"; rc=1; }
G=/bin/uts_guest
check() {   # output, what, description: one test of the main scenario (a rootfs, fake root: allowed on every host user)
    echo "$1" | grep -q -x -- "$2" || { fail "$3: expected the line '$2'"; echo "$1" | sed 's/^/    /'; }
}
out=$(timeout 60 "$B/pemu" login ut $G 2>&1) || { echo "$out"; fail "the guest failed"; }
check "$out" "start node=$host_before domain=(none)"        "the session starts with the host's name"
check "$out" "after-child node=pemu-uts domain=uts.test"    "a child's sethostname / setdomainname must reach the parent"
check "$out" "gethostname=pemu-uts"                         "gethostname follows uname"
check "$out" "len65: r=-1 errno=Invalid argument"           "a 65 byte name is EINVAL"
check "$out" "after-empty node= domain=uts.test"            "an empty host name is accepted"
check "$out" "exec node=second domain=uts.test"             "a pemu started by execve sees the session's names"
[ "$(uname -n)" = "$host_before" ] || fail "the HOST's name changed"
# a second session starts again with the host's name
out2=$(timeout 60 "$B/pemu" login ut $G read 2>&1)
echo "$out2" | grep -q "^exec node=$host_before " || fail "the name leaked into the next session: $out2"
# with -k the old behaviour stays: the -k values, changed by sethostname
out3=$(timeout 60 "$B/pemu" login ut -k 5.10.0 $G 2>&1)
check "$out3" "after-child node=pemu-uts domain=uts.test"   "-k: a child's sethostname must reach the parent"
# who may set it, and when it is refused: fake root yes, a fake non-root user no, no place to keep it (--host-ipc: no session directory) no, -k as before
try() { timeout 60 "$B/pemu" login ut "$@" $G try 2>&1; }
r=$(try);                       [ "$r" = "try: 0 ok" ]                         || fail "fake root must be allowed to set the name: $r"
r=$(try -i 1000:1000);          [ "$r" = "try: -1 Operation not permitted" ]   || fail "a fake non-root user must get EPERM: $r"
r=$(try --host-ipc);            [ "$r" = "try: -1 Operation not permitted" ]   || fail "without a session directory sethostname must stay refused: $r"
r=$(try -i 1000:1000 -k 5.10.0); [ "$r" = "try: 0 ok" ]                        || fail "-k: allowed as before: $r"
# no rootfs: the same, when the host user may set a name at all (root); never through to the host
if [ "$(id -u)" = 0 ]; then
    out4=$(timeout 60 "$B/pemu" "$T/g" 2>&1)
    check "$out4" "after-child node=pemu-uts domain=uts.test" "no rootfs: a child's sethostname must reach the parent"
fi
[ "$(uname -n)" = "$host_before" ] || fail "the HOST's name changed"
[ $rc = 0 ] && echo "uts: host name / domain name are per session: ok"
exit $rc
