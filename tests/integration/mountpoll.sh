#!/bin/sh
# /proc/self/mountinfo in an epoll set (libmount's monitor, so systemd): Linux 7.3.6 mounts_poll() reports EPOLLERR | EPOLLPRI once for each change of the mount table,
# also one made by another process of the session; the file itself is always readable.  Guest: tests/guests/mountpoll_guest.c (freestanding).
# Needs gcc or clang.  x86_64 host.  usage: tests/integration/mountpoll.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "mountpoll: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "mountpoll: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "mountpoll: x86_64 host required, skipping"; exit 0; }
if command -v clang >/dev/null && command -v ld.lld >/dev/null; then CC="clang --target=x86_64-linux-gnu -fuse-ld=lld"
elif command -v gcc >/dev/null; then CC=gcc
else skip "no clang/lld and no gcc"; fi
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/etc" "$rf/tmp" "$rf/bin"
$CC -O1 -ffreestanding -fno-builtin -fno-stack-protector -nostdlib -static -fno-pic -no-pie -o "$rf/bin/guest" tests/guests/mountpoll_guest.c 2>/dev/null || { echo "mountpoll: FAILED, compile"; exit 1; }
tar -C "$rf" -cf "$T/rf.tar" . || { echo "mountpoll: FAILED, tar"; exit 1; }
TMPDIR=$T PEMU_ROOTFS_DIR=$T/img "$B/pemu" install mp "$T/rf.tar" --size 64 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "mountpoll: FAILED, install"; exit 1; }
TMPDIR=$T PEMU_TMPDIR=$T PEMU_ROOTFS_DIR=$T/img timeout 60 "$B/pemu" login mp -w / /bin/guest > "$T/out" 2>&1 || true
if ! diff -u tests/data/mountpoll.expected "$T/out"; then echo "mountpoll: FAILED"; exit 1; fi
echo "mountpoll: ok"
