#!/bin/sh
# mount / umount of ext2 on /dev/loopN and /dev/loopNpM (src/proot/ext2mount.inc.h), with the host's util-linux and e2fsprogs copied into a rootfs.
# usage: tests/integration/loopmount.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
skip() { echo "loopmount: $1, skipping"; [ -z "$PEMU_REQUIRE_TESTS" ] || { echo "loopmount: FAILED (PEMU_REQUIRE_TESTS is set, a skip is not allowed)"; exit 1; }; exit 0; }
B=${1:-${OUT:-build}}
[ "$(uname -m)" = x86_64 ] || { echo "loopmount: x86_64 host required, skipping"; exit 0; }   # an arch skip is never a failure
T=$(mktemp -d); trap 'pkill -9 -f "$T/" 2>/dev/null || true; rm -rf "$T"' EXIT
rf=$T/rf; mkdir -p "$rf/bin" "$rf/etc" "$rf/tmp" "$rf/mnt" "$rf/host" "$T/host" "$T/t"
for t in cp sleep setfattr getfattr setfacl getfacl mknod find ls sync sh mount umount losetup mkfs.ext2 mkfs.ext4 e2fsck debugfs sfdisk cat mv rm mkdir ln chmod chown stat mkfifo dd cmp grep truncate touch bash; do
    p=$(PATH=/usr/sbin:/sbin:/usr/bin:/bin command -v $t) || skip "no $t on this host"
    case $p in /*) ;; *) p=/bin/$t ;; esac
    cp -L "$p" "$rf/bin/$t"
    for l in $(ldd "$p" | grep -oE '/[^ )]+'); do mkdir -p "$rf${l%/*}"; [ -e "$rf$l" ] || cp -L "$l" "$rf$l"; done
done
echo 'root:x:0:0::/:/bin/sh' > "$rf/etc/passwd"; echo 'root:x:0:' > "$rf/etc/group"
[ -f /etc/mke2fs.conf ] && cp /etc/mke2fs.conf "$rf/etc/"
cp tests/guests/loopmount.sh "$rf/test.sh"
tar -C "$rf" -cf "$T/rf.tar" .
TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 512 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 250 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED"; exit 1; }
echo "loopmount: ok"
# written back without umount: by sync, and at the end of the session; a session that could not save keeps the files
cat > "$rf/test2.sh" <<'G'
export PATH=/bin
on_disk() { debugfs -R "cat /$1" /host/d.img 2>/dev/null; }
case $1 in
1) truncate -s 16M /host/d.img && mkfs.ext2 -q -F /host/d.img && mount -o loop /host/d.img /mnt || exit 1
   echo one > /mnt/s && [ "$(on_disk s)" != one ] && sync && [ "$(on_disk s)" = one ] || exit 1
   echo two > /mnt/s && sync -f /mnt/s && [ "$(on_disk s)" = two ] || exit 1
   echo three > /mnt/e ;;                                   # left mounted
2) mount -o loop /host/d.img /mnt && [ "$(cat /mnt/e)" = three ] && echo kept > /mnt/k && mv /host/d.img /host/d.away ;;      # cannot be saved
3) mount -o loop /host/d.img /mnt && [ "$(cat /mnt/e)" = three ] && [ ! -e /mnt/k ] && e2fsck -fn /host/d.img >/dev/null ;;
esac
G
tar -C "$rf" -cf "$T/rf.tar" .
rm -rf "$T/img"; TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 256 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
for n in 1 2 3; do
    [ $n != 3 ] || mv "$T/host/d.away" "$T/host/d.img"
    TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test2.sh $n > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, session $n"; exit 1; }
    [ $n != 2 ] || [ -f "$(echo "$T"/t/pemu-unsaved-*)/k" ] || { cat "$T/out"; echo "loopmount: FAILED, unsaved files were not kept"; exit 1; }
done
echo "loopmount: ok (sync and session end)"
# a killed session: saved by the next mount; kept aside when the backing file was touched since
cat > "$rf/test3.sh" <<'G'
export PATH=/bin
case $1 in
1) mount -o loop /host/d.img /mnt && echo precious > /mnt/p && echo READY && sleep 60 ;;
4) [ -f /d.img ] || { truncate -s 16M /d.img && mkfs.ext2 -q -F /d.img; } && mount -o loop /d.img /mnt && echo inside > /mnt/p && echo READY && sleep 60 ;;
5) mount -o loop /d.img /mnt && cat /mnt/p && umount /mnt ;;
2) mount -o loop /host/d.img /mnt && { cat /mnt/p 2>/dev/null; rm -f /mnt/p; umount /mnt; } ;;
esac
G
tar -C "$rf" -cf "$T/rf.tar" .
rm -rf "$T/img"; TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 256 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test3.sh 1 > "$T/out" 2>&1 &
pid=$!; n=0; while ! grep -q READY "$T/out" 2>/dev/null; do n=$((n+1)); [ $n -lt 100 ] || { cat "$T/out"; echo "loopmount: FAILED, killed session did not start"; exit 1; }; sleep 0.2; done
# the launcher alone is killed first: the session is still there, its mount must be left alone
kill -9 $pid; wait $pid 2>/dev/null || true
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test3.sh 2 > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, second session"; exit 1; }
if pgrep -f "$T/t/" >/dev/null && grep -qs precious "$T"/t/pemu-unsaved-*/p; then echo "loopmount: FAILED, a live session lost its mount"; exit 1; fi
pkill -9 -f "$T/t/" || true; sleep 1
run3() { TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test3.sh "$1" > "$T/out" 2>&1; }
run3 2 || { cat "$T/out"; echo "loopmount: FAILED, after a killed session"; exit 1; }
grep -q precious "$T/out" || { cat "$T/out"; echo "loopmount: FAILED, the killed session's file was not saved"; exit 1; }
# again, and the backing file is touched before the next mount
: > "$T/out"; TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test3.sh 1 > "$T/out" 2>&1 &
pid=$!; n=0; while ! grep -q READY "$T/out" 2>/dev/null; do n=$((n+1)); [ $n -lt 100 ] || { echo "loopmount: FAILED, second killed session did not start"; exit 1; }; sleep 0.2; done
kill -9 $pid; wait $pid 2>/dev/null || true; pkill -9 -f "$T/t/" || true; sleep 1; echo x > "$T/x"; debugfs -w -R "write $T/x outside" "$T/host/d.img" >/dev/null 2>&1
run3 2 || { cat "$T/out"; echo "loopmount: FAILED, after a changed backing file"; exit 1; }
cat "$T"/t/pemu-unsaved-*/p 2>/dev/null | grep -q precious || { cat "$T/out"; echo "loopmount: FAILED, files of the killed session not kept"; exit 1; }
echo "loopmount: ok (killed session)"
# the same for a disk image inside the rootfs
: > "$T/out"; TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test3.sh 4 > "$T/out" 2>&1 &
pid=$!; n=0; while ! grep -q READY "$T/out" 2>/dev/null; do n=$((n+1)); [ $n -lt 100 ] || { cat "$T/out"; echo "loopmount: FAILED, third killed session did not start"; exit 1; }; sleep 0.2; done
kill -9 $pid; wait $pid 2>/dev/null || true; pkill -9 -f "$T/t/" || true; sleep 1
run3 5 && grep -q inside "$T/out" || { cat "$T/out"; echo "loopmount: FAILED, image inside the rootfs not recovered"; exit 1; }
echo "loopmount: ok (killed session, image inside the rootfs)"
# POSIX ACLs are saved; a full partition refuses a shared writable mmap and a new directory
gcc -O1 -static -o "$rf/bin/loopfull" tests/guests/loopfull_guest.c 2>/dev/null || skip "cannot build a static guest"
cat > "$rf/test4.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
acl() { getfacl -cnp "$1" | grep -qx "$2"; }
truncate -s 16M /host/a.img && mkfs.ext4 -q -F /host/a.img && mount -o loop /host/a.img /mnt || no mount
echo a > /mnt/f && mkdir /mnt/d && setfacl -m u:1000:rw /mnt/f && setfacl -d -m u:1001:rx /mnt/d && setfacl -m u:1002:r /mnt || no setfacl
echo moved > /mnt/m && mv /mnt/m /mnt/d/m && echo b > /mnt/d/new && mkdir /mnt/d/sub || no create
acl /mnt/d/new 'user:1001:r-x.*' && acl /mnt/d/sub default:user:1001:r-x || no "default acl not visible at once"
acl /mnt/d/m 'user:1001:r-x.*' && no "a moved file took the default acl"
sync && sync && umount /mnt && mount -o loop /host/a.img /mnt || no write-back
acl /mnt/f user:1000:rw- && acl /mnt/d default:user:1001:r-x && acl /mnt/d/new 'user:1001:r-x.*' && acl /mnt user:1002:r-- && acl /mnt/d/sub default:user:1001:r-x || no "acl kept"
setfacl -b /mnt/f && setfacl -k /mnt/d && chmod 700 /mnt/d/new && umount /mnt && mount -o loop /host/a.img /mnt || no "write-back 2"
acl /mnt/f user:1000:rw- && no "removed acl came back"
acl /mnt/d default:user:1001:r-x && no "removed default acl came back"
[ "$(stat -c %a /mnt/d/new)" = 700 ] || no "mode after chmod"
umount /mnt && e2fsck -fn /host/a.img >/dev/null 2>&1 || no e2fsck
truncate -s 4M /host/s.img && mkfs.ext2 -q -F -b 1024 -N 2000 /host/s.img && mount -o loop /host/s.img /mnt || no "small mount"
loopfull /mnt/map 16777216 || no "mmap over holes of a full partition"
rm /mnt/map; dd if=/dev/zero of=/mnt/fill bs=1k status=none 2>/dev/null
i=0; while [ $i -lt 100 ]; do mkdir /mnt/d$i 2>/tmp/err || break; i=$((i+1)); done
[ $i -lt 100 ] && grep -qi "no space" /tmp/err || no "directories on a full partition ($i)"
rm -rf /mnt/fill /mnt/d*; umount /mnt || no "small write-back"
G
tar -C "$rf" -cf "$T/rf.tar" .
rm -rf "$T/img"; TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 256 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test4.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, ACL / full partition"; exit 1; }
echo "loopmount: ok (ACL, full partition)"
# modes without owner bits, the path walked (symlinks, relative paths), owners of symlinks / FIFOs / sockets, times, io_uring, mount -o sync
cat > "$rf/test9.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
u() { loopfull as 1000 /bin/sh -c "$1" 2>/dev/null; }
o() { loopfull as 1001 /bin/sh -c "$1" 2>/dev/null; }
again() { cd / && umount /mnt && e2fsck -fn /host/q.img >/dev/null 2>&1 && mount -o loop /host/q.img /mnt || no "write-back $1"; }
st() { stat -c "$1" "$2"; }
truncate -s 16M /host/q.img && mkfs.ext4 -q -F /host/q.img && mount -o loop /host/q.img /mnt || no mount
cd /mnt && mkdir own closed closed/open tmp && chown 1000:1000 own && chmod 700 closed && chmod 1777 tmp && echo p > public && echo in > closed/open/f \
    && echo z > own/zero && chown 1000:1000 own/zero && chmod 000 own/zero && ln -s /mnt/public closed/lnk && (umask 777; echo r > rootzero) || no setup
