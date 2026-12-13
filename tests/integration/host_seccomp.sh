#!/bin/sh
# A host seccomp filter that refuses set_robust_list, name_to_handle_at, faccessat2 and fchmodat2 by number (Android does, with SIGSYS): pemu learns the refusal once
# (src/os/linux/host_syscall.inc.h: hs_learn) and answers the guest the way its C library expects, without trapping again and without a line in pemu.log.
# Before, every process wrote "host-seccomp: ... blocked host syscall N" and "enosys: syscall N ..." (a few thousand lines per session) and every call trapped.
#   set_robust_list   ENOSYS (-38)    name_to_handle_at  EOPNOTSUPP (-95)    faccessat2 flags 0 / AT_EACCESS  0 (done by faccessat), NOFOLLOW  ENOSYS, missing file  ENOENT
#   fchmodat2 flags 0  0 (done by fchmodat)
# The filter is installed by python (prctl + seccomp(2)) with the x86_64 numbers, so x86_64 host, gcc and python3.  usage: tests/integration/host_seccomp.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
CC=${CC:-gcc}
skip() { echo "host_seccomp: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || [ "$(uname -m)" != x86_64 ] || { echo "host_seccomp: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
[ "$(uname -m)" = x86_64 ] || { echo "host_seccomp: x86_64 host required, skipping"; exit 0; }
command -v python3 >/dev/null 2>&1 || skip "python3 missing"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -O1 -w -static -nostdlib -fno-stack-protector -fno-pie -no-pie -o "$T/g" tests/guests/hostfilter_guest.c 2>/dev/null || skip "cannot build the guest"
cat > "$T/run.py" <<'PY'
import ctypes, os, struct, sys
BAD = (273, 303, 439, 452)                      # x86_64 host numbers of the four calls
def stmt(c, k): return struct.pack("HBBI", c, 0, 0, k)
def jump(c, k, jt, jf): return struct.pack("HBBI", c, jt, jf, k)
prog = stmt(0x20, 0)                             # BPF_LD | BPF_W | BPF_ABS: seccomp_data.nr
for i, n in enumerate(BAD): prog += jump(0x15, n, len(BAD) - i, 0)
prog += stmt(0x06, 0x7fff0000) + stmt(0x06, 0x00030000)     # ALLOW; TRAP (SIGSYS)
buf = ctypes.create_string_buffer(prog)
class F(ctypes.Structure): _fields_ = [("len", ctypes.c_ushort), ("filter", ctypes.c_void_p)]
f = F(len(prog) // 8, ctypes.cast(buf, ctypes.c_void_p))
libc = ctypes.CDLL(None, use_errno=True)
libc.prctl(38, 1, 0, 0, 0)                       # PR_SET_NO_NEW_PRIVS
if libc.prctl(22, 2, ctypes.byref(f)) != 0: sys.exit(77)    # PR_SET_SECCOMP, SECCOMP_MODE_FILTER
os.execv(sys.argv[1], sys.argv[1:])
PY
mkdir -p "$T/home"
HOME="$T/home" python3 "$T/run.py" "$B/pemu" "$T/g" "$T/hostfilter.bin" > "$T/out.txt" 2> "$T/err.txt"; r=$?
[ $r = 77 ] && skip "cannot install a seccomp filter here"
cat > "$T/expect.txt" <<'EOF2'
set_robust_list=-38
set_robust_list=-38
set_robust_list=-38
name_to_handle_at=-95
name_to_handle_at=-95
name_to_handle_at=-95
faccessat2_0=0
faccessat2_0=0
faccessat2_eaccess=0
faccessat2_nofollow=-38
faccessat2_missing=-2
fchmodat2_0=0
fchmodat2_0=0
EOF2
rc=0
cmp -s "$T/expect.txt" "$T/out.txt" || { echo "host_seccomp: wrong answers:"; diff "$T/expect.txt" "$T/out.txt"; head -5 "$T/err.txt"; rc=1; }
if [ -s "$T/home/.pemu/pemu.log" ]; then echo "host_seccomp: pemu.log is not empty (the guest has a fallback for all four, nothing to report):"; sed 's/^/    /' "$T/home/.pemu/pemu.log"; rc=1; fi
[ "$(stat -c %a "$T/hostfilter.bin" 2>/dev/null)" = 640 ] || { echo "host_seccomp: fchmodat2 did not change the mode of the file"; rc=1; }
[ $rc = 0 ] && echo "host_seccomp: refused host syscalls are learned once, answered like the guest's libc expects, and not logged: ok"
exit $rc
