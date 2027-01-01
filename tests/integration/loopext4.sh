#!/bin/sh
# ext4 can be read and written (e2fsck clean afterwards, with each checksum scheme), a read-only mount stays read-only, and a well-filled ext2 of several block groups survives a write-back (src/proot/ext2mount.inc.h).
# The images are made and checked on the host.  usage: tests/integration/loopext4.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "loopext4: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || exit 1; exit 0; }
fail() { cat "$T/out" 2>/dev/null; echo "loopext4: FAILED, $1"; exit 1; }
B=${1:-${OUT:-build}}
PATH=$PATH:/usr/sbin:/sbin
[ "$(uname -m)" = x86_64 ] || { echo "loopext4: x86_64 host required, skipping"; exit 0; }   # an arch skip is never a failure
for t in mkfs.ext2 mkfs.ext4 e2fsck debugfs python3 sha256sum; do command -v $t >/dev/null || skip "no $t"; done
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/bin" "$rf/etc" "$rf/mnt" "$rf/host" "$T/host" "$T/t" "$T/src/dir/many"
for t in getfattr setfattr xargs tr head wc mkdir rm mv chmod chown touch ln truncate rmdir sh mount umount sha256sum find sort cat readlink grep stat; do
    p=$(PATH=/usr/bin:/bin:/usr/sbin:/sbin command -v $t) || skip "no $t"
    case $p in /*) ;; *) p=/bin/$t ;; esac
    cp -L "$p" "$rf/bin/$t"
    for l in $(ldd "$p" | grep -oE '/[^ )]+'); do mkdir -p "$rf${l%/*}"; [ -e "$rf$l" ] || cp -L "$l" "$rf$l"; done
done
echo 'root:x:0:0::/:/bin/sh' > "$rf/etc/passwd"; echo 'root:x:0:' > "$rf/etc/group"
# a small file, a large one, one with very many extents (a tree two levels deep with 1 KiB blocks), a hashed directory, links
python3 - "$T/src" <<'P'
import os, sys
s = sys.argv[1]
open(s + '/small', 'w').write('hello ext4\n')
open(s + '/big', 'wb').write(os.urandom(20 << 20))
with open(s + '/frag', 'wb') as f:
    for i in range(1500):
        f.seek(i * 3072); f.write(os.urandom(1024))
for i in range(1200):
    open(s + '/dir/many/a-rather-long-file-name-%04d' % i, 'w').write('%d\n' % i)
os.symlink('small', s + '/short'); os.symlink('dir/many/' + '../many/' * 8 + 'a-rather-long-file-name-0007', s + '/long')
P
(cd "$T/src" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum) > "$T/host/sums"
for bs in 1024 4096; do
    truncate -s 128M "$T/host/e4-$bs.img"; mkfs.ext4 -q -F -b $bs -d "$T/src" "$T/host/e4-$bs.img"
    e2fsck -fyD "$T/host/e4-$bs.img" >/dev/null 2>&1 || true
done
debugfs -R "dump_extents /frag" "$T/host/e4-1024.img" 2>/dev/null | grep -q '2/ *2' || fail "the test image has no two-level extent tree"
cp "$T/host/e4-4096.img" "$T/host/dirty.img"; debugfs -w -R "feature needs_recovery" "$T/host/dirty.img" >/dev/null 2>&1
(cd "$T/host" && sha256sum e4-1024.img e4-4096.img dirty.img) > "$T/before"
cp "$T/host/e4-1024.img" "$T/host/w-1024.img"; cp "$T/host/e4-4096.img" "$T/host/w-4096.img"
truncate -s 512M "$T/host/w-gdt.img"; mkfs.ext4 -q -F -b 1024 -O ^metadata_csum,uninit_bg -d "$T/src" "$T/host/w-gdt.img"
truncate -s 512M "$T/host/w-plain.img"; mkfs.ext4 -q -F -b 4096 -O ^metadata_csum,^uninit_bg -d "$T/src" "$T/host/w-plain.img"
# extended attributes as Android images have them: labels inside the inode
truncate -s 64M "$T/host/x.img"; mkfs.ext4 -q -F -I 256 -d "$T/src" "$T/host/x.img"
for f in / /small; do debugfs -w -R "ea_set $f security.selinux u:object_r:system_file:s0" "$T/host/x.img" >/dev/null 2>&1; done
debugfs -w -R "ea_set /small user.in inode" "$T/host/x.img" >/dev/null 2>&1
# ext2: several block groups, most of them filled
truncate -s 96M "$T/host/e2.img"; mkfs.ext2 -q -F -b 1024 -d "$T/src" "$T/host/e2.img"
cat > "$rf/test.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
for bs in 1024 4096; do
    mount -o loop,ro /host/e4-$bs.img /mnt || no "mount $bs"
    grep -q ' /mnt ext2 ro' /proc/mounts || no "not read-only"
    (cd /mnt && sha256sum -c --quiet /host/sums) || no "content $bs"
    [ "$(cat /mnt/short)" = "hello ext4" ] && [ "$(cat /mnt/long)" = 7 ] || no "links $bs"
    for c in 'echo x > /mnt/new' 'echo x >> /mnt/small' 'mkdir /mnt/d' 'rm /mnt/small' 'mv /mnt/small /tmp2' 'mv /test.sh /mnt/t' 'chmod 600 /mnt/small' \
             'chown 1:1 /mnt/small' 'touch /mnt/small' 'ln -s a /mnt/s' 'ln /mnt/small /h' 'truncate -s 0 /mnt/small' 'rmdir /mnt/dir/many'; do
        (eval "$c") 2>/host/err && no "read-only accepted: $c"
        grep -qi 'read-only' /host/err || no "not EROFS: $c: $(cat /host/err)"
    done
    mkdir -p /mnt/dir/many && [ "$(cat /mnt/small)" = "hello ext4" ] || no "mkdir -p / content $bs"
    umount /mnt || no umount
done
# ext4 write-back: htree directory, extent files (overwrite, append, shrink, delete), new files in never used groups
for v in 1024 4096 gdt plain; do
    i=/host/w-$v.img
    mount -o loop,rw $i /mnt && grep -q ' /mnt ext2 rw' /proc/mounts || no "ext4 rw mount $v"
    echo changed > /mnt/small && cat /mnt/big >> /mnt/frag && truncate -s 5000000 /mnt/big && rm /mnt/dir/many/a-rather-long-file-name-00* || no "change $v"
    mkdir -p /mnt/new/deep && cat /mnt/frag > /mnt/new/deep/copy && ln -s ../../small /mnt/new/deep/l && mv /mnt/dir/many /mnt/new/moved || no "create $v"
    n=0; while [ $n -lt 400 ]; do echo $n > /mnt/new/file-number-$n; n=$((n+1)); done
    (cd /mnt && find . -type f -print0 | sort -z | xargs -0 sha256sum) > /host/w-$v.sums
    umount /mnt || no "ext4 write-back $v"
    cat $i > /host/k-$v.img                      # as written back, before the deletions below
    mount -o loop,ro $i /mnt || no "ext4 again $v"
    (cd /mnt && sha256sum -c --quiet /host/w-$v.sums) || no "ext4 new content $v"
    rm -rf /mnt/new 2>/dev/null; umount /mnt
    mount -o loop $i /mnt && rm -rf /mnt/new /mnt/frag && umount /mnt || no "ext4 delete $v"
done
mount -o loop /host/x.img /mnt || no "xattr mount"
[ "$(getfattr --only-values -n security.selinux /mnt/small)" = u:object_r:system_file:s0 ] && [ "$(getfattr --only-values -n user.in /mnt/small)" = inode ] || no "xattr read"
mkdir -p /mnt/nd/sub && echo n > /mnt/nd/sub/file && echo n > /mnt/fresh && setfattr -n security.foo -v bar /mnt/small && setfattr -n trusted.t -v tv /mnt/small && setfattr -n user.big -v "$(cat /mnt/frag | tr -dc a-z | head -c 600)" /mnt/small || no "xattr set"
umount /mnt && mount -o loop /host/x.img /mnt && echo again > /mnt/other && umount /mnt && mount -o loop /host/x.img /mnt || no "xattr write-back"
[ "$(getfattr --only-values -n security.foo /mnt/small)" = bar ] && [ "$(getfattr --only-values -n trusted.t /mnt/small)" = tv ] && [ "$(getfattr --only-values -n user.big /mnt/small | wc -c)" = 600 ] || no "xattr kept"
umount /mnt
mount -o loop,ro /host/dirty.img /mnt 2>/dev/null && no "a dirty journal was accepted"
mount -o loop /host/e2.img /mnt || no "ext2 mount"
(cd /mnt && sha256sum -c --quiet /host/sums) || no "ext2 content"
cat /mnt/big /mnt/big > /mnt/twice && echo changed > /mnt/small && umount /mnt || no "ext2 write-back"
mount -o loop,ro /host/e2.img /mnt || no "ext2 again"
[ "$(cat /mnt/small)" = changed ] && [ "$(stat -c %s /mnt/twice)" = 41943040 ] && cat /mnt/big /mnt/big | sha256sum > /host/a && sha256sum < /mnt/twice > /host/b && [ "$(cat /host/a)" = "$(cat /host/b)" ] || no "ext2 new content"
grep -v ' ./small$' /host/sums > /host/sums2; (cd /mnt && sha256sum -c --quiet /host/sums2) || no "ext2 old content"
umount /mnt
G
tar -C "$rf" -cf "$T/rf.tar" .
TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lx "$T/rf.tar" --size 256 > "$T/out" 2>&1 || fail install
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 250 "$B/pemu" login lx -b "$T/host:/host" -w / /bin/sh /test.sh > "$T/out" 2>&1 || fail guest
(cd "$T/host" && sha256sum -c --quiet "$T/before") || fail "a read-only image was changed"
for f in /small /fresh /other /nd/sub /nd/sub/file; do debugfs -R "ea_get $f security.selinux" "$T/host/x.img" 2>/dev/null | grep -q system_file || fail "label of $f"; done
for i in x e2 w-1024 w-4096 w-gdt w-plain; do e2fsck -fn "$T/host/$i.img" > "$T/out" 2>&1 || fail "e2fsck after write-back: $i"; done
# what was changed or created has an extent tree (again)
for v in 1024 4096 gdt plain; do
    k=$T/host/k-$v.img
    e2fsck -fn "$k" > "$T/out" 2>&1 || fail "e2fsck of the written-back image: $v"
    for f in /small /big /frag /new /new/deep/copy /new/file-number-7 /new/moved; do
        debugfs -R "stat $f" "$k" 2>/dev/null | grep -q '^EXTENTS:' || fail "no extent tree: $v $f"
    done
done
echo "loopext4: ok"
