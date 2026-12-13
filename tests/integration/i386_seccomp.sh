#!/bin/sh
# An i386 guest: seccomp(2) / prctl(PR_SET_SECCOMP) with a filter for AUDIT_ARCH_I386 and the i386 numbers (the call was answered ENOSYS and logged as "i386 syscall 354
# is not translated yet"; mandb and other sandboxes use it), sched_getattr / sched_setattr (352 / 351, logged the same way: glibc, xfce4 ...), and FICLONE (cp --reflink:
# answered ENOTTY and logged as "i386 ioctl 0x40049409 is not translated").  The filter must see arch AUDIT_ARCH_I386 and the i386 numbers: a filter that kills any other arch
# would kill the guest at once if it were run on the translated x86_64 call.  usage: tests/integration/i386_seccomp.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "i386_seccomp: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -static -nostdlib -O1 -fno-stack-protector -fno-pic -no-pie -o "$T/g" tests/guests/i386_seccomp.c 2>/dev/null || { echo "i386_seccomp: cannot build a freestanding -m32 program, skipping"; exit 0; }
cat > "$T/n.c" <<'EOT'
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <errno.h>
int main(int c, char **v) { int s = open(v[1], O_RDONLY), d = open(v[2], O_RDWR); long r = ioctl(d, 0x40049409, s); printf("ficlone ret %ld\n", r < 0 ? -(long)errno : r); return 0; }
EOT
$CC -O1 -o "$T/n" "$T/n.c"
echo x > "$T/a"; echo y > "$T/b"; mkdir -p "$T/h"
"$T/n" "$T/a" "$T/b" > "$T/want"
HOME="$T/h" timeout 60 "$B/pemu" "$T/g" "$T/a" "$T/b" > "$T/got" 2>&1 || true
rc=0
chk() { [ "$(grep "^$1" "$T/got")" = "$1$2" ] || { echo "i386_seccomp: FAILED: '$1': want '$1$2', got '$(grep "^$1" "$T/got")'"; rc=1; }; }
chk 'sched_getattr ret ' 0
chk 'sched_getattr size ' 1
chk 'sched_setattr ret ' 0
chk 'nnp ' 0
chk 'action_avail ' 0
chk 'getpid before ' 1
chk 'seccomp filter ' 0
chk 'getpid filtered ' -77
chk 'getppid still ok ' 1
chk 'prctl filter ' 0
chk 'getppid filtered ' -78
chk 'getpid still filtered ' -77
chk 'gettid ok ' 1
chk 'bad len ' -22
[ "$(grep '^ficlone' "$T/want")" = "$(grep '^ficlone' "$T/got")" ] || { echo "i386_seccomp: FAILED: FICLONE: native '$(grep '^ficlone' "$T/want")', pemu '$(grep '^ficlone' "$T/got")'"; rc=1; }
if grep -q 'unsupported-syscall32' "$T/h/.pemu/pemu.log" 2>/dev/null; then echo "i386_seccomp: FAILED: a translated call is still logged as unsupported-syscall32:"; grep unsupported-syscall32 "$T/h/.pemu/pemu.log"; rc=1; fi
[ $rc = 0 ] && echo "i386_seccomp: seccomp filters (i386 arch and numbers), sched_getattr / sched_setattr and FICLONE are translated: ok"
exit $rc
