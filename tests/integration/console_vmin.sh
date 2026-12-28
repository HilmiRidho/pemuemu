#!/bin/sh
# read(2) of /dev/console in non-canonical mode, VMIN and VTIME as n_tty_read() of Linux 7.3.6 (src/guest/x86_64/linux/console_dev.inc.h).  The guest is
# tests/guests/console_vmin_guest.c, the typist is tests/guests/ptydrive.c (a pty, in C).  Skips (exit 0) unless the host is x86_64 with a static gcc.
# usage: tests/integration/console_vmin.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "console_vmin: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "console_vmin: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "console_vmin: x86_64 host required, skipping"; exit 0; }   # not a missing tool: allowed with PEMU_REQUIRE_TESTS too, as in the other console tests
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/console_vmin_guest.c 2>/dev/null || skip "cannot build a static guest"
gcc -O1 -w -o "$T/drive" tests/guests/ptydrive.c 2>/dev/null || skip "cannot build the pty driver"
mkdir -p "$T/rf/bin" "$T/rf/tmp" "$T/rf/dev" "$T/rf/proc" "$T/rf/sys" "$T/rf/etc"; cp "$T/g" "$T/rf/bin/g"; chmod 0755 "$T/rf/bin/g"
export HOME="$T/home"; mkdir -p "$HOME"
S='w:READY 1;s:300;t:ab;s:600;t:c;w:READY 2;s:300;t:x;s:700;t:y;w:READY 3;w:READY 4;s:300;t:p;s:200;t:q;w:READY 5;s:300;t:mn;w:READY 6;s:300;t:rst;w:DONE'
"$T/drive" "$S" "$B/pemu" -r "$T/rf" -- /bin/g > "$T/out" 2>&1; rc=$?
tr -d '\r' < "$T/out" > "$T/out2"
if [ "$rc" != 0 ] || grep -q FAIL "$T/out2" || [ "$(grep -c '^ok ' "$T/out2")" != 6 ]; then echo "console_vmin: FAILED (exit $rc)"; sed 's/^/    /' "$T/out2"; exit 1; fi
echo "console_vmin: ok"
