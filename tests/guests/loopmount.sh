# run inside the guest by tests/integration/loopmount.sh: ext2 on loop partitions, mounted, changed, written back.  Checked with e2fsck.
export PATH=/bin
f=0; ok(){ if eval "$1"; then :; else echo "FAILED: $1"; f=1; fi; }
run(){ disk=$1
rm -f $disk; truncate -s 64M $disk
printf 'label: dos\n2048,65536,83\n,,83\n' | sfdisk -q $disk || { echo FAILED sfdisk; f=1; }
ok 'losetup /dev/loop0 $disk'
ok 'mkfs.ext2 -q /dev/loop0p1'
ok 'mkfs.ext4 -q /dev/loop0p2'
ok 'mount /dev/loop0p2 /mnt && grep -q "loop0p2 /mnt ext2 rw" /proc/mounts && echo hi > /mnt/x && umount /mnt && mount /dev/loop0p2 /mnt && [ "$(cat /mnt/x)" = hi ] && umount /mnt'
ok 'mount /dev/loop0p1 /mnt'
ok 'grep -q "/dev/loop0p1 /mnt ext2 rw" /proc/mounts'
ok '! mount -t ext2 /dev/loop0p1 /tmp'
ok '[ "$(stat -f -c %b /mnt)" -lt 20000 ]'
free0=$(stat -f -c %f /mnt); dd if=/bin/bash of=/mnt/grow status=none
ok '[ "$(stat -f -c %f /mnt)" -lt $free0 ]'
ok 'setfattr -n user.color -v blue /mnt/grow'
exec 3>/mnt/busy
ok '! umount /mnt 2>/dev/null'
exec 3>&-
rm /mnt/busy
ok 'mkdir -p /mnt/a/b'
ok 'echo hello > /mnt/a/b/f'
ok 'ln -s b/f /mnt/a/l'
ok 'ln /mnt/a/b/f /mnt/a/hard'
ok 'mkfifo /mnt/a/pipe'
ok 'dd if=/bin/bash of=/mnt/big bs=4096 status=none'
ok 'echo s > /mnt/secret && chmod 000 /mnt/secret'
ok 'echo x > /mnt/owned && chown 1000:1001 /mnt/owned && chmod 4755 /mnt/owned'
ok 'mkdir /mnt/locked && echo in > /mnt/locked/in && chmod 500 /mnt/locked'
ok 'umount /mnt'
ok 'e2fsck -fn /dev/loop0p1 >/dev/null'
ok 'mount -t ext2 /dev/loop0p1 /mnt'
ok '[ "$(getfattr --only-values -n user.color /mnt/grow)" = blue ] && setfattr -x user.color /mnt/grow'
ok '[ "$(cat /mnt/a/l)" = hello ]'
ok '[ "$(cat /mnt/a/hard)" = hello ]'
ok '[ -p /mnt/a/pipe ]'
ok 'cmp /bin/bash /mnt/big'
ok 'debugfs -R "stat secret" /dev/loop0p1 2>/dev/null | grep -q "Mode:  0000"'
ok '[ "$(stat -c %u:%g:%a /mnt/owned)" = 1000:1001:4755 ]'
ok 'debugfs -R "stat locked" /dev/loop0p1 2>/dev/null | grep -q "Mode:  0500"'
ok '[ "$(cat /mnt/locked/in)" = in ]'
# change, rename, delete
ok 'echo more >> /mnt/a/b/f'
ok 'mv /mnt/a/b /mnt/moved && rm /mnt/big /mnt/a/l && echo file > /mnt/a/l'
ok 'truncate -s 1M /mnt/sparse && mv /mnt/owned /mnt/owned2'
ok 'umount /mnt'
ok 'e2fsck -fn /dev/loop0p1 >/dev/null'
ok 'mount -o ro /dev/loop0p1 /mnt'
ok '! getfattr -n user.color /mnt/grow 2>/dev/null'
ok '[ "$(cat /mnt/moved/f)" = "hello
more" ]'
ok '[ ! -e /mnt/big ] && [ ! -e /mnt/a/b ] && [ "$(cat /mnt/a/l)" = file ]'
ok '[ "$(stat -c %u:%g /mnt/owned2)" = 1000:1001 ]'
ok '[ "$(stat -c %s /mnt/sparse)" = 1048576 ]'
ok '! echo discard 2>/dev/null > /mnt/ro_write'
ok 'umount /mnt'
ok 'mount /dev/loop0p1 /mnt && [ ! -e /mnt/ro_write ]'
# full: the write itself fails; deleting gives the room back
ok '! dd if=/dev/zero of=/mnt/huge bs=1M count=40 status=none 2>/tmp/err && grep -qi "no space" /tmp/err'
ok 'rm /mnt/huge && dd if=/bin/bash of=/mnt/after status=none && rm /mnt/after'
ok '! (i=0; while [ $i -lt 60 ]; do cat /bin/bash || exit 1; i=$((i+1)); done > /mnt/fill) 2>/dev/null'
ok '[ "$(stat -c %s /mnt/fill)" -lt 33554432 ]'
ok 'rm /mnt/fill'
# filling a hole is counted too
ok 'truncate -s 40M /mnt/huge && ! (i=0; while [ $i -lt 30 ]; do cat /bin/bash || exit 1; i=$((i+1)); done 1<>/mnt/huge) 2>/dev/null'
ok 'rm /mnt/huge'
# cp (copy_file_range from a file of the image)
ok 'cp /bin/bash /mnt/cp && cmp /bin/bash /mnt/cp && rm /mnt/cp'
# inodes run out
ok '! (i=0; while [ $i -lt 20000 ]; do : > /mnt/n$i || exit 1; i=$((i+1)); done) 2>/dev/null'
ok 'rm /mnt/n*'
ok 'umount /mnt'
ok 'e2fsck -fn /dev/loop0p1 >/dev/null'
ok 'losetup -d /dev/loop0'
# mount -o loop on a whole file
truncate -s 16M $disk.2; ok 'mkfs.ext2 -q -F $disk.2'
ok 'mount -o loop $disk.2 /mnt && echo w > /mnt/w && umount /mnt'
ok 'mount -o loop $disk.2 /mnt && [ "$(cat /mnt/w)" = w ] && umount /mnt'
ok '! losetup -d /dev/loop1 2>/dev/null'
# -o sync: on the partition without umount or sync (redirect, a program's exit, mkdir, rm)
ok 'mount -o loop,sync $disk.2 /mnt'
has(){ debugfs -R "stat $1" $disk.2 2>/dev/null | grep -q Inode:; }
ok 'echo live > /mnt/live && [ "$(debugfs -R "cat live" $disk.2 2>/dev/null)" = live ]'
ok 'cp /bin/bash /mnt/bin && has bin'
ok 'mkdir /mnt/d && has d'
ok 'rm /mnt/live && ! has live'
# written through per call: the writer is killed with the file still open
(exec 3>/mnt/open; echo held >&3; : > /tmp/held; exec sleep 30) & w=$!
i=0; while [ ! -e /tmp/held ] && [ $i -lt 300 ]; do i=$((i+1)); done
ok '[ "$(debugfs -R "cat open" $disk.2 2>/dev/null)" = held ]'
kill -9 $w; wait $w 2>/dev/null; rm -f /tmp/held
ok 'umount /mnt && e2fsck -fn $disk.2 >/dev/null'
rm -f $disk $disk.2
echo "$disk done, fail=$f"
}
run /tmp/disk.img
run /host/disk.img
exit $f
