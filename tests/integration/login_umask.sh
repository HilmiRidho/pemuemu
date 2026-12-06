#!/bin/sh
# pemu login prepares /etc/resolv.conf, /etc/hosts, /etc/apt/apt.conf.d/99pemu-nosandbox and /tmp inside the image.  The mode of those must not depend on the umask of
# the host process (Termux starts a shell with 077): with 077 they used to come out 0600 / 0700 and a fake non-root user (login -i 1000) got "Permission denied" on
# 99pemu-nosandbox; with 022 /tmp was 1755.  Also: an image that an older pemu prepared under 077 is repaired by the next login.
# Skips (exit 0) when the host is not x86_64 or gcc cannot link statically.  usage: tests/integration/login_umask.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "login_umask: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/lp" tests/guests/loginperm_guest.c 2>/dev/null || { echo "login_umask: cannot build a static guest, skipping"; exit 0; }
mkdir -p "$T/rf/bin" "$T/rf/etc/apt/apt.conf.d"; cp "$T/lp" "$T/rf/bin/lp"
tar -C "$T/rf" -cf "$T/rf.tar" . || { echo "login_umask: tar missing, skipping"; exit 0; }
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
rc=0
fail() { echo "login_umask: $1"; rc=1; }
mkimg() { rm -rf "$T/rootfs" "$T/.run"; ( umask 022; "$B/pemu" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 ) || { cat "$T/inst.out"; fail "install failed"; exit 1; }; }
for u in 022 077 027; do
    mkimg
    out=$( umask $u; timeout 60 "$B/pemu" login demo -i 1000 /bin/lp check 2>&1 )
    [ "$out" = "loginperm guest: ok" ] || { echo "$out"; fail "umask $u, fake user 1000: the files pemu login makes are not usable"; }
done
mkimg
out=$( umask 022; timeout 60 "$B/pemu" login demo /bin/lp break 2>&1 ); [ "$out" = "loginperm guest: broken" ] || { echo "$out"; fail "could not break the image for the repair check"; }
out=$( umask 022; timeout 60 "$B/pemu" login demo -i 1000 /bin/lp check 2>&1 )
[ "$out" = "loginperm guest: ok" ] || { echo "$out"; fail "an image left at 0600 / 0700 by an older pemu was not repaired by login"; }
[ $rc = 0 ] && echo "login_umask: files made by login are usable by a non-root user under any umask: ok"
exit $rc
