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
for t in setpriv dd ln $(command -v setquota repquota >/dev/null 2>&1 && echo setquota repquota) getfattr setfattr xargs tr head wc mkdir rm mv chmod chown touch ln truncate fallocate rmdir sh mount umount sha256sum find sort cat readlink grep stat; do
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
# features that are kept up to date on a write-back
feats="quota ea_inode verity mmp metabg orphan"
for v in $feats; do
    case $v in
    quota)  o="-O quota,project -E quotatype=usrquota:grpquota:prjquota -I 256" ;;
    metabg) o="-b 1024 -g 1024 -O meta_bg,^resize_inode" ;;
    orphan) o="-O orphan_file" ;;
    *)      o="-O $v" ;;
    esac
    truncate -s 128M "$T/host/f-$v.img"; mkfs.ext4 -q -F $o -d "$T/src" "$T/host/f-$v.img"
    e2fsck -fyD "$T/host/f-$v.img" >/dev/null 2>&1 || true
done
debugfs -w -R "set_inode_field /small flags 0x180000" "$T/host/f-verity.img" >/dev/null 2>&1          # marked as a verity file
cp "$T/host/f-verity.img" "$T/host/v.img"
debugfs -w -R "feature orphan_present" "$T/host/f-orphan.img" >/dev/null 2>&1
# quota limits: uid 1000 (1 MiB hard, 20 inodes), gid 2000 (soft 16 KiB, its grace over), project 42 (512 KiB)
truncate -s 128M "$T/host/q.img"; mkfs.ext4 -q -F -b 4096 -I 256 -O quota,project -E quotatype=usrquota:grpquota:prjquota "$T/host/q.img"
head -c 32768 /dev/urandom > "$T/one"
for c in 'mkdir /u' 'set_inode_field /u uid 1000' 'set_inode_field /u mode 040777' 'mkdir /g' 'set_inode_field /g gid 2000' 'set_inode_field /g mode 042777' \
         "write $T/one /g/seed" 'set_inode_field /g/seed gid 2000' 'mkdir /p' 'set_inode_field /p mode 040777' 'set_inode_field /p projid 42' 'set_inode_field /p flags 0x20080000'; do
    debugfs -w -R "$c" "$T/host/q.img" >/dev/null 2>&1
done
e2fsck -fy "$T/host/q.img" >/dev/null 2>&1 || true
for q in "3 1000 0 20 0 1024 0" "4 2000 0 0 16 0 1" "$(dumpe2fs -h "$T/host/q.img" 2>/dev/null | sed -n 's/^Project quota inode: *//p') 42 0 0 0 512 0"; do
    set -- $q           # quota inode, id, isoft ihard, bsoft bhard (KiB), block grace timer
    python3 - "$T/host/q.img" $(debugfs -R "blocks <$1>" "$T/host/q.img" 2>/dev/null) -- $2 $3 $4 $5 $6 $7 <<'P'
import struct, sys
a = sys.argv[2:]; k = a.index('--'); blocks = [int(x) for x in a[:k]]; i, isoft, ihard, bsoft, bhard, bt = [int(x) for x in a[k+1:]]
f = open(sys.argv[1], 'r+b')
data = bytearray()
for b in blocks:
    f.seek(b * 4096); data += f.read(4096)
