/* host-side test of img_resize (src/proot/extfs.inc.h; the test uses libc, the code under test does not): grow and shrink images made by img_mkfs and by  SPDX-License-Identifier: Apache-2.0
 * mke2fs, check the numbers, the data that was there (also what had to move: inodes, directories, hard links, indirect blocks), new data in the new groups, an
 * image whose data does not fit stays as it was, and (when e2fsprogs is installed) that e2fsck finds the result clean. */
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
static int fails, have_fsck;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define MIB (1024ull * 1024)

static char path[128];
static int fd = -1;
static unsigned char pat(uint64_t i, unsigned salt) { return (unsigned char) (i * 31 + (i >> 12) + salt); }
static uint32_t mkf(uint32_t dir, const char *n) { uint32_t i = 0; long r = img_create(dir, n, strlen(n), S_IFREG | 0644, 0, 0, 0, NULL, &i); CHECK(r == 0, "create %s: %ld", n, r); return i; }
static void put(uint32_t ino, uint64_t n, unsigned salt) {          /* n bytes of a pattern, in 1 MiB pieces */
    static unsigned char b[MIB];
    for (uint64_t o = 0; o < n; o += MIB) {
        size_t k = n - o < MIB ? (size_t) (n - o) : (size_t) MIB;
        for (size_t i = 0; i < k; i++) b[i] = pat(o + i, salt);
        long r = img_write(ino, o, b, k); CHECK(r == (long) k, "write at %llu: %ld", (unsigned long long) o, r); if (r != (long) k) return;
    }
}
static int same(uint32_t ino, uint64_t n, unsigned salt) {
    static unsigned char b[MIB];
    for (uint64_t o = 0; o < n; o += MIB) {
        size_t k = n - o < MIB ? (size_t) (n - o) : (size_t) MIB;
        long r = img_read(ino, o, b, k); if (r != (long) k) return 0;
        for (size_t i = 0; i < k; i++) if (b[i] != pat(o + i, salt)) return 0;
    }
    return 1;
}
static void fsck(const char *what) {
    if (!have_fsck) return;
    char cmd[200]; snprintf(cmd, sizeof cmd, "e2fsck -fn %s >/tmp/imgfs-resize-fsck.out 2>&1", path);
    int rc = system(cmd);
    if (rc != 0) { printf("e2fsck (%s):\n", what); fflush(stdout); if (system("cat /tmp/imgfs-resize-fsck.out")) puts("(no log)"); }
    CHECK(rc == 0, "e2fsck found errors %s", what);
}
static uint32_t mk_in_group(uint32_t g, const char *nm) {           /* a file whose inode (and so its data) is in group g: img_create always starts at the parent's group */
    struct img_ii d, ni; uint32_t ino = 0; long r;
    img_enter(1);
    r = extfs_iget(IMG_ROOT, &d);
    if (r == 0) r = extfs_ialloc(g * imgfs.ipg + 1, 0, &ino);
    if (r == 0) { memset(&ni, 0, sizeof ni); ni.mode = S_IFREG | 0644; ni.atime = ni.ctime = ni.mtime = extfs_now(); ni.links = 1; r = extfs_iput(ino, &ni); }
    if (r == 0) r = extfs_dadd(&d, nm, strlen(nm), ino, extfs_ft(S_IFREG));
    if (r == 0) { d.mtime = d.ctime = extfs_now(); r = extfs_iput(IMG_ROOT, &d); }
    r = img_leave(r);
    CHECK(r == 0 && (ino - 1) / imgfs.ipg == g, "inode in group %u: r %ld ino %u", g, r, ino);
    return ino;
}
static uint32_t look(uint32_t dir, const char *n) { uint32_t i = 0; long r = img_lookup(dir, n, strlen(n), &i); CHECK(r == 0, "lookup %s: %ld", n, r); return i; }
static uint32_t mkd(uint32_t dir, const char *n) { uint32_t i = 0; long r = img_create(dir, n, strlen(n), S_IFDIR | 0755, 0, 0, 0, NULL, &i); CHECK(r == 0, "mkdir %s: %ld", n, r); return i; }
static uint32_t mkdir_in_group(uint32_t parent, uint32_t g, const char *nm) {   /* a directory whose inode (and so what is created in it) is in group g */
    struct img_ii d, ni; uint32_t ino = 0, phys; int isnew; long r;
    img_enter(1);
    r = extfs_iget(parent, &d);
    if (r == 0) r = extfs_ialloc(g * imgfs.ipg + 1, 1, &ino);
    if (r == 0) {
        uint32_t now = extfs_now(), gstart = ((ino - 1) / imgfs.ipg) * imgfs.bpg + imgfs.fdb;
        memset(&ni, 0, sizeof ni); ni.mode = S_IFDIR | 0755; ni.atime = ni.ctime = ni.mtime = now; ni.links = 2;
        r = extfs_bmap(&ni, 0, 1, gstart, &phys, &isnew);
        if (r == 0) { unsigned char *b = extfs_bget(phys, 0, 1); if (!b) r = -EIO; else { memset(b, 0, imgfs.bs); extfs_dput(b, ino, 12, ".", 1, 2); extfs_dput(b + 12, parent, imgfs.bs - 12, "..", 2, 2); ni.size = imgfs.bs; } }
        if (r == 0) r = extfs_iput(ino, &ni);
        if (r == 0) r = extfs_dadd(&d, nm, strlen(nm), ino, extfs_ft(S_IFDIR));
        if (r == 0) { d.links++; d.mtime = d.ctime = now; r = extfs_iput(parent, &d); }
    }
    r = img_leave(r);
    CHECK(r == 0 && (ino - 1) / imgfs.ipg == g, "directory in group %u: r %ld ino %u", g, r, ino);
    return ino;
}
static uint64_t filesize(void) { struct stat st; return fstat(fd, &st) == 0 ? (uint64_t) st.st_size : 0; }
/* what test_contents builds in group g of the image: a directory with files (one big enough for double indirect blocks), a subdirectory, a symlink, a hard link in the root */
static uint64_t szA = 7 * MIB + 5, szB = 30 * MIB + 3, szC = MIB, szR = 5 * MIB, szK = 2 * MIB;      /* the sizes of the files build() makes; small for the crash series */
static void build(uint32_t g) {
    uint32_t d = mkdir_in_group(IMG_ROOT, g, "d3");
    uint32_t a = mkf(d, "a"); put(a, szA, 11);
    uint32_t b = mkf(d, "b"); put(b, szB, 12);
    uint32_t sub = mkd(d, "sub"); uint32_t c = mkf(sub, "c"); put(c, szC, 15);
    uint32_t sl = 0; CHECK(img_create(d, "sl", 2, S_IFLNK | 0777, 0, 0, 0, "a", &sl) == 0, "symlink");
    CHECK(img_link(a, IMG_ROOT, "alink", 5) == 0, "hard link");
    for (int i = 0; i < 40; i++) { char n[16]; snprintf(n, sizeof n, "s%d", i); uint32_t f = mkf(d, n); put(f, 3000 + (uint64_t) i * 700, 20 + (unsigned) i); }
    uint32_t r2 = mk_in_group(g > 1 ? g - 1 : 0, "r2"); put(r2, szR, 13);
    uint32_t keep = mkf(IMG_ROOT, "keep"); put(keep, szK, 14);
}
static void verify(const char *what) {                                  /* everything build() made, found again by name */
    uint32_t d = look(IMG_ROOT, "d3"), a = look(d, "a"), b = look(d, "b"), sub = look(d, "sub"), c = look(sub, "c");
    CHECK(same(a, szA, 11), "%s: a", what);
    CHECK(same(b, szB, 12), "%s: b", what);
    CHECK(same(c, szC, 15), "%s: sub/c", what);
    CHECK(look(IMG_ROOT, "alink") == a, "%s: the hard link is the same inode as a", what);
    CHECK(look(sub, "..") == d && look(sub, ".") == sub && look(d, ".") == d && look(d, "..") == IMG_ROOT, "%s: . and ..", what);
    char l[8] = ""; CHECK(img_readlink(look(d, "sl"), l, sizeof l) == 1 && l[0] == 'a', "%s: symlink", what);
    for (int i = 0; i < 40; i++) { char n[16]; snprintf(n, sizeof n, "s%d", i); if (!same(look(d, n), 3000 + (uint64_t) i * 700, 20 + (unsigned) i)) { CHECK(0, "%s: %s", what, n); break; } }
    CHECK(same(look(IMG_ROOT, "r2"), szR, 13) && same(look(IMG_ROOT, "keep"), szK, 14), "%s: r2 and keep", what);
}

