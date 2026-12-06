#!/bin/sh
# RLIMIT_FSIZE and --max-file-size for files of an image rootfs (src/proot/image_vfs.inc.h: vfs_fs_cap / vfs_fs_grow; state.inc.h: fsz_sys), x86_64 guest:
#   a write is cut at the soft limit, a write at or past it gives EFBIG and SIGXFSZ, truncate / fallocate may not grow a file past it, the limit
#   follows fork and execve, a non-root guest cannot raise its hard limit; --max-file-size is the same cap without a signal that the guest cannot lift.
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically or tar is missing.  usage: tests/integration/fsize.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
skip() { echo "fsize: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "fsize: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "fsize: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/fsize_guest.c 2>/dev/null || skip "cannot build a static guest"
R="$T/rf"; mkdir -p "$R/bin" "$R/tmp"
cp "$T/g" "$R/bin/fsize_guest"; chmod 0755 "$R/bin/fsize_guest"; chmod 1777 "$R/tmp"
tar -C "$R" --owner=0 --group=0 --numeric-owner -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "fsize: $1"; rc=1; }
P="$B/pemu"
"$P" install fs "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; fail "install failed"; exit 1; }
has() { echo "$1" | grep -q -x -- "$2" || { fail "$3: expected the line '$2'"; echo "$1" | sed 's/^/    /'; }; }

L=$(timeout 60 "$P" login fs /bin/fsize_guest limit 2>&1)
has "$L" "start limit=18446744073709551615 max=18446744073709551615" "default is unlimited"
has "$L" "set limit=4096 max=18446744073709551615" "getrlimit after setrlimit"
has "$L" "write1: 3000 ok"                  "write below the limit"
has "$L" "write2: 1096 ok"                  "a write that crosses the limit is cut"
has "$L" "write3: -1 File too large"        "a write at the limit"
has "$L" "pwrite: -1 File too large"        "a pwrite past the limit"
has "$L" "ftruncate-grow: -1 File too large" "ftruncate past the limit"
has "$L" "truncate-grow: -1 File too large"  "truncate past the limit"
has "$L" "fallocate-grow: -1 File too large" "fallocate past the limit"
has "$L" "fallocate-keep: 0 ok"             "fallocate KEEP_SIZE does not grow the file"
has "$L" "size=4096"                        "the file stops at the limit"
has "$L" "ftruncate-shrink: 0 ok"           "shrinking is fine"
has "$L" "append: -1 File too large"        "O_APPEND at the limit"
has "$L" "sigxfsz=6"                        "SIGXFSZ for each refusal"
has "$L" "child limit=4096 max=18446744073709551615" "the limit follows fork"
has "$L" "exec limit=4096 max=18446744073709551615"  "the limit follows execve"

mkdir -p "$T/hb"
H=$(timeout 60 "$P" login fs -b "$T/hb:/hb" /bin/fsize_guest bind 2>&1)
has "$H" "write1: 3000 ok"                  "bind: write below the limit"
has "$H" "write2: 1096 ok"                  "bind: a write that crosses the limit is cut"
has "$H" "write3: -1 File too large"        "bind: a write at the limit"
has "$H" "pwrite: -1 File too large"        "bind: a pwrite past the limit"
has "$H" "ftruncate-grow: -1 File too large" "bind: ftruncate past the limit"
has "$H" "truncate-grow: -1 File too large"  "bind: truncate past the limit"
has "$H" "fallocate-grow: -1 File too large" "bind: fallocate past the limit"
has "$H" "fallocate-keep: 0 ok"             "bind: fallocate KEEP_SIZE"
has "$H" "writev: 4096 ok"                  "bind: writev is cut"
has "$H" "pwritev: 96 ok"                   "bind: pwritev is cut"
has "$H" "pwritev2: 6 ok"                  "bind: pwritev2 is cut"
has "$H" "size=4096 sigxfsz=5"              "bind: size and signals"

Q=$(timeout 60 "$P" login fs --max-file-size 2048 /bin/fsize_guest quota 2>&1)
has "$Q" "write1: 2048 ok"                  "quota: cut at the quota"
has "$Q" "write2: -1 File too large"        "quota: at the quota"
has "$Q" "ftruncate-grow: -1 File too large" "quota: truncate past it"
has "$Q" "sigxfsz=0"                        "quota: no signal"
has "$Q" "quota-after-unlimit: 2048 ok"     "quota: the guest cannot lift it"

U=$(timeout 60 "$P" login fs -i 1000:1000 /bin/fsize_guest priv 2>&1)
has "$U" "lower: 0 ok"                      "non-root lowers the limit"
has "$U" "now limit=1000 max=2000"          "the lowered limit"
has "$U" "raise-hard: -1 Operation not permitted" "non-root cannot raise the hard limit"
has "$U" "soft>hard: -1 Invalid argument"   "soft above hard"

"$P" login fs --max-file-size nonsense /bin/true >"$T/bad.out" 2>&1 && fail "a bad --max-file-size was accepted"
[ $rc = 0 ] && echo "fsize: RLIMIT_FSIZE and --max-file-size on image files: ok"
exit $rc