for at in range(2048, len(data), 1024):                          # data blocks of the quota tree: 16-byte header, 72-byte entries
    for n in range(14):
        o = at + 16 + 72 * n
        v = struct.unpack_from('<II8Q', data, o)
        if v[0] == i and any(data[o:o+72]) and struct.unpack_from('<H', data, at + 8)[0] <= 14:
            struct.pack_into('<II8Q', data, o, i, 0, ihard, isoft, v[4], bhard, bsoft, v[7], bt, v[9])
            f.seek(blocks[o // 4096] * 4096 + o % 4096); f.write(data[o:o+72]); sys.exit(0)
sys.exit('no quota entry for %d' % i)
P
done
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
for v in quota ea_inode verity mmp metabg orphan; do
    i=/host/f-$v.img
    mount -o loop $i /mnt && grep -q ' /mnt ext[24] rw' /proc/mounts || no "rw mount $v"
    { [ $v = verity ] || echo changed > /mnt/small; } && rm /mnt/dir/many/a-rather-long-file-name-00* && mkdir /mnt/nd || no "change $v"
    n=0; while [ $n -lt 300 ]; do echo $n > /mnt/dir/many/another-rather-long-name-$n; n=$((n+1)); done
    [ $v != ea_inode ] || setfattr -n user.large -v "$(cat /mnt/frag | tr -dc a-z | head -c 3000)" /mnt/big || no "large attribute"
    umount /mnt && mount -o loop $i /mnt || no "write-back $v"
    { [ $v = verity ] || [ "$(cat /mnt/small)" = changed ]; } && [ "$(cat /mnt/dir/many/another-rather-long-name-299)" = 299 ] || no "content $v"
    [ $v != ea_inode ] || [ "$(getfattr --only-values -n user.large /mnt/big | wc -c)" = 3000 ] || no "large attribute kept"
    umount /mnt || no "umount $v"
done
# limits hold only with the mount options, as in Linux
u() { setpriv --reuid=1000 --regid=1000 --clear-groups sh -c "$1" 2>/host/err; }
g() { setpriv --reuid=1001 --regid=2000 --clear-groups sh -c "$1" 2>/host/err; }
edq() { grep -qi 'quota exceeded' /host/err || no "not EDQUOT ($1): $(cat /host/err)"; }
mount -o loop /host/q.img /mnt || no "quota mount, no limits"
u 'dd if=/dev/zero of=/mnt/u/free bs=1024 count=2048' || no "a limit without usrquota"
rm /mnt/u/free; umount /mnt || no umount
mount -o loop,usrquota,grpquota,prjquota /host/q.img /mnt || no "quota mount"
u 'dd if=/dev/zero of=/mnt/u/a bs=1024 count=512' || no "within the limit: $(cat /host/err)"
u 'dd if=/dev/zero of=/mnt/u/b bs=1024 count=2048' && no "over the block limit"; edq blocks
rm /mnt/u/a /mnt/u/b
u 'dd if=/dev/zero of=/mnt/u/c bs=1024 count=900' || no "room after rm: $(cat /host/err)"
u 'n=0; while [ $n -lt 40 ]; do : > /mnt/u/i$n || exit 1; n=$((n+1)); done' && no "over the inode limit"; edq inodes
dd if=/dev/zero of=/mnt/u/c bs=1024 count=3000 2>/dev/null || no "root is not held to limits"
u 'dd if=/dev/zero of=/mnt/u/c bs=8192 count=1 oflag=append conv=notrunc' && no "append over the limit"; edq append
rm /mnt/u/*
g ': > /mnt/g/new' || no "an empty file over the soft limit"
g 'dd if=/dev/zero of=/mnt/g/big bs=1024 count=64' && no "soft limit after the grace time"; edq grace
u 'dd if=/dev/zero of=/mnt/p/a bs=1024 count=256' || no "project: within"
u 'dd if=/dev/zero of=/mnt/p/b bs=1024 count=1024' && no "over the project limit"; edq project
rm /mnt/p/b
# a removed file that is still open stays charged until it is closed
rm -f /mnt/u/* /mnt/p/*
u 'exec 3>/mnt/u/x; rm /mnt/u/x; dd if=/dev/zero bs=1024 count=900 >&3 || exit 7; dd if=/dev/zero of=/mnt/u/y bs=1024 count=900' && no "a removed open file was not charged"; edq "open file"
rm -f /mnt/u/y
u 'dd if=/dev/zero of=/mnt/u/y bs=1024 count=900' || no "room after the close: $(cat /host/err)"
rm /mnt/u/y
# projects: no link into another project; what leaves one keeps it
: > /mnt/u/one
ln /mnt/u/one /mnt/p/one 2>/host/err && no "link into another project"
grep -qi 'cross-device' /host/err || no "not EXDEV: $(cat /host/err)"
dd if=/dev/zero of=/mnt/p/kept bs=1024 count=200 2>/dev/null && ln /mnt/p/kept /mnt/u/kept && rm /mnt/p/kept || no "link out of a project"
if command -v setquota >/dev/null; then
    repquota -P /mnt > /host/rq || no "repquota"
    grep -q '^#42 .* 2[0-9][0-9] *0 *512' /host/rq || no "project usage: $(cat /host/rq)"
    setquota -u 1000 0 2048 0 0 /mnt || no "setquota"
    u 'dd if=/dev/zero of=/mnt/u/s bs=1024 count=1500' || no "raised limit: $(cat /host/err)"
    u 'dd if=/dev/zero of=/mnt/u/t bs=1024 count=1500' && no "over the raised limit"; edq setquota
    setquota -u 3000 0 64 0 0 /mnt && repquota -vu /mnt > /host/rq && grep -q '^#3000 .* 0 *0 *64' /host/rq || no "limit of a new id: $(cat /host/rq)"
    rm /mnt/u/s /mnt/u/t
fi
umount /mnt || no "quota write-back"
mount -o loop,usrquota /host/q.img /mnt || no "quota mount again"
if command -v setquota >/dev/null; then repquota -vu /mnt > /host/rq && grep -q '^#3000 .* 0 *0 *64' /host/rq && grep -q '^#1000 .* 0 *2048' /host/rq || no "limits kept: $(cat /host/rq)"; fi
umount /mnt || no "umount"
# blocks of zeros and fallocate are blocks, holes are not; usage during the mount is what the image then has
mount -o loop,usrquota /host/q.img /mnt || no "quota mount, zeros"
dd if=/dev/zero of=/mnt/u/z bs=1024 count=100 2>/dev/null && truncate -s 1000000 /mnt/u/hole && fallocate -l 100000 /mnt/u/fa || no "zeros, hole, fallocate"
[ "$(stat -c %b /mnt/u/z /mnt/u/hole /mnt/u/fa | tr '\n' ' ')" = "200 0 200 " ] || no "blocks before: $(stat -c '%n %b' /mnt/u/*)"
command -v repquota >/dev/null && repquota -vu /mnt > /host/rq1
umount /mnt && mount -o loop,usrquota /host/q.img /mnt || no "zeros write-back"
[ "$(stat -c %b /mnt/u/z /mnt/u/hole /mnt/u/fa | tr '\n' ' ')" = "200 0 200 " ] || no "blocks after: $(stat -c '%n %b' /mnt/u/*)"
if command -v repquota >/dev/null; then repquota -vu /mnt > /host/rq2; [ "$(grep '^#' /host/rq1)" = "$(grep '^#' /host/rq2)" ] || no "usage changed at write-back: $(cat /host/rq1 /host/rq2)"; fi
rm /mnt/u/z /mnt/u/hole /mnt/u/fa; umount /mnt || no "umount, zeros"
mount -o loop /host/v.img /mnt || no "verity mount"
for c in 'echo x >> /mnt/small' 'echo x > /mnt/small' 'dd if=/dev/zero of=/mnt/small bs=1 count=1 conv=notrunc' 'truncate -s 0 /mnt/small'; do
    (eval "$c") 2>/host/err && no "verity file written: $c"
    grep -qi 'not permitted' /host/err || no "not EPERM: $c: $(cat /host/err)"
done
[ "$(cat /mnt/small)" = "hello ext4" ] && chmod 600 /mnt/small && ln /mnt/small /mnt/hard && mv /mnt/small /mnt/moved || no "verity: read, chmod, link, rename"
(echo x >> /mnt/moved) 2>/dev/null && no "verity after rename"
echo new > /mnt/t && mv /mnt/t /mnt/hard || no "replacing a verity name"
umount /mnt && mount -o loop /host/v.img /mnt || no "verity write-back"
[ "$(cat /mnt/hard)" = new ] && [ "$(cat /mnt/moved)" = "hello ext4" ] || no "verity content"
(echo x >> /mnt/moved) 2>/dev/null && no "verity lost by the write-back"
umount /mnt
G
tar -C "$rf" -cf "$T/rf.tar" .
TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lx "$T/rf.tar" --size 256 > "$T/out" 2>&1 || fail install
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 250 "$B/pemu" login lx -b "$T/host:/host" -w / /bin/sh /test.sh > "$T/out" 2>&1 || fail guest
(cd "$T/host" && sha256sum -c --quiet "$T/before") || fail "a read-only image was changed"
for f in /small /fresh /other /nd/sub /nd/sub/file; do debugfs -R "ea_get $f security.selinux" "$T/host/x.img" 2>/dev/null | grep -q system_file || fail "label of $f"; done
for i in x e2 w-1024 w-4096 w-gdt w-plain; do e2fsck -fn "$T/host/$i.img" > "$T/out" 2>&1 || fail "e2fsck after write-back: $i"; done
for v in $feats; do
    e2fsck -fn "$T/host/f-$v.img" > "$T/out" 2>&1 || fail "e2fsck after write-back: $v"
    debugfs -R "htree_dump /dir/many" "$T/host/f-$v.img" 2>/dev/null | grep -q 'Indirect levels' || fail "the hash directory became linear: $v"
done
e2fsck -fn "$T/host/q.img" > "$T/out" 2>&1 || fail "e2fsck after the quota run"
e2fsck -fn "$T/host/v.img" > "$T/out" 2>&1 || fail "e2fsck after the verity run"
# what was changed or created has an extent tree (again)
for v in 1024 4096 gdt plain; do
    k=$T/host/k-$v.img
    e2fsck -fn "$k" > "$T/out" 2>&1 || fail "e2fsck of the written-back image: $v"
    for f in /small /big /frag /new /new/deep/copy /new/file-number-7 /new/moved; do
        debugfs -R "stat $f" "$k" 2>/dev/null | grep -q '^EXTENTS:' || fail "no extent tree: $v $f"
    done
done
echo "loopext4: ok"