static void remount(void) { CHECK(img_mount(fd) == 0, "remount"); }
static long rsz(uint64_t bytes, uint32_t *nb) {                         /* every resize of these tests is journaled, as pemu resize does it */
    char jp[160]; snprintf(jp, sizeof jp, "%s.journal", path);
    int jfd = open(jp, O_RDWR | O_CREAT | O_TRUNC, 0600); CHECK(jfd >= 0, "journal file");
    long r = img_resize(bytes, nb, jfd);
    close(jfd);
    if (r == 0 || !img_jr.committed) unlink(jp);                       /* done, or undone */
    return r;
}
static long grow(uint64_t mib, uint32_t *nb) { return rsz(mib * MIB, nb); }
static long shrink(uint64_t mib, uint32_t *nb) { return rsz(mib * MIB, nb); }

/* ---- the journal: the "process" is killed at the n-th write of a resize (img_jr.crash_at), for every n (or a sample of them when there are many), and the
 * next start recovers: the image is then clean and has all its data, and it is either as it was before (size included) or completely resized. */
static void copyimg(const char *from, const char *to) { char cmd[300]; snprintf(cmd, sizeof cmd, "cp --sparse=always %s %s", from, to); if (system(cmd) != 0) { fails++; printf("FAIL: %s\n", cmd); } }
static uint64_t fsize_of(const char *p) { struct stat st; return stat(p, &st) == 0 ? (uint64_t) st.st_size : 0; }
static void vsm(const char *w) { verify(w); }
static void crash_series(const char *what, uint64_t newbytes, void (*chk)(const char *)) {     /* the base image is the file `path` and is not mounted */
    char base[96], work[112], jp[128]; snprintf(base, sizeof base, "%.90s", path); snprintf(work, sizeof work, "%.90s.work", base); snprintf(jp, sizeof jp, "%.100s.journal", work);
    uint64_t oldsize = fsize_of(base), newsize; uint32_t nb = 0, E; int sfd = fd;
    snprintf(path, sizeof path, "%.100s", work);                            /* fsck() and rsz() work on `path` */
    copyimg(base, work); fd = open(work, O_RDWR); CHECK(img_mount(fd) == 0, "%s: mount", what);
    memset(&img_jr, 0, sizeof img_jr);
    long r = rsz(newbytes, &nb); CHECK(r == 0, "%s: the resize itself: %ld", what, r);
    E = img_jr.events; newsize = fsize_of(work); chk(what); close(fd);
    CHECK(E > 20, "%s: only %u events", what, E);
    uint32_t step = E > 90 ? E / 60 : 1, tried = 0;
    for (uint32_t n = 1; n <= E; n += (n <= 25 || n + 25 > E) ? 1 : step) {
        copyimg(base, work); fd = open(work, O_RDWR); if (img_mount(fd) != 0) { CHECK(0, "%s: mount", what); break; }
        int jfd = open(jp, O_RDWR | O_CREAT | O_TRUNC, 0600);
        memset(&img_jr, 0, sizeof img_jr); img_jr.crash_at = n;
        r = img_resize(newbytes, &nb, jfd);
        int died = img_jr.dead;
        close(jfd); close(fd);                                          /* the process is gone: its cache is lost */
        memset(&img_jr, 0, sizeof img_jr);
        fd = open(work, O_RDWR); jfd = open(jp, O_RDWR);                /* the next start */
        long rv = img_jr_recover(jfd, fd); close(jfd); unlink(jp);
        uint64_t sz = fsize_of(work);
        CHECK(died && r < 0 && rv >= 0, "%s: killed at event %u of %u: resize %ld, recovery %ld", what, n, E, r, rv);
        CHECK(rv == 2 ? sz == newsize : sz == oldsize, "%s: killed at event %u of %u: recovery %ld left a file of %llu bytes (old %llu, new %llu)", what, n, E, rv, (unsigned long long) sz, (unsigned long long) oldsize, (unsigned long long) newsize);
        long m = img_mount(fd); CHECK(m == 0, "%s: killed at event %u: mount after recovery: %ld", what, n, m);
        if (m == 0) { char w[160]; snprintf(w, sizeof w, "%s, killed at event %u of %u", what, n, E); chk(w); fsck(w); }
        close(fd); tried++;
        if (fails > 8) break;
    }
    printf("journal: %s: %u kill points tried (%u events)\n", what, tried, E);
    unlink(work); unlink(jp); fd = sfd;
}


