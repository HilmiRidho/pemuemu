/* host-side test of src/proot/extfs.inc.h (uses libc, the code under test does not).  usage: test_extfs [IMAGE [mkfs-size-bytes]]  (no argument: a temporary 64 MiB image)  SPDX-License-Identifier: Apache-2.0 */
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
static long hs(long nr, long a, long b, long c, long d, long e, long f) { long r = syscall(nr, a, b, c, d, e, f); return r == -1 ? -errno : r; }
#include "../../src/proot/extfs.inc.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t mk(uint32_t dir, const char *n, uint32_t mode) { uint32_t i = 0; long r = img_create(dir, n, strlen(n), mode, 1000, 1000, 0, NULL, &i); CHECK(r == 0, "create %s: %ld", n, r); return i; }
int main(int argc, char **argv) {
    char tmpimg[64] = "", *av[3];
    if (argc < 2) {                                                       /* run.sh gives no arguments: a private image of 64 MiB, gone when the test ends */
        snprintf(tmpimg, sizeof tmpimg, "/tmp/imgfs-fs-%d.img", (int) getpid());
        av[0] = argv[0]; av[1] = tmpimg; av[2] = "67108864"; argv = av; argc = 3;
    }
    int fd = open(argv[1], O_RDWR | O_CREAT, 0644); CHECK(fd >= 0, "open");
    if (*tmpimg) unlink(tmpimg);
    if (argc > 2) CHECK(img_mkfs(fd, strtoull(argv[2], 0, 0)) == 0, "mkfs");
    else CHECK(img_mount(fd) == 0, "mount");
    struct img_sf sf; img_statfs(&sf); printf("blocks %llu free %llu inodes %llu free %llu\n", (unsigned long long) sf.blocks, (unsigned long long) sf.bfree, (unsigned long long) sf.files, (unsigned long long) sf.ffree);
    uint32_t d1 = mk(IMG_ROOT, "d1", S_IFDIR | 0755), d2 = mk(IMG_ROOT, "d2", S_IFDIR | 0755), sub = mk(d1, "sub", S_IFDIR | 0700);
    uint32_t f = mk(d1, "file", S_IFREG | 0644);
    /* data: crosses direct, single and double indirect (4 KiB blocks: 12 + 1024 + ...) */
    size_t N = 6 * 1024 * 1024 + 123; unsigned char *buf = malloc(N), *chk = malloc(N);
    for (size_t i = 0; i < N; i++) buf[i] = (unsigned char) (i * 7 + (i >> 12));
    CHECK(img_write(f, 0, buf, N) == (long) N, "write big");
    CHECK(img_read(f, 0, chk, N) == (long) N && !memcmp(buf, chk, N), "read big back");
    CHECK(img_write(f, 100, "HELLO", 5) == 5, "overwrite"); memcpy(buf + 100, "HELLO", 5);
    CHECK(img_write(f, UINT64_MAX, "TAIL", 4) == 4, "append");
    char t[8]; CHECK(img_read(f, N, t, 4) == 4 && !memcmp(t, "TAIL", 4), "append read");
    struct img_st st; CHECK(img_stat(f, &st) == 0 && st.size == N + 4 && st.uid == 1000, "stat size %llu", (unsigned long long) st.size);
    uint32_t sp = mk(d1, "sparse", S_IFREG | 0600);
    CHECK(img_write(sp, 5ull * 1024 * 1024 * 1024 + 10, "Z", 1) == 1, "sparse write at 5 GiB");   /* triple-indirect free zone: > 4 GiB through the double level */
    CHECK(img_read(sp, 4096, t, 4) == 4 && !memcmp(t, "\0\0\0\0", 4), "hole reads zero");
    CHECK(img_truncate(sp, 0) == 0, "truncate sparse to 0");
    CHECK(img_truncate(f, 10000) == 0, "truncate"); CHECK(img_stat(f, &st) == 0 && st.size == 10000, "trunc size");
    CHECK(img_write(f, 20000, "x", 1) == 1, "extend"); CHECK(img_read(f, 10000, t, 4) == 4 && !memcmp(t, "\0\0\0\0", 4), "zeros after shrink+extend");
    /* symlinks: fast and slow */
    char longt[300]; memset(longt, 'a', 299); longt[299] = 0;
    uint32_t l1 = 0, l2 = 0; CHECK(img_create(d1, "ln1", 3, S_IFLNK | 0777, 0, 0, 0, "short/target", &l1) == 0, "symlink fast");
    CHECK(img_create(d1, "ln2", 3, S_IFLNK | 0777, 0, 0, 0, longt, &l2) == 0, "symlink slow");
    char rb[400]; long n = img_readlink(l1, rb, sizeof rb); CHECK(n == 12 && !memcmp(rb, "short/target", 12), "readlink fast %ld", n);
    n = img_readlink(l2, rb, sizeof rb); CHECK(n == 299 && !memcmp(rb, longt, 299), "readlink slow %ld", n);
    /* device node, fifo */
    uint32_t dv = 0; CHECK(img_create(d1, "null", 4, S_IFCHR | 0666, 0, 0, ((uint64_t) 1 << 32) | 3, NULL, &dv) == 0, "mknod");
    CHECK(img_stat(dv, &st) == 0 && st.rdev == ((1u << 8) | 3), "rdev %llx", (unsigned long long) st.rdev);
    /* hard link, rename, unlink */
    CHECK(img_link(f, d2, "hl", 2) == 0, "link"); CHECK(img_stat(f, &st) == 0 && st.links == 2, "links 2");
    uint32_t gone = 0, left = 0, ino = 0;
    CHECK(img_rename(d1, "file", 4, d2, "moved", 5, 0, &gone) == 0, "rename file across dirs");
    CHECK(img_rename(d1, "sub", 3, d2, "sub2", 4, 0, &gone) == 0, "rename dir across dirs");
    CHECK(img_stat(d1, &st) == 0 && st.links == 2, "d1 links after dir moved out: %u", st.links);
    CHECK(img_stat(d2, &st) == 0 && st.links == 3, "d2 links after dir moved in: %u", st.links);
    CHECK(img_rename(d2, "d2x", 3, d1, "x", 1, 0, &gone) == -ENOENT, "rename missing");
    CHECK(img_rename(IMG_ROOT, "d2", 2, d2, "inside", 6, 0, &gone) == -EINVAL, "dir below itself");
    CHECK(img_lookup(d2, "sub2", 4, &ino) == 0 && ino == sub, "lookup moved dir");
    { uint32_t up = 0; CHECK(img_lookup(sub, "..", 2, &up) == 0 && up == d2, "'..' of moved dir"); }
    uint32_t g1 = mk(d2, "victim", S_IFREG | 0644); img_write(g1, 0, buf, 50000);
    CHECK(img_rename(d2, "moved", 5, d2, "victim", 6, 0, &gone) == 0 && gone == g1, "rename over file, gone=%u", gone);
    CHECK(img_release(gone) == 0, "release replaced");
    CHECK(img_rename(d2, "hl", 2, d2, "victim", 6, 1, &gone) == -EEXIST, "NOREPLACE");
    CHECK(img_unlink(d2, "victim", 6, 0, &ino, &left) == 0 && left == 1, "unlink one of two names");
    CHECK(img_unlink(d2, "hl", 2, 0, &ino, &left) == 0 && left == 0, "unlink last name"); CHECK(img_release(ino) == 0, "release");
    CHECK(img_unlink(d1, "sub", 3, 0x200, &ino, &left) == -ENOENT, "sub is gone from d1");
    CHECK(img_unlink(IMG_ROOT, "d2", 2, 0x200, &ino, &left) == -ENOTEMPTY, "rmdir non-empty");
    CHECK(img_unlink(d2, "sub2", 4, 0x200, &ino, &left) == 0, "rmdir"); CHECK(img_release(ino) == 0, "release dir");
    CHECK(img_unlink(d1, "null", 4, 0, &ino, &left) == 0 && img_release(ino) == 0, "unlink + release device node");
    CHECK(img_unlink(d1, "ln1", 3, 0, &ino, &left) == 0 && img_release(ino) == 0, "unlink + release fast symlink");
    CHECK(img_unlink(d1, "ln2", 3, 0, &ino, &left) == 0 && img_release(ino) == 0, "unlink + release slow symlink");
    CHECK(img_unlink(d1, "sparse", 6, 0, &ino, &left) == 0 && img_release(ino) == 0, "release sparse");
    /* many entries: the directory grows past one block, readdir pages through it */
    for (int i = 0; i < 400; i++) { char nm[40]; snprintf(nm, sizeof nm, "a_rather_long_file_name_number_%04d", i); mk(d1, nm, S_IFREG | 0644); }
    { uint64_t pos = 0; int total = 0; struct img_de de[16]; long k; while ((k = img_readdir(d1, &pos, de, 16)) > 0) total += (int) k; CHECK(total == 402, "readdir total %d (400 + . + ..)", total); }
    CHECK(img_setattr(d1, 1 | 2 | 16, 0700, 5, 0, 0, 12345) == 0 && img_stat(d1, &st) == 0 && st.mode == (S_IFDIR | 0700) && st.uid == 5 && st.mtime == 12345, "setattr");
    CHECK(img_create(d1, "a_rather_long_file_name_number_0001", 35, S_IFREG | 0644, 0, 0, 0, NULL, NULL) == -EEXIST, "EEXIST");
    img_fsync(); close(fd);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
