#!/bin/sh
# chown() of an AF_UNIX socket in an image rootfs must not answer ENOENT ("Can't set ownership of '/run/xrdp/sockdir/sesman.socket'").
# usage: tests/integration/sock_chown.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "sock_chown: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "sock_chown: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/home"
gcc -O1 -static -o "$T/rf/bin/g" tests/guests/sockchown_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 32M >/dev/null 2>&1 || skip "cannot build the image"
out=$(HOME="$T/home" timeout 60 "$B/pemu" login t /bin/g 2>&1); st=$?
[ "$st" = 0 ] || { echo "sock_chown: FAILED (exit $st)"; echo "$out"; exit 1; }
echo "sock_chown: ok"
