#!/bin/sh
# file_getattr / file_setattr (Linux 6.17+, 468 / 469), emulated by pemu with FS_IOC_FSGETXATTR / FS_IOC_FSSETXATTR on the opened file.
# x86_64 host only (static x86_64 guest); skips (exit 0) when gcc cannot link statically or no temp directory takes FS_IOC_FSGETXATTR.  usage: tests/integration/fileattr.sh [BUILD_DIR]
cd "$(dirname "$0")/../.."
B=${1:-build}
B=$(cd "$B" && pwd)
[ "$(uname -m)" = x86_64 ] || { echo "fileattr: x86_64 host required, skipping"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O1 -static -o "$T/g" tests/guests/fileattr_guest.c 2>/dev/null || { echo "fileattr: cannot build a static guest, skipping"; exit 0; }
for D in "$T" /dev/shm "$HOME"; do
  [ -d "$D" ] && [ -w "$D" ] || continue
  out=$(timeout 60 "$B/pemu" "$T/g" "$D" 2>&1); rc=$?
  [ $rc = 77 ] && continue
  [ $rc = 0 ] || { echo "fileattr: failed under pemu in $D:"; echo "$out"; exit 1; }
  echo "fileattr: file_getattr / file_setattr: ok"
  # the image rootfs (ext2 served by pemu itself): the same guest, with the file in /tmp of the image
  if command -v tar >/dev/null 2>&1; then
    mkdir -p "$T/rf/tmp" && cp "$T/g" "$T/rf/g" && tar -C "$T/rf" -cf "$T/rf.tar" . 2>/dev/null
    export PEMU_ROOTFS_DIR="$T/rootfs" TMPDIR="$T"
    if "$B/pemu" install demo "$T/rf.tar" --size 32 >"$T/inst.out" 2>&1; then
      out=$(timeout 90 "$B/pemu" login demo /g /tmp 2>&1) || { echo "fileattr (image rootfs): failed:"; echo "$out"; exit 1; }
      echo "fileattr (image rootfs): ok"
    else echo "fileattr: cannot make an image, the image part is skipped"; fi
  fi
  exit 0
done
echo "fileattr: no writable directory takes FS_IOC_FSGETXATTR, skipping"; exit 0
