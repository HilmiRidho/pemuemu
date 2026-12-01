/* host-side test of src/proot/tar.inc.h.  usage: test_tar [IMAGE SIZE TARFILE [strip]]  (no argument: a small generated tarball)  SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>
#include <sched.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#define HOP_pread64 SYS_pread64
#define HOP_pwrite64 SYS_pwrite64
#define HOP_fcntl SYS_fcntl
#define HOP_fsync SYS_fsync
#define HOP_ftruncate SYS_ftruncate
#define HOP_read SYS_read
static long hs(long nr, long a, long b, long c, long d, long e, long f) { long r = syscall(nr, a, b, c, d, e, f); return r == -1 ? -errno : r; }
#include "../../src/proot/extfs.inc.h"
#include "../../src/proot/tar.inc.h"
int main(int argc, char **argv) {
    char tmpimg[64] = "", tmptar[64] = "", cmd[512], *av[5];
    if (argc < 4) {                                                       /* run.sh gives no arguments: a small tree packed with tar, a 32 MiB image, both gone when the test ends */
        snprintf(tmpimg, sizeof tmpimg, "/tmp/imgfs-tar-%d.img", (int) getpid()); snprintf(tmptar, sizeof tmptar, "/tmp/imgfs-tar-%d.tar", (int) getpid());
        snprintf(cmd, sizeof cmd, "d=/tmp/imgfs-tar-%d.d; rm -rf $d; mkdir -p $d/usr/bin $d/etc && echo hello > $d/etc/motd && ln -s motd $d/etc/link && ln $d/etc/motd $d/etc/hard && tar -C $d -cf %s . && rm -rf $d", (int) getpid(), tmptar);
        if (system(cmd) != 0) { puts("cannot make a tar file (is tar installed?)"); return 1; }
        av[0] = argv[0]; av[1] = tmpimg; av[2] = "33554432"; av[3] = tmptar; av[4] = NULL; argv = av; argc = 4;
    }
    int fd = open(argv[1], O_RDWR | O_CREAT, 0644), tf = open(argv[3], O_RDONLY);
    if (*tmpimg) { unlink(tmpimg); unlink(tmptar); }
    long r = img_mkfs(fd, strtoull(argv[2], 0, 0)); if (r < 0) { printf("mkfs %ld\n", r); return 1; }
    static unsigned char buf[IMG_TARBUF]; struct img_tarst t = { .fd = tf, .strip = argc > 4 ? atoi(argv[4]) : 0, .flags = 1, .buf = buf };
    r = img_untar(&t);
    printf("untar %ld: %u files, %u dirs, %u links, %u special, %u skipped\n", r, t.nfile, t.ndir, t.nlink, t.nspecial, t.nskip);
    img_fsync(); close(fd); return r != 0;
}
