#!/bin/sh
# `pemu login NAME -- /sbin/init` on a terminal: the init gets a pty of its own as /dev/console (src/proot/console.inc.h), so a getty can take it as
# controlling terminal and a login prompt appears.  x86_64 host, static gcc, python3 (for the pty).  usage: tests/integration/console_init.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "console_init: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "console_init: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "console_init: x86_64 host required, skipping"; exit 0; }
command -v python3 >/dev/null 2>&1 || skip "python3 is needed for a pty"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/sbin" "$T/rf/etc" "$T/rf/dev" "$T/rf/proc"
gcc -O1 -static -o "$T/rf/sbin/init" tests/guests/console_init_guest.c 2>/dev/null || skip "cannot build a static guest"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
"$B/pemu" install ci "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "console_init: install failed"; exit 1; }
out=$(timeout 90 python3 -I -c 'import os,pty,sys
st = pty.spawn(sys.argv[1:])
sys.exit(os.waitstatus_to_exitcode(st))' "$B/pemu" login ci -- /sbin/init 2>&1 </dev/null)
case "$out" in *"console_init: all ok"*) echo "console_init: ok" ;; *) echo "console_init: FAILED:"; echo "$out"; exit 1 ;; esac
