#!/bin/sh
# A bind mount (mount(2) with MS_BIND) is part of the whole session, not only of the process tree that made it: the `mount` program exits at once, and the
# shell and everything it starts later must still see the mount; an umount by another process removes it for all (shared table, src/proot/fuse.inc.h).
# usage: tests/integration/bind_shared.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}; B=$(cd "$B" && pwd)
skip() { echo "bind_shared: skipping, $1"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "bind_shared: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/proc" "$T/rf/tmp" "$T/rf/root" "$T/home" "$T/srcd"
p=$(command -v sh); cp -L "$p" "$T/rf/bin/sh" || skip "cannot copy sh"
for l in $(ldd "$p" 2>/dev/null | grep -o '/[^ )]*'); do mkdir -p "$T/rf$(dirname "$l")"; cp -L "$l" "$T/rf$l"; done
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar failed"
HOME="$T/home" "$B/pemu" install t "$T/rf.tar" 64M >/dev/null 2>&1 || skip "cannot build the image"
gcc -O1 -static -o "$T/g" tests/guests/bindshared_guest.c 2>/dev/null || skip "cannot build a static guest"
cat > "$T/s.sh" <<'EOS'
G=/mnt/g
$G check no || exit 11
$G mount || exit 12
$G check yes || exit 13
( $G check yes ) || exit 14
$G umount || exit 15
$G check no || exit 16
exit 0
EOS
out=$(HOME="$T/home" timeout 90 "$B/pemu" login t -b "$T:/mnt" /bin/sh /mnt/s.sh 2>&1); st=$?
[ "$st" = 0 ] || { echo "bind_shared: FAILED (exit $st)"; echo "$out"; exit 1; }
echo "bind_shared: ok"
