#!/bin/sh
# /dev/console of the guest is the terminal pemu runs in (a container's console is its pty), not the host's console: systemd as PID 1 opens it for its status
# lines and its console getty.  The guest opens /dev/console and writes a line; it must arrive on the pty pemu was started in, and a -b HOST:/dev/console of the
# user must win.  Skips (exit 0) unless the host is x86_64 with a static gcc and python3 (for the pty).  usage: tests/integration/console.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "console: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "console: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "console: x86_64 host required, skipping"; exit 0; }
command -v python3 >/dev/null 2>&1 || skip "python3 is needed for a pty"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -w -static -o "$T/g" tests/guests/console_guest.c 2>/dev/null || skip "cannot build a static guest"
mkdir -p "$T/rf/bin" "$T/rf/tmp" "$T/rf/dev" "$T/rf/proc" "$T/rf/sys" "$T/rf/etc"; cp "$T/g" "$T/rf/bin/g"; chmod 0755 "$T/rf/bin/g"
export HOME="$T/home"; mkdir -p "$HOME"
cat > "$T/run.py" <<'EOP'
import os, pty, sys, select
pemu, rf, *extra = sys.argv[1:]
pid, fd = pty.fork()
if pid == 0:
    os.execv(pemu, [pemu, "-r", rf] + extra + ["--", "/bin/g"])
out = b""
while True:
    r, _, _ = select.select([fd], [], [], 30)
    if not r: break
    try: d = os.read(fd, 4096)
    except OSError: break
    if not d: break
    out += d
_, st = os.waitpid(pid, 0)
sys.stdout.write(out.decode("latin-1")); sys.exit(os.waitstatus_to_exitcode(st))
EOP
rc=0
out=$(timeout 60 python3 "$T/run.py" "$B/pemu" "$T/rf" 2>&1); r=$?
case "$out" in *CONSOLE-OK\ tty*) ;; *) echo "console: the guest's /dev/console is not the terminal pemu runs in (exit $r):"; echo "$out" | head -5; rc=1 ;; esac
# the user's own -b wins: /dev/console is bound to a file here, not a tty
: > "$T/cons.txt"
out=$(timeout 60 python3 "$T/run.py" "$B/pemu" "$T/rf" -b "$T/cons.txt:/dev/console" 2>&1); r=$?
case "$out" in *CONSOLE-OK*) echo "console: -b HOST:/dev/console did not win over the terminal:"; echo "$out" | head -5; rc=1 ;; esac
grep -q 'CONSOLE-OK notty' "$T/cons.txt" || { echo "console: -b FILE:/dev/console did not receive the line"; rc=1; }
[ $rc = 0 ] && echo "console: ok"
exit $rc