int main(void) {
    have_fsck = system("command -v e2fsck >/dev/null 2>&1") == 0;
    snprintf(path, sizeof path, "/tmp/imgfs-resize-%d.img", (int) getpid());
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(fd >= 0, "open");
    CHECK(img_mkfs(fd, 64 * MIB) == 0, "mkfs");
    uint32_t nb = 0, dir = 0, f1 = 0, f2 = 0;
    CHECK(img_create(IMG_ROOT, "d", 1, S_IFDIR | 0755, 0, 0, 0, NULL, &dir) == 0, "mkdir");
    f1 = mkf(dir, "old"); put(f1, 6 * MIB + 77, 1);
    struct img_sf a, b; img_statfs(&a);
    fsck("after mkfs");

    /* 1. inside the last group: 64 -> 65 MiB (one group, 256 more blocks) */
    CHECK(grow(65, &nb) == 0, "grow 65"); CHECK(nb == 65 * 256, "nb %u", nb);
    img_statfs(&b); CHECK(b.blocks == a.blocks + 256 && b.bfree == a.bfree + 256 && b.files == a.files && b.ffree == a.ffree, "numbers after +1 MiB");
    CHECK(same(f1, 6 * MIB + 77, 1), "old data");
    fsck("after +1 MiB");
    /* 2. not larger / not bigger than a group's worth of anything */
    CHECK(grow(65, &nb) == -EINVAL, "same size");

    /* 3. new groups: 65 -> 300 MiB (3 groups: 128 + 128 + 44) */
    img_statfs(&a);
    CHECK(grow(300, &nb) == 0, "grow 300"); CHECK(nb == 300 * 256, "nb %u", nb);
    img_statfs(&b);
    CHECK(b.blocks == 300 * 256 && b.files == a.files + 2 * imgfs.ipg && b.ffree == a.ffree + 2 * imgfs.ipg, "inodes: %llu -> %llu", (unsigned long long) a.files, (unsigned long long) b.files);
    CHECK(b.bfree > a.bfree + 200 * 256 - 4 * 1024, "free blocks %llu -> %llu", (unsigned long long) a.bfree, (unsigned long long) b.bfree);
    CHECK(imgfs.ngrp == 3, "ngrp %u", imgfs.ngrp);
    CHECK(same(f1, 6 * MIB + 77, 1), "old data after +group");
    fsck("after growing to 300 MiB");
    /* new data lands in the new groups; inodes of the new groups work */
    f2 = mkf(dir, "big"); put(f2, 150 * MIB, 2);
    CHECK(same(f2, 150 * MIB, 2) && same(f1, 6 * MIB + 77, 1), "data after writing 150 MiB");
    for (int i = 0; i < 3000; i++) { char n[16]; snprintf(n, sizeof n, "f%d", i); (void) mkf(dir, n); }
    fsck("with data in the new groups");
    remount(); CHECK(imgfs.ngrp == 3 && imgfs.nblocks == 300 * 256, "geometry after remount");
    CHECK(same(f2, 150 * MIB, 2), "data after remount");

    /* 4. more steps, up to a full group boundary, and a step that is too small for a group */
    CHECK(grow(1000, &nb) == 0, "grow 1000"); CHECK(grow(2048, &nb) == 0 && nb == 2048 * 256, "grow 2048: %u", nb);
    CHECK(same(f2, 150 * MIB, 2), "data after 2048");
    fsck("after growing to 2048 MiB");
    uint32_t tiny = imgfs.ipg * 128 / imgfs.bs + 2 + 16;          /* blocks a last group needs: its tables plus a little room */
    CHECK(rsz((uint64_t) (2048 * 256 + 1) * 4096, &nb) == 0 && nb == 2048 * 256 + tiny && imgfs.ngrp == 17, "a tail too small for a group is rounded up (never smaller than asked): nb %u ngrp %u", nb, imgfs.ngrp);
    fsck("with a small last group");
    CHECK(rsz((uint64_t) (2048 * 256 + 32768 + 1) * 4096, &nb) == 0 && nb == 2048 * 256 + 32768 + tiny && imgfs.ngrp == 18, "group 17 is filled up, the next tail is rounded up: nb %u ngrp %u", nb, imgfs.ngrp);
    fsck("with a dropped tail group");
    close(fd); unlink(path);

    /* 5. past 16 GiB: one descriptor block holds 128 groups, the image switches to meta_bg and the descriptors move into the groups */
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 1024 * MIB) == 0, "mkfs 1 GiB");
    CHECK(rsz(3ull * 1024 * 1024 * MIB, &nb) == -EFBIG && nb == IMG_MAXG * 32768u, "beyond 2 TiB: %u", nb);
    CHECK(grow(16 * 1024, &nb) == 0 && nb == 16 * 1024 * 256 && imgfs.ngrp == 128 && !imgfs.meta, "16 GiB, classic layout: groups %u", imgfs.ngrp);
    fsck("at 16 GiB (all backup groups)");
    uint32_t h1 = mk_in_group(100, "g100"); put(h1, 3 * MIB, 5);
    CHECK(grow(16 * 1024 + 300, &nb) == 0 && imgfs.meta && imgfs.fmb == 1 && imgfs.ngrp == 131, "past the table: meta %d fmb %u groups %u", imgfs.meta, imgfs.fmb, imgfs.ngrp);
    fsck("switched to meta_bg (groups 128 .. 130)");
    CHECK(same(h1, 3 * MIB, 5), "data from before the switch");
    uint32_t h2 = mk_in_group(130, "g130"); put(h2, 3 * MIB, 6);
    CHECK(grow(40 * 1024, &nb) == 0 && imgfs.ngrp == 320, "40 GiB: groups %u", imgfs.ngrp);     /* meta group 1 complete (the copy in group 255), meta group 2 partial */
    fsck("40 GiB with meta_bg");
    uint32_t h3 = mk_in_group(255, "g255"), h4 = mk_in_group(300, "g300"), h5 = mk_in_group(243, "g243");
    put(h3, 2 * MIB, 7); put(h4, 4 * MIB, 8); put(h5, 1 * MIB, 9);
    CHECK(same(h2, 3 * MIB, 6) && same(h3, 2 * MIB, 7) && same(h4, 4 * MIB, 8) && same(h5, 1 * MIB, 9), "data in the meta_bg groups");
    fsck("data in meta_bg groups");
    remount(); CHECK(imgfs.meta && imgfs.fmb == 1 && imgfs.ngrp == 320, "meta_bg after remount");
    CHECK(same(h1, 3 * MIB, 5) && same(h4, 4 * MIB, 8), "data after remount");
    CHECK(grow(40 * 1024 + 5000, &nb) == 0 && imgfs.ngrp == 360, "meta group 2 grows (359 full groups and an 8 MiB tail): groups %u", imgfs.ngrp);
    CHECK(grow(70 * 1024, &nb) == 0 && imgfs.ngrp == 560, "70 GiB: groups %u", imgfs.ngrp);
    fsck("70 GiB");
    CHECK(same(h4, 4 * MIB, 8) && same(h3, 2 * MIB, 7), "data at 70 GiB");
    close(fd); unlink(path);

    /* 6. shrinking: inodes, directories and blocks of the removed groups move into the groups that stay */
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 512 * MIB) == 0, "mkfs 512 MiB");
    build(3);                                                           /* everything in the last group (the data of d3 is in group 3, r2 in group 2) */
    verify("before"); fsck("shrink test image");
    img_statfs(&a);
    CHECK(shrink(30, &nb) == -ENOSPC && imgfs.ngrp == 4 && filesize() == 512 * MIB, "does not fit: nb %u groups %u", nb, imgfs.ngrp);
    CHECK(nb * 4096ull > 45 * MIB && nb * 4096ull < 60 * MIB, "what the data needs: %llu MiB", (unsigned long long) nb * 4096 / MIB);
    CHECK(shrink(1, &nb) == -ENOSPC, "about 1 MiB (the last group is rounded up to hold its tables): nothing fits");
    img_statfs(&b); CHECK(a.blocks == b.blocks && a.bfree == b.bfree && a.ffree == b.ffree, "a refused shrink changes nothing");
    verify("after the refused shrink"); fsck("after the refused shrink");
    CHECK(shrink(200, &nb) == 0 && nb == 200 * 256 && imgfs.ngrp == 2 && filesize() == 200 * MIB, "shrink to 200 MiB: nb %u groups %u size %llu", nb, imgfs.ngrp, (unsigned long long) filesize() / MIB);
    verify("200 MiB"); fsck("after shrinking to 200 MiB");
    remount(); CHECK(imgfs.ngrp == 2 && imgfs.nblocks == 200 * 256, "geometry after remount"); verify("200 MiB, remounted");
    CHECK(shrink(150, &nb) == 0 && imgfs.ngrp == 2, "150 MiB (the last group shorter)"); verify("150 MiB"); fsck("150 MiB");
    CHECK(shrink(100, &nb) == 0 && imgfs.ngrp == 1 && filesize() == 100 * MIB, "100 MiB: one group, size %llu", (unsigned long long) filesize() / MIB);
    verify("100 MiB"); fsck("100 MiB");
    CHECK(shrink(100, &nb) == -EINVAL, "same size");
    CHECK(grow(700, &nb) == 0 && imgfs.ngrp == 6, "and bigger again"); verify("700 MiB"); fsck("grown again");
    uint32_t again = mkf(IMG_ROOT, "again"); put(again, 60 * MIB, 16);
    CHECK(shrink(400, &nb) == 0, "shrink again"); CHECK(same(look(IMG_ROOT, "again"), 60 * MIB, 16), "data written after growing"); verify("400 MiB"); fsck("400 MiB");
    close(fd); unlink(path);

    /* 7. shrinking a meta_bg image: groups with copies of the descriptors and a descriptor block of their own go away, the layout goes back to the classic one */
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 1024 * MIB) == 0, "mkfs 1 GiB");
    CHECK(grow(40 * 1024, &nb) == 0 && imgfs.meta && imgfs.ngrp == 320, "40 GiB with meta_bg");
    uint32_t m1 = mk_in_group(255, "m255"), m2 = mk_in_group(243, "m243"), md = mkdir_in_group(IMG_ROOT, 300, "m300"), m3 = mkf(md, "inside");
    put(m1, 3 * MIB, 31); put(m2, 2 * MIB, 32); put(m3, 4 * MIB, 33);
    fsck("meta_bg image before shrinking");
    CHECK(shrink(30 * 1024, &nb) == 0 && imgfs.meta && imgfs.ngrp == 240, "30 GiB: meta group 1 is cut: groups %u", imgfs.ngrp);
    CHECK(same(look(IMG_ROOT, "m255"), 3 * MIB, 31) && same(look(IMG_ROOT, "m243"), 2 * MIB, 32) && same(look(look(IMG_ROOT, "m300"), "inside"), 4 * MIB, 33), "data after 30 GiB");
    fsck("30 GiB");
    CHECK(shrink(20 * 1024, &nb) == 0 && imgfs.meta && imgfs.ngrp == 160, "20 GiB: groups %u", imgfs.ngrp); fsck("20 GiB");
    CHECK(shrink(10 * 1024, &nb) == 0 && !imgfs.meta && imgfs.ngrp == 80, "10 GiB: back to the classic layout: meta %d groups %u", imgfs.meta, imgfs.ngrp);
    CHECK(same(look(IMG_ROOT, "m255"), 3 * MIB, 31) && same(look(look(IMG_ROOT, "m300"), "inside"), 4 * MIB, 33), "data after 10 GiB");
    fsck("10 GiB (classic again)");
    remount(); CHECK(!imgfs.meta && imgfs.ngrp == 80, "after remount");
    CHECK(shrink(2 * 1024, &nb) == 0 && imgfs.ngrp == 16, "2 GiB"); fsck("2 GiB");
    CHECK(grow(20 * 1024, &nb) == 0 && imgfs.meta, "meta_bg again at 20 GiB"); fsck("regrown to 20 GiB");
    CHECK(same(look(IMG_ROOT, "m243"), 2 * MIB, 32), "data after the round trip");
    close(fd); unlink(path);

    /* 8. the journal: kill the resize at every write, recover */
    szA = 200 * 1024 + 5; szB = 5 * MIB + 3; szC = 50 * 1024; szR = MIB; szK = 100 * 1024;
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 160 * MIB) == 0, "mkfs 160 MiB"); build(1); close(fd);
    crash_series("shrink 160 -> 100 MiB", 100 * MIB, vsm);
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 64 * MIB) == 0, "mkfs 64 MiB"); build(0); close(fd);
    crash_series("grow 64 -> 400 MiB", 400 * MIB, vsm);
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 1024 * MIB) == 0, "mkfs 1 GiB"); CHECK(grow(16 * 1024, &nb) == 0, "16 GiB"); build(100); close(fd);
    crash_series("grow 16 GiB -> 16 GiB + 300 MiB (switch to meta_bg)", (16 * 1024 + 300) * MIB, vsm);
    fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(fd, 1024 * MIB) == 0, "mkfs 1 GiB"); CHECK(grow(17 * 1024, &nb) == 0 && imgfs.meta, "17 GiB"); build(130); close(fd);
    crash_series("shrink 17 GiB -> 8 GiB (meta_bg back to classic)", 8 * 1024 * MIB, vsm);
    szA = 7 * MIB + 5; szB = 30 * MIB + 3; szC = MIB; szR = 5 * MIB; szK = 2 * MIB;
    unlink(path);
    {   /* a journal that is not complete, torn or of another image */
        char jp[160]; snprintf(jp, sizeof jp, "%s.journal", path);
        fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(img_mkfs(fd, 64 * MIB) == 0, "mkfs A");
        int jfd = open(jp, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(img_jr_recover(jfd, fd) == 0, "an empty journal is nothing to recover");
        memset(&img_jr, 0, sizeof img_jr); CHECK(img_jr_begin(jfd) == 0, "begin");     /* a header and no record: undoing it changes nothing */
        img_jr.on = 0; CHECK(img_jr_recover(jfd, fd) == 1, "a journal without records");
        char path2[112]; snprintf(path2, sizeof path2, "%.100s.B", path);
        int fd2 = open(path2, O_RDWR | O_CREAT | O_TRUNC, 0644); CHECK(img_mkfs(fd2, 64 * MIB) == 0, "mkfs B");
        CHECK(img_jr_recover(jfd, fd2) == -EINVAL, "the journal of another image is refused");
        unsigned char junk[512]; memset(junk, 0x5a, sizeof junk); CHECK(pwrite(jfd, junk, sizeof junk, 0) == (ssize_t) sizeof junk, "spoil the header");
        CHECK(img_jr_recover(jfd, fd) == 0, "a header that fails its crc is nothing to recover");
        close(jfd); close(fd); close(fd2); unlink(jp); unlink(path2); unlink(path);
    }
    fd = -1;
    /* 9. images from mke2fs: plain, without sparse_super, born with meta_bg, with 1 KiB blocks; and one with a resize inode, which is left to resize2fs */
    if (have_fsck && system("command -v mke2fs >/dev/null 2>&1") == 0) {
        static const struct { const char *args; uint32_t from_mib, to_mib, shr_mib; const char *what; } k[] = {
            { "-b 4096 -O ^resize_inode",                    200, 777,  300, "plain ext2" },
            { "-b 4096 -O ^resize_inode,^sparse_super",      200, 777,  300, "no sparse_super (every group has copies)" },
            { "-b 4096 -O ^resize_inode,meta_bg",            200, 777,  300, "born with meta_bg" },
            { "-b 1024 -O ^resize_inode",                    100, 400,  120, "1 KiB blocks (more than 32 groups: the switch to meta_bg)" },
            { "-b 1024 -O ^resize_inode,meta_bg",            100, 400,  120, "1 KiB blocks with meta_bg" },
            { "-b 4096 -O ^resize_inode -N 100000",          200, 3000, 1000, "few inodes per group" },
            { "-b 4096 -O ^resize_inode -N 20000",          32768, 33000, 4096, "a descriptor table of 2 blocks: meta_bg, and back to the classic layout with 1 block" },
        };
        for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
            char cmd[300];
            snprintf(cmd, sizeof cmd, "mke2fs -q -F -t ext2 -I 128 %s %s %uM >/dev/null 2>&1", k[i].args, path, k[i].from_mib);
            if (system(cmd) != 0) { printf("mke2fs (%s) failed, skipped\n", k[i].what); continue; }
            fd = open(path, O_RDWR); long m = img_mount(fd); CHECK(m == 0, "mount: %s: %ld", k[i].what, m); if (m) { close(fd); continue; }
            uint32_t g = mkf(IMG_ROOT, "x"); put(g, 5 * MIB, 3);
            long r = grow(k[i].to_mib, &nb);
            CHECK(r == 0 && nb == k[i].to_mib * MIB / imgfs.bs, "%s: grow: %ld, %u blocks", k[i].what, r, nb);
            CHECK(same(g, 5 * MIB, 3), "%s: data", k[i].what);
            uint32_t hg = mk_in_group(imgfs.ngrp - 1, "last"); put(hg, MIB, 4);
            CHECK(same(hg, MIB, 4), "%s: data in the last group", k[i].what);
            char w[120]; snprintf(w, sizeof w, "mke2fs image: %s", k[i].what); fsck(w);
            remount(); CHECK(same(hg, MIB, 4) && same(g, 5 * MIB, 3), "%s: after remount", k[i].what);
            if (k[i].shr_mib) {                                         /* and smaller: what is in the last groups moves */
                build(imgfs.ngrp - 1); verify(k[i].what);
                r = shrink(k[i].shr_mib, &nb);
                CHECK(r == 0 && nb == k[i].shr_mib * MIB / imgfs.bs, "%s: shrink: %ld, %u blocks", k[i].what, r, nb);
                verify(k[i].what); snprintf(w, sizeof w, "mke2fs image: %s, shrunk", k[i].what); fsck(w);
                remount(); verify(k[i].what);
                if (i == sizeof k / sizeof *k - 1) CHECK(!imgfs.meta && imgfs.gdtn == 1, "%s: the classic table has %u block(s), meta %d", k[i].what, imgfs.gdtn, imgfs.meta);
            }
            close(fd);
        }
        char cmd[300];
        snprintf(cmd, sizeof cmd, "mke2fs -q -F -t ext2 -b 4096 -I 128 %s 200M >/dev/null 2>&1", path);
        if (system(cmd) == 0) {
            fd = open(path, O_RDWR);
            if (img_mount(fd) == 0) CHECK(grow(777, &nb) == -ENOTSUP, "resize_inode images are left to resize2fs");
            close(fd);
        }
        unlink(path);
    } else printf("e2fsprogs missing: the mke2fs and e2fsck steps were skipped\n");
    if (fails) { printf("test_extfs_resize: %d failed\n", fails); return 1; }
    printf("test_extfs_resize: ok\n");
    return 0;
}
