#!/bin/sh
# Linux 7.x behaviour (src/guest/x86_64/linux/open7.inc.h, xattrat_map, do_clone3): O_EMPTYPATH, OPENAT2_REGULAR, *xattrat edge cases, dup3 flags,
# clone3's CLONE_NNP and its checks, unshare(UNSHARE_EMPTY_MNTNS).  The older calls are compared with a native run (host kernel 6.17+; else skipped),
# the 7.x flags and clone3 with tests/data/linux7_*.expected (from the 7.3 sources).  Without a rootfs, in a directory rootfs and in an image rootfs;
# the i386 numbers of the *xattrat calls too.  Skips (exit 0) unless the host is x86_64 with a static gcc.  usage: tests/integration/linux7.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd); S=$(pwd)
skip() { echo "linux7: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "linux7: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
# x86_64-only by design: not a missing tool, so PEMU_REQUIRE_TESTS does not turn this skip into a failure (arm64 CI runner)
[ "$(uname -m)" = x86_64 ] || { echo "linux7: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/linux7_guest.c 2>/dev/null || skip "cannot build a static guest"
gcc -O1 -w -static -o "$T/c" tests/guests/linux7_clone.c 2>/dev/null || skip "cannot build a static guest"
export PEMU_ROOTFS_DIR="$T/roots" PEMU_TMPDIR="$T/tmp"
mkdir -p "$PEMU_TMPDIR" "$T/rf/bin" "$T/rf/work" "$T/rf/tmp" "$T/nat" "$T/plain" "$T/nn"
cp "$T/g" "$T/c" "$T/rf/bin/"; chmod 0755 "$T/rf/bin/g" "$T/rf/bin/c"
rc=0
fail() { echo "linux7: $1"; rc=1; }
same() { diff "$1" "$2" > "$T/diff" || { fail "$3 differs"; sed 's/^/    /' "$T/diff"; }; }
run() { timeout 60 "$@"; }

(cd "$T/nat" && "$T/g") > "$T/native" 2>&1
if grep -q 'errno 38' "$T/native"; then
    echo "linux7: the host kernel is too old to be the reference, native comparison skipping"
else
    (cd "$T/plain" && run "$B/pemu" "$T/g") > "$T/plain.out" 2>&1; same "$T/native" "$T/plain.out" "no rootfs"
    run "$B/pemu" -r "$T/rf" -w /work /bin/g > "$T/dir.out" 2>&1; same "$T/native" "$T/dir.out" "directory rootfs"
fi
(cd "$T/nn" && run "$B/pemu" "$T/g" new) > "$T/new.out" 2>&1;  same "$S/tests/data/linux7_new.expected" "$T/new.out" "7.x open flags, no rootfs"
run "$B/pemu" -r "$T/rf" -w /tmp /bin/g new > "$T/new.dir" 2>&1; same "$S/tests/data/linux7_new.expected" "$T/new.dir" "7.x open flags, directory rootfs"
if tar -C "$T/rf" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . && run "$B/pemu" install l7 "$T/rf.tar" --size 32 > "$T/inst.out" 2>&1; then
    run "$B/pemu" login l7 -w /tmp /bin/g new > "$T/new.img" 2>&1; same "$S/tests/data/linux7_new.expected" "$T/new.img" "7.x open flags, image rootfs"
    run "$B/pemu" login l7 -w /tmp /bin/c > "$T/clone.img" 2>&1;   same "$S/tests/data/linux7_clone.expected" "$T/clone.img" "clone3 flags, image rootfs"
else
    fail "cannot make the image rootfs"; cat "$T/inst.out"
fi
(cd "$T/nn" && run "$B/pemu" "$T/c") > "$T/clone.out" 2>&1; same "$S/tests/data/linux7_clone.expected" "$T/clone.out" "clone3 flags"
if as --32 tests/guests/linux7_i386.s -o "$T/i.o" 2>/dev/null && ld -m elf_i386 "$T/i.o" -o "$T/i386" 2>/dev/null; then
    (cd "$T/nn" && run "$B/pemu" "$T/i386") || fail "i386: step $? failed"
else
    echo "linux7: no i386 assembler, i386 part skipping"
fi
[ "$rc" = 0 ] && echo "linux7: ok"
exit $rc
