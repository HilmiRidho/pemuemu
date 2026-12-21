#!/bin/sh
# fchroot(fd, flags) of Linux 7.3.6: chroot() by fd, emulated like chroot(2).  A fake root changes the guest root (also by an O_PATH fd); a fake non-root user gets
# EPERM (after EBADF / ENOTDIR, as in fs/open.c); flags != 0 is EINVAL.  x86_64 host, plain gcc.  usage: tests/integration/fchroot.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "fchroot: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/fchroot_guest.c 2>/dev/null || { echo "fchroot: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf/sub/inner" "$T/tmp"; cp "$T/g" "$T/rf/g.bin"; : > "$T/rf/f"; : > "$T/rf/sub/marker"; : > "$T/rf/sub/inner/m2"; chmod -R a+rwX "$T"
chmod 777 "$T/tmp"; export PEMU_TMPDIR="$T/tmp"
if [ "$(id -u)" = 0 ]; then
    command -v setpriv >/dev/null 2>&1 || { echo "fchroot: setpriv missing, skipping"; exit 0; }
    RUN="setpriv --reuid=1000 --regid=1000 --clear-groups"
    cp "$B/pemu" "$T/pemu"; chmod 755 "$T/pemu"; P="$T/pemu"
else RUN=""; P="$B/pemu"; fi
rc=0
check() {   # name expected-output command...
    n=$1; exp=$2; shift 2
    out=$("$@" 2>&1)
    [ "$out" = "$exp" ] || { echo "fchroot: $n: FAILED"; echo "--- expected"; echo "$exp"; echo "--- got"; echo "$out"; rc=1; }
}
root='bad fd: -1 9
closed fd: -1 9
flags: -1 22
a file: -1 20
fchroot: 0 0
marker: 0 0
the old root is gone: -1 2
cwd: 0 0
cwd=/'
check "fake root" "$root" $RUN timeout 60 "$P" -r "$T/rf" --root-id --no-default-binds /g.bin
inner='bad fd: -1 9
closed fd: -1 9
flags: -1 22
a file: -1 20
fchroot: 0 0
marker: 0 0
the old root is gone: -1 2
cwd: 0 0
cwd=/'
check "O_PATH directory" "$inner" $RUN timeout 60 "$P" -r "$T/rf" --root-id --no-default-binds /g.bin x
user='bad fd: -1 9
closed fd: -1 9
flags: -1 22
a file: -1 20
fchroot: -1 1
marker: -1 2
the old root is gone: 0 0
cwd: 0 0
cwd=/'
check "a fake user" "$user" $RUN timeout 60 "$P" -r "$T/rf" -i 1000:1000 --no-default-binds /g.bin
[ $rc = 0 ] && echo "fchroot: ok"
exit $rc
