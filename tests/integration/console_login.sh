#!/bin/sh
# `pemu login NAME -- login`, and `-- /sbin/init` where init is a #! script, on a terminal: the console pty is the controlling terminal
# (src/proot/console.inc.h), so Ctrl-C signals the program.
# x86_64 host, static gcc, python3 (for the pty).  usage: tests/integration/console_login.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=$(cd "${1:-build}" && pwd)
skip() { echo "console_login: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "console_login: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "console_login: x86_64 host required, skipping"; exit 0; }
command -v python3 >/dev/null 2>&1 || skip "python3 is needed for a pty"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/rf/bin" "$T/rf/sbin" "$T/rf/dev" "$T/rf/proc"
gcc -O1 -static -o "$T/rf/bin/login" tests/guests/console_login_guest.c 2>/dev/null || skip "cannot build a static guest"
# the script's interpreter is the test program itself: no shell needed in the rootfs
printf '#!/bin/login\n' > "$T/rf/sbin/init"; chmod 0755 "$T/rf/sbin/init"
tar -C "$T/rf" -cf "$T/rf.tar" . || skip "tar missing"
export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T" PEMU_TMPDIR="$T"
"$B/pemu" install cl "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1 || { cat "$T/inst.out"; echo "console_login: install failed"; exit 1; }
cat > "$T/run.py" <<'EOP'
import os, pty, sys, select
pid, fd = pty.fork()
if pid == 0:
    os.execv(sys.argv[1], sys.argv[1:])
out, sent = b"", False
while True:
    r, _, _ = select.select([fd], [], [], 30)
    if not r: break
    try: d = os.read(fd, 4096)
    except OSError: break
    if not d: break
    out += d
    if not sent and b"console_login: ready" in out: os.write(fd, b"\x03"); sent = True
sys.stdout.write(out.decode("latin-1"))
EOP
for cmd in /bin/login /sbin/init; do
  out=$(timeout 90 python3 -I "$T/run.py" "$B/pemu" login cl -- $cmd 2>&1)
  case "$out" in *"console_login: all ok"*) ;; *) echo "console_login: FAILED ($cmd):"; echo "$out"; exit 1 ;; esac
done
echo "console_login: ok"
