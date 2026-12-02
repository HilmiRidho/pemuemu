#!/bin/sh
# execve / access(X_OK) in an image rootfs honour the x bits: a file without any x bit is refused for everybody (also fake root), and a fake non-root
# user (pemu login -i 1000:1000) needs x in the class that applies to it: owner when it owns the file, else group, else other.
# (pemu reads the ELF header through the file's read permission, so a fake user needs r as well as x here; an x-only binary is not covered.)
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically or tar is missing.  usage: tests/integration/execperm.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "execperm: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "execperm: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "execperm: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/exec_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin" "$R/t" "$R/tmp"
cp "$T/g" "$R/bin/exec_guest"; chmod 0755 "$R/bin/exec_guest"
for m in x755:0755 x644:0644 x700:0700 x750:0750 x705:0705 grp050:0050 mine700:0700 own055:0055; do cp "$T/g" "$R/t/${m%%:*}"; chmod "${m##*:}" "$R/t/${m%%:*}"; done
tar -C "$R" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . || skip "tar missing"
( cd "$R" && tar -rf "$T/rf.tar" --owner=1000 --group=1000 --numeric-owner t/mine700 t/own055 && tar -rf "$T/rf.tar" --owner=0 --group=1000 --numeric-owner t/grp050 ) || skip "tar cannot append"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "execperm: $1"; rc=1; }
P="$B/pemu"
"$P" install ex "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
FILES="/t/x755 /t/x644 /t/x700 /t/x750 /t/x705 /t/grp050 /t/mine700 /t/own055"
want() {   # out, file, expected ("ran" or "Permission denied"), who
    echo "$1" | grep -q "^$2: $3\$" || { fail "$4: $2 should give '$3'"; echo "$1" | grep "$2"; }
}
wacc() {   # out, file, 0 | 13 (EACCES), who
    echo "$1" | grep -q "^A $2 $3\$" || fail "$4: access(X_OK) of $2 should give $3"
}
U=$(timeout 60 "$P" login ex -i 1000:1000 /bin/exec_guest $FILES 2>&1)
for f in /t/x755 /t/x705 /t/grp050 /t/mine700; do want "$U" $f "ran" "user"; wacc "$U" $f 0 user; done
for f in /t/x644 /t/x700 /t/x750 /t/own055; do want "$U" $f "Permission denied" "user"; wacc "$U" $f 13 user; done
Rt=$(timeout 60 "$P" login ex /bin/exec_guest $FILES 2>&1)
for f in /t/x755 /t/x705 /t/grp050 /t/mine700 /t/x700 /t/x750 /t/own055; do want "$Rt" $f "ran" "root"; done
want "$Rt" /t/x644 "Permission denied" "root"; wacc "$Rt" /t/x644 13 root
[ $rc = 0 ] && echo "execperm: execve and access(X_OK) honour the x bits: ok"
exit $rc
