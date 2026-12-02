#!/bin/sh
# sethostname / setdomainname without -k: the names belong to the session, are seen by every process of it (a child's change reaches its parent,
# a pemu started by execve, /proc/sys/kernel/hostname), never reach the host and never leak into the next session.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/uts.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "uts: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/uts_guest.c 2>/dev/null || { echo "uts: cannot build a static guest, skipping"; exit 0; }
host_before=$(uname -n)
rc=0
fail() { echo "uts: $1"; rc=1; }
export PEMU_TMPDIR="$T/tmp"; mkdir -p "$PEMU_TMPDIR"
out=$(timeout 60 "$B/pemu" "$T/g" 2>&1) || { echo "$out"; fail "the guest failed"; }
echo "$out" | grep -q '^start node='"$host_before"' '        || fail "the session did not start with the host's name: $out"
echo "$out" | grep -q '^after-child node=pemu-uts domain=uts.test$' || fail "a child's sethostname / setdomainname did not reach the parent: $out"
echo "$out" | grep -q '^gethostname=pemu-uts$'              || fail "gethostname differs from uname: $out"
echo "$out" | grep -q '^len65: r=-1 errno=Invalid argument$' || fail "a 65 byte name must be EINVAL: $out"
echo "$out" | grep -q '^after-empty node= domain=uts.test$' || fail "an empty host name must be accepted: $out"
echo "$out" | grep -q '^exec node=second domain=uts.test$'  || fail "a pemu started by execve does not see the session's names: $out"
[ "$(uname -n)" = "$host_before" ] || fail "the HOST's name changed"
# a second session starts again with the host's name
out2=$(timeout 60 "$B/pemu" "$T/g" read 2>&1)
echo "$out2" | grep -q '^exec node='"$host_before"' ' || fail "the name leaked into the next session: $out2"
# with -k the old behaviour stays: the -k values, changed by sethostname
out3=$(timeout 60 "$B/pemu" -k 5.10.0 "$T/g" 2>&1)
echo "$out3" | grep -q '^after-child node=pemu-uts domain=uts.test$' || fail "-k: a child's sethostname did not reach the parent: $out3"
[ $rc = 0 ] && echo "uts: host name / domain name are per session: ok"
exit $rc
