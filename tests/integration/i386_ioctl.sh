#!/bin/sh
# i386 ioctl numbers that differ from x86_64 and are translated (src/guest/x86_64/linux/compat32.inc.h): FS_IOC_GETFLAGS 0x80046601 -> 0x80086601 (sizeof(long)),
# VFAT_IOCTL_READDIR_BOTH 0x82187201 -> 0x82307201 (sizeof(struct __fat_dirent[2])). They used to be answered ENOTTY and logged as unsupported-syscall32 (Wine, lsattr).
# The guest is freestanding (no 32-bit libc needed). The result of GETFLAGS must equal a native 64-bit ioctl on the same file.  usage: tests/integration/i386_ioctl.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
B=${1:-build}
[ "$(uname -m)" = x86_64 ] || { echo "i386_ioctl: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
$CC -m32 -static -nostdlib -O1 -fno-stack-protector -fno-pic -no-pie -o "$T/g" tests/guests/i386_ioctl.c 2>/dev/null || { echo "i386_ioctl: cannot build a freestanding -m32 program, skipping"; exit 0; }
cat > "$T/n.c" <<'EOT'
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <errno.h>
int main(int c, char **v) { int fl = 0x5a5a; int fd = open(v[1], O_RDONLY); long r = ioctl(fd, 0x80086601, &fl); printf("getflags ret %ld\ngetflags val %d\n", r < 0 ? -(long)errno : r, fl == 0x5a5a); return 0; }
EOT
$CC -O1 -o "$T/n" "$T/n.c"
echo x > "$T/f"; mkdir -p "$T/h"
"$T/n" "$T/f" > "$T/want"
HOME="$T/h" timeout 60 "$B/pemu" "$T/g" "$T/f" > "$T/got" 2>&1 || true
rc=0
for k in 'getflags ret' 'getflags val'; do
    [ "$(grep "^$k" "$T/want")" = "$(grep "^$k" "$T/got")" ] || { echo "i386_ioctl: FAILED: '$k': native '$(grep "^$k" "$T/want")', pemu '$(grep "^$k" "$T/got")'"; rc=1; }
done
# a file system without the VFAT ioctl still answers ENOTTY (-25), and the request is no longer reported as "not translated"
grep -q '^vfat ret -25$' "$T/got" || { echo "i386_ioctl: FAILED: VFAT_IOCTL_READDIR_BOTH on a non-FAT file: $(grep '^vfat' "$T/got")"; rc=1; }
if grep -q 'unsupported-syscall32.*ioctl' "$T/h/.pemu/pemu.log" 2>/dev/null; then echo "i386_ioctl: FAILED: a translated ioctl is still logged as unsupported-syscall32"; rc=1; fi
[ $rc = 0 ] && echo "i386_ioctl: FS_IOC_GETFLAGS equals the native result, VFAT_IOCTL_READDIR_BOTH is translated: ok"
exit $rc