u 'cd /mnt/own && ln -s x l && mkfifo fi && loopfull sock s && ln -s x /mnt/tmp/l' || no "user creates"
chmod 755 own/s && mkdir -m 777 sk && loopfull sock sk/r && chmod 755 sk/r && ( cd sk && u 'loopfull sock rel' ) || no "socket owner"
[ "$(st %u own/s)" = 1000 ] && [ "$(st %u sk/rel)" = 1000 ] && [ "$(st %u sk/r)" = 0 ] || no "owner of a bound socket: $(st %u own/s) $(st %u sk/rel) $(st %u sk/r)"
u 'loopfull conn /mnt/sk/r'; [ $? = 1 ] || no "connect to a socket root just bound"
check() {
    [ "$(st %a /mnt/own/zero)" = 0 ] || no "$1 mode 000 shown: $(st %a /mnt/own/zero)"
    u 'cat /mnt/own/zero' && no "$1 owner reads its mode 000 file"
    [ "$(cat /mnt/own/zero)" = z ] && [ "$(cat /mnt/rootzero)" = r ] && [ "$(st %a /mnt/rootzero)" = 0 ] || no "$1 root and mode 000"
    u 'cat /mnt/closed/lnk' && no "$1 symlink in a closed directory"
    ( cd /mnt/closed/open && u 'cat f' >/dev/null ) || no "$1 relative path below a closed directory"
    u 'cat /mnt/closed/open/f' && no "$1 absolute path through a closed directory"
    [ "$(st %u:%g /mnt/own/l)" = 1000:1000 ] && [ "$(st %u /mnt/own/fi)" = 1000 ] && [ "$(st %u /mnt/own/s)" = 1000 ] || no "$1 owners: $(st %u:%g /mnt/own/l) $(st %u /mnt/own/fi) $(st %u /mnt/own/s)"
    o 'rm /mnt/tmp/l' && no "$1 sticky, symlink"
    o 'loopfull conn /mnt/own/s'; [ $? = 1 ] || no "$1 connect without write permission"
    u 'loopfull conn /mnt/own/s' || no "$1 connect by the owner"
    o 'touch /mnt/public' && no "$1 times of another's file"
    u 'touch /mnt/own/l /mnt/own/fi' && [ "$(st %u /mnt/own/x)" = 1000 ] || no "$1 times of own files, owner through a symlink"
    o ': > /mnt/tmp/../public.new' && no "$1 create without write permission"
    ln -sf /mnt/closed/made /mnt/tmp/dl; o ': > /mnt/tmp/dl' && no "$1 create through a dangling symlink"; rm /mnt/tmp/dl
    u 'loopfull uring /mnt/closed/open/f'; [ $? = 1 ] || no "$1 io_uring open refused"
    u 'loopfull uring /mnt/public' || no "$1 io_uring open"
}
check first
again 1; check second
chmod 600 /mnt/own/zero && chmod 644 /mnt/rootzero && again 2 && [ "$(st %a /mnt/own/zero)" = 600 ] && [ "$(st %a /mnt/rootzero)" = 644 ] && u 'cat /mnt/own/zero' >/dev/null || no "chmod of a mode 000 file: $(st %a /mnt/own/zero)"
cd / && umount /mnt && mount -o loop,sync /host/q.img /mnt || no "sync mount"
on_disk() { debugfs -R "cat /$1" /host/q.img 2>/dev/null; }
echo synced | dd of=/mnt/s conv=fsync status=none && [ "$(on_disk s)" = synced ] || no "fsync on a sync mount"
umount /mnt || no "last umount"
G
tar -C "$rf" -cf "$T/rf.tar" .
rm -rf "$T/img"; TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 256 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test9.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, paths / modes / owners"; exit 1; }
echo "loopmount: ok (paths, modes, owners, sync)"
# a large directory (indexed by name while it is written back): add, remove, rename, reuse the room; sockets
cat > "$rf/test7.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
again() { umount /mnt && e2fsck -fn /host/l.img >/dev/null 2>&1 && mount -o loop /host/l.img /mnt || no "write-back $1"; }
count() { set -- /mnt/big/*; echo $#; }
truncate -s 32M /host/l.img && mkfs.ext4 -q -F -b 1024 -N 8000 /host/l.img && mount -o loop /host/l.img /mnt || no mount
mkdir /mnt/big && cd /mnt/big || no mkdir
i=0; while [ $i -lt 2000 ]; do : > f$i || no create; i=$((i+1)); done
loopfull sock s0 || no bind
cd /; again 1; [ "$(count)" = 2001 ] && [ -S /mnt/big/s0 ] || no "first: $(count)"
i=0; while [ $i -lt 2000 ]; do rm /mnt/big/f$i || no rm; i=$((i+2)); done
i=1; while [ $i -lt 400 ]; do mv /mnt/big/f$i /mnt/big/renamed_to_a_much_longer_name_$i || no mv; i=$((i+2)); done
i=0; while [ $i -lt 600 ]; do echo $i > /mnt/big/n$i || no create; i=$((i+1)); done
ln /mnt/big/n1 /mnt/big/hard && mv /mnt/big/s0 /mnt/big/s1 || no ln
again 2; [ "$(count)" = 1602 ] && [ -S /mnt/big/s1 ] && [ ! -e /mnt/big/s0 ] && [ ! -e /mnt/big/f0 ] && [ -f /mnt/big/f1999 ] || no "second: $(count)"
[ -f /mnt/big/renamed_to_a_much_longer_name_399 ] && [ "$(cat /mnt/big/n599)" = 599 ] && [ "$(cat /mnt/big/hard)" = 1 ] || no names
rm /mnt/big/s1 && rm -rf /mnt/big && mkdir /mnt/big && : > /mnt/big/only || no "replace the directory"
again 3; [ "$(count)" = 1 ] && umount /mnt || no "third: $(count)"
G
# permissions of a non-root user: mode bits and ACLs, before and after a write-back
cat > "$rf/test8.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
u() { loopfull as 1000 /bin/sh -c "$1" 2>/dev/null; }
o() { loopfull as 1001 /bin/sh -c "$1" 2>/dev/null; }
truncate -s 16M /host/p.img && mkfs.ext4 -q -F /host/p.img && mount -o loop /host/p.img /mnt || no mount
cd /mnt && echo s > secret && chmod 600 secret && echo p > public && chmod 644 public && mkdir closed tmp own && echo in > closed/in && chmod 700 closed \
    && chmod 1777 tmp && chown 1000:1000 own && echo a > shared && chmod 600 shared && loopfull acl shared 1000 && echo r > tmp/roots || no setup
check() {
    u 'cat /mnt/public' >/dev/null || no "$1 read public"
    u 'cat /mnt/secret' && no "$1 read secret"
    u 'echo x >> /mnt/public' && no "$1 write public"
    u 'cat /mnt/closed/in' && no "$1 search closed"
    u 'cd /mnt && cat closed/in' && no "$1 relative"
    u 'echo x > /mnt/new' && no "$1 create in root"
    u 'rm -f /mnt/public' && no "$1 unlink"
    u 'mv /mnt/public /mnt/own/stolen' && no "$1 rename"
    u 'rm -f /mnt/tmp/roots' && no "$1 sticky"
    u 'chmod 777 /mnt/secret' && no "$1 chmod"
    u '[ -r /mnt/secret ]' && no "$1 access"
    u 'echo y >> /mnt/shared && cat /mnt/shared' >/dev/null || no "$1 acl grants"
    o 'cat /mnt/shared' && no "$1 acl refuses others"
    u 'echo z > /mnt/own/f && cat /mnt/own/f && mkdir /mnt/own/d && : > /mnt/own/d/g && rm -r /mnt/own/d /mnt/own/f' >/dev/null || no "$1 own directory"
    u 'echo t > /mnt/tmp/mine && chmod 600 /mnt/tmp/mine && rm /mnt/tmp/mine' || no "$1 own file in tmp"
    o 'echo t > /mnt/tmp/other' && u 'cat /mnt/tmp/other' >/dev/null && rm /mnt/tmp/other || no "$1 tmp of another"
}
check live
# a default ACL is taken at once, by what root and a user make
mkdir /mnt/def && chmod 777 /mnt/def && loopfull acl /mnt/def 1001 default && : > /mnt/def/byroot && u 'echo u > /mnt/def/byuser && mkdir /mnt/def/sub && : > /mnt/def/sub/x' || no "default acl: create"
o 'echo 1 >> /mnt/def/byroot && echo 1 >> /mnt/def/byuser && : > /mnt/def/sub/y' || no "default acl not taken"
[ "$(stat -c %u /mnt/def/byuser)" = 1000 ] || no "default acl: owner"
u 'mkdir /mnt/own/kd && echo k > /mnt/own/kd/k' || no create
[ "$(o 'stat -c %u:%g /mnt/secret')" = 0:0 ] || no "root file shown as the caller's"
chmod 000 shared && { u 'cat /mnt/shared' && no "chmod masks the acl"; }
chmod 660 shared && u 'cat /mnt/shared' >/dev/null || no "mask back"
cd / && umount /mnt && mount -o loop /host/p.img /mnt && cd /mnt || no write-back
check again
[ "$(stat -c %u:%g /mnt/own/kd)/$(stat -c %u:%g /mnt/own/kd/k)" = 1000:1000/1000:1000 ] || no "owner after write-back"
cd / && umount /mnt && e2fsck -fn /host/p.img >/dev/null 2>&1 || no e2fsck
G
# device nodes are shown, made and removed
cat > "$rf/test5.sh" <<'G'
export PATH=/bin
no() { echo "FAILED: $*"; exit 1; }
dev() { [ "$(stat -c '%F %t %T' "$1")" = "$2" ]; }
truncate -s 16M /host/n.img && mkfs.ext4 -q -F /host/n.img && debugfs -w -R "mknod old c 1 3" /host/n.img >/dev/null 2>&1 && mount -o loop /host/n.img /mnt || no mount
dev /mnt/old 'character special file 1 3' && [ -c /mnt/old ] || no "existing node shown: $(stat -c '%F %t %T' /mnt/old)"
mkdir /mnt/dev && mknod -m 666 /mnt/dev/null c 1 3 && mknod /mnt/dev/sda b 8 0 || no mknod
[ -c /mnt/dev/null ] && [ -b /mnt/dev/sda ] && [ "$(find /mnt/dev -type b)" = /mnt/dev/sda ] || no "new nodes shown"
cat /mnt/dev/sda >/dev/null 2>&1 && no "a node was opened"
umount /mnt && e2fsck -fn /host/n.img >/dev/null 2>&1 || no write-back
debugfs -R "stat dev/null" /host/n.img 2>/dev/null | grep -q 'character special' || no "not on disk"
mount -o loop /host/n.img /mnt && dev /mnt/dev/sda 'block special file 8 0' && dev /mnt/old 'character special file 1 3' && rm /mnt/old && umount /mnt || no again
debugfs -R "stat old" /host/n.img 2>&1 | grep -q 'not found' || no "removed node still there"
G
# a killed session of which something else (a temp cleaner) removed a file
cat > "$rf/test6.sh" <<'G'
export PATH=/bin
case $1 in
1) truncate -s 16M /host/c.img && mkfs.ext2 -q -F /host/c.img && mount -o loop /host/c.img /mnt && mkdir /mnt/dd && echo a > /mnt/cleaned && echo b > /mnt/removed && echo c > /mnt/moved && echo d > /mnt/dd/x && sync \
   && rm /mnt/removed && mv /mnt/moved /mnt/new && echo READY && sleep 60 ;;
2) mount -o loop /host/c.img /mnt && [ "$(cat /mnt/cleaned)" = a ] && [ "$(cat /mnt/dd/x)" = d ] && [ ! -e /mnt/removed ] && [ ! -e /mnt/moved ] && [ "$(cat /mnt/new)" = c ] && umount /mnt ;;
esac
G
tar -C "$rf" -cf "$T/rf.tar" .
rm -rf "$T/img"; TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" install lm "$T/rf.tar" --size 256 > "$T/inst" 2>&1 || { cat "$T/inst"; echo "loopmount: FAILED, install"; exit 1; }
run() { TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img timeout 120 "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh "$@"; }
run /test5.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, device nodes"; exit 1; }
echo "loopmount: ok (device nodes)"
run /test8.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, permissions"; exit 1; }
echo "loopmount: ok (permissions)"
run /test7.sh > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, large directory / sockets"; exit 1; }
echo "loopmount: ok (large directory, sockets)"
: > "$T/out"; TMPDIR=$T/t PEMU_TMPDIR=$T/t PEMU_ROOTFS_DIR=$T/img "$B/pemu" login lm -b "$T/host:/host" -w / /bin/sh /test6.sh 1 > "$T/out" 2>&1 &
pid=$!; n=0; while ! grep -q READY "$T/out" 2>/dev/null; do n=$((n+1)); [ $n -lt 100 ] || { cat "$T/out"; echo "loopmount: FAILED, cleaner session did not start"; exit 1; }; sleep 0.2; done
kill -9 $pid; wait $pid 2>/dev/null || true; pkill -9 -f "$T/t/" || true; sleep 1
rm -rf "$T"/t/.pemu-fuse-*-$pid/mnt/*/cleaned "$T"/t/.pemu-fuse-*-$pid/mnt/*/dd
run /test6.sh 2 > "$T/out" 2>&1 || { cat "$T/out"; echo "loopmount: FAILED, recovery after a cleaner"; exit 1; }
echo "loopmount: ok (recovery keeps what a cleaner removed)"
