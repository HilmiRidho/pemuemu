#!/bin/sh
# File capabilities (security.capability) under a fake root (src/proot/fake_cap.inc.h), on a host rootfs (kept in the xattr user.pemu.fcap)
# and on an image rootfs (kept in the image): setxattr / getxattr / removexattr with the kernel's checks (v2 / v3 header, CAP_SETFCAP),
# and execve (a non-root program gains the file's capabilities; an effective one that the bounding set cannot give fails with EPERM).
# x86_64 host, plain gcc, run as an unprivileged user.  Skips otherwise.
# usage: tests/integration/caps3.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "caps3: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/caps3_guest.c 2>/dev/null || { echo "caps3: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf" "$T/tmp"; cp "$T/g" "$T/rf/g3.bin"; cp "$T/g" "$T/rf/h.bin"; chmod -R a+rwX "$T"
chmod 777 "$T/tmp"; export PEMU_TMPDIR="$T/tmp"
if [ "$(id -u)" = 0 ]; then
    command -v setpriv >/dev/null 2>&1 || { echo "caps3: setpriv missing, skipping"; exit 0; }
    RUN="setpriv --reuid=1000 --regid=1000 --clear-groups"
    cp "$B/pemu" "$T/pemu"; chmod 755 "$T/pemu"; P="$T/pemu"
else RUN=""; P="$B/pemu"; fi
exp='set v2: 0
get: 20 flags=2000001 perm=1
set v1 (refused): -22
set short: -22
set as 1000: -1
remove as 1000: -1
exec: eff=0:00000001 perm=0:00000001 inh=0:00000000
bounding set without cap_chown: exec failed 1
set not effective: 0
exec: eff=0:00000000 perm=0:00000001 inh=0:00000000
set inheritable: 0
exec: eff=0:00000000 perm=0:00000000 inh=0:00000000
remove: 0
get after remove: -1/61
exec: eff=0:00000000 perm=0:00000000 inh=0:00000000
read-only open: rc=0 caps=1
chmod: rc=0 caps=1
rename: rc=0 caps=1
append: rc=0 caps=0
pwrite: rc=0 caps=0
open O_TRUNC: rc=0 caps=0
truncate: rc=0 caps=0
ftruncate: rc=0 caps=0
fallocate: rc=0 caps=0
chown: rc=0 caps=0
chown -1 -1: rc=0 caps=0
lchown: rc=0 caps=0
fchown: rc=0 caps=0
fchownat: rc=0 caps=0
chown of a read-only file: rc=0 caps=0
list: 20 security.capability
list size: 20
list small: -34
flist: 20 security.capability'
rc=0
out=$($RUN timeout 90 "$P" -r "$T/rf" --root-id --no-default-binds /g3.bin 2>&1)
[ "$out" = "$exp" ] || { echo "caps3 (host rootfs): unexpected output:"; echo "$out"; rc=1; }
res='user.pemu.fcap: set=-1 get=-61 remove=-1 fset=-1
user.pemu.own: set=-1 get=-61 remove=-1 fset=-1'
out=$($RUN timeout 90 "$P" -r "$T/rf" --root-id --no-default-binds /g3.bin reserved 2>&1)
[ "$out" = "$res" ] || { echo "caps3 (reserved names): unexpected output:"; echo "$out"; rc=1; }
# the image rootfs: the same guest, the same answers (pemu install makes the image)
if command -v tar >/dev/null 2>&1; then
    tar -C "$T/rf" -cf "$T/rf.tar" . 2>/dev/null
    export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T"
    if $RUN "$P" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1; then
        out=$($RUN timeout 120 "$P" login demo /g3.bin 2>&1)
        [ "$out" = "$exp" ] || { echo "caps3 (image rootfs): unexpected output:"; echo "$out"; rc=1; }
    else echo "caps3: cannot make an image, the image part is skipped"; fi
fi
[ $rc = 0 ] && echo "caps3: ok"
exit $rc
