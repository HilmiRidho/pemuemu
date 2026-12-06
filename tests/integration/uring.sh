#!/bin/sh
# io_uring is emulated by pemu (src/guest/x86_64/linux/uring.inc.h): the host kernel is never asked for a ring, so an OPENAT / STATX / UNLINKAT ... of the
# submission ring goes through the same path translation as the plain system call and cannot reach the HOST file system from inside a rootfs.
#   1. uring_guest.c: one absolute path, two different files behind it (host / rootfs).  Without a rootfs open() and the ring read the host file; inside a
#      rootfs both read the rootfs's copy and the host's file is not readable through the ring; --no-uring gives ENOSYS; --host-uring passes the ring
#      through without a rootfs (the old behaviour) and still answers ENOSYS inside one.
#   2. uring_ops.c: ~40 checks of the emulation (read / write / readv / statx / rename / unlink / mkdir, pipes that wait, poll, timeouts, links, cancel,
#      registered files and buffers, probe, eventfd, dup of the ring fd, CQ overflow, fork).  The output under pemu (with and without a rootfs) must equal the
#      native output of the same program.
#   3. uring_async.c: blocking operations, completions seen without io_uring_enter, SQPOLL, URING_CMD, WAITID, futex, ring resizing.  Compared with the native
#      output like (2); then once more with the checks that not every host kernel can answer (BPF filters, the mmap of a ring received over SCM_RIGHTS).
# Skips (exit 0) when the host is not x86_64, gcc cannot link statically, or the kernel offers no io_uring.  usage: tests/integration/uring.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "uring: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/uring_guest.c 2>/dev/null || { echo "uring: cannot build a static guest, skipping"; exit 0; }
gcc -O1 -static -o "$T/ops" tests/guests/uring_ops.c 2>/dev/null || { echo "uring: cannot build the ops guest, skipping"; exit 0; }
P=$T/marker                                   # one absolute path, two different files behind it
mkdir -p "$T/rf$T"; echo HOST-FILE > "$P"; echo GUEST-ROOTFS-FILE > "$T/rf$P"; cp "$T/g" "$T/ops" "$T/rf/"
"$T/g" "$P" > "$T/native" 2>&1 || { echo "uring: no io_uring on this kernel, skipping"; exit 0; }
rc=0
out=$(timeout 60 "$B/pemu" "$T/g" "$P" 2>&1)
echo "$out" | grep -q "io_uring *: opened 'HOST-FILE'" || { echo "uring: without a rootfs the ring should work: $out"; rc=1; }
out=$(timeout 60 "$B/pemu" -r "$T/rf" --no-default-binds /g "$P" 2>&1)
echo "$out" | grep -q "open() *: opened 'GUEST-ROOTFS-FILE'" || { echo "uring: open() must read the rootfs file: $out"; rc=1; }
echo "$out" | grep -q "io_uring *: opened 'GUEST-ROOTFS-FILE'" || { echo "uring: the ring must read the rootfs file too: $out"; rc=1; }
echo "$out" | grep -q "HOST-FILE" && { echo "uring: io_uring reached the HOST file system from inside a rootfs: $out"; rc=1; }
out=$(timeout 60 "$B/pemu" -r "$T/rf" --no-default-binds --no-uring /g "$P" 2>&1)
echo "$out" | grep -q "errno 38" || { echo "uring: --no-uring must answer ENOSYS: $out"; rc=1; }
out=$(timeout 60 "$B/pemu" -r "$T/rf" --no-default-binds --host-uring /g "$P" 2>&1)
echo "$out" | grep -q "HOST-FILE" && { echo "uring: --host-uring reached the HOST file inside a rootfs: $out"; rc=1; }
echo "$out" | grep -q "errno 38" || { echo "uring: --host-uring must answer ENOSYS inside a rootfs: $out"; rc=1; }
out=$(timeout 60 "$B/pemu" --host-uring "$T/g" "$P" 2>&1)
echo "$out" | grep -q "io_uring *: opened 'HOST-FILE'" || { echo "uring: --host-uring without a rootfs should pass the ring through: $out"; rc=1; }
# the ops guest: same output natively, under pemu, and under pemu inside a rootfs
mkdir -p "$T/d" "$T/rf/work"
timeout 60 "$T/ops" "$T/d" > "$T/ops.native" 2>&1
grep -q "^all ok" "$T/ops.native" || { echo "uring: the ops guest fails natively (kernel without some io_uring feature?), skipping the ops check"; cat "$T/ops.native"; [ $rc = 0 ] && echo "uring pemu: ok (ops skipped)"; exit $rc; }
mkdir -p "$T/d2"
timeout 120 "$B/pemu" "$T/ops" "$T/d2" > "$T/ops.pemu" 2>&1
cmp -s "$T/ops.native" "$T/ops.pemu" || { echo "uring: ops differ from native (no rootfs):"; diff "$T/ops.native" "$T/ops.pemu" | head -20; rc=1; }
timeout 120 "$B/pemu" -r "$T/rf" --no-default-binds /ops /work > "$T/ops.rf" 2>&1
cmp -s "$T/ops.native" "$T/ops.rf" || { echo "uring: ops differ from native (rootfs):"; diff "$T/ops.native" "$T/ops.rf" | head -20; rc=1; }
[ -e "$T/rf/work/ur_a" ] && { echo "uring: ops left a file in the rootfs"; rc=1; }
# blocking operations and the newer features
if gcc -O1 -static -o "$T/async" tests/guests/uring_async.c 2>/dev/null; then
    cp "$T/async" "$T/rf/"; mkdir -p "$T/a1" "$T/a2" "$T/a3" "$T/a4" "$T/rf/work2" "$T/rf/dev"
    if timeout 60 "$T/async" "$T/a1" > "$T/async.native" 2>&1; then
        timeout 90 "$B/pemu" "$T/async" "$T/a2" > "$T/async.pemu" 2>&1
        cmp -s "$T/async.native" "$T/async.pemu" || { echo "uring: async differs from native (no rootfs):"; diff "$T/async.native" "$T/async.pemu" | head -20; rc=1; }
        timeout 90 "$B/pemu" -r "$T/rf" --no-default-binds /async /work2 > "$T/async.rf" 2>&1
        cmp -s "$T/async.native" "$T/async.rf" || { echo "uring: async differs from native (rootfs):"; diff "$T/async.native" "$T/async.rf" | head -20; rc=1; }
    else
        echo "uring: the async guest fails natively (kernel without some io_uring feature?), skipping the native comparison"
    fi
    timeout 90 "$B/pemu" "$T/async" "$T/a3" pemu > "$T/async.extra" 2>&1 || { echo "uring: async (pemu checks) failed:"; grep -v "^ok " "$T/async.extra" | head -20; rc=1; }
else
    echo "uring: cannot build the async guest, skipping"
fi
[ $rc = 0 ] && echo "uring pemu: ok" || echo "uring pemu: FAILED"
exit $rc
