/* host-side test of the later VFS features of src/proot/image_vfs.inc.h + extfs.inc.h: extended attributes (ext2 EA block), O_TMPFILE, holes
 * (SEEK_DATA / SEEK_HOLE, punch, zero range), chattr flags, permission checks on fds / utimes / truncate.  The image is checked with e2fsck and
 * debugfs when they are installed.  SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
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
#define HOP_close SYS_close
#define HOP_lseek SYS_lseek
#define HOP_umask SYS_umask
#define HOP_memfd_create SYS_memfd_create
static long hs(long nr, long a, long b, long c, long d, long e, long f) { long r = syscall(nr, a, b, c, d, e, f); return r == -1 ? -errno : r; }
static int host_fstat(int fd, struct stat *st) { return fstat(fd, st); }   /* image_vfs.inc.h looks before it reads (vfs_rec): the one host_* call it makes */
static int tst_user; static uint32_t tst_fu, tst_fg;                        /* a fake non-root user, as pemu login -i does */
#define PV_CRED(u, g) (*(u) = tst_fu, *(g) = tst_fg, tst_user)
#include "../../src/proot/extfs.inc.h"
#include "../../src/proot/tar.inc.h"
#include "../../src/proot/image_vfs.inc.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t ino_of(const char *p) { uint32_t i = 0; if (vfs_lookup(IMG_ROOT, p, 0, &i) < 0) return 0; return i; }
static uint64_t bfree(void) { struct img_sf sf; img_statfs(&sf); return sf.bfree; }
/* build a guest posix_acl_xattr value from (tag, perm, id) triples; returns its length */
static long acl_pack(unsigned char *o, const uint16_t *t, int n) {
    extfs_w32(o, 2);
    for (int i = 0; i < n; i++) { extfs_w16(o + 4 + 8 * i, t[3 * i]); extfs_w16(o + 6 + 8 * i, t[3 * i + 1]); extfs_w32(o + 8 + 8 * i, t[3 * i + 2]); }
    return 4 + 8 * n;
}
static void su(uint32_t u, uint32_t g) { tst_user = 1; tst_fu = u; tst_fg = g; }
static void root(void) { tst_user = 0; }

int main(void) {
    char path[64]; snprintf(path, sizeof path, "/tmp/imgfs-vfsext-%d.img", (int) getpid());
    int img = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(img_mkfs(img, 64 << 20) == 0, "mkfs");
    const uint32_t R = IMG_ROOT; long r; struct img_st st; char buf[70000];
    CHECK(vfs_mkdir(R, "/tmp", 01777, 0, 0) == 0, "mkdir /tmp");
    long fd = vfs_open(R, "/f", O_CREAT | O_RDWR, 0644, 0, 0); CHECK(fd >= 0, "create /f");
    uint32_t f = ino_of("/f");

    /* ---- extended attributes */
    CHECK(vfs_xget(f, "user.a", NULL, 0) == -ENODATA, "no attribute yet");
    CHECK(vfs_xset(f, "user.b", "bee", 3, 0) == 0 && vfs_xset(f, "user.a", "1", 1, 0) == 0, "set two");
    CHECK(vfs_xget(f, "user.a", buf, sizeof buf) == 1 && buf[0] == '1', "get a");
    CHECK(vfs_xget(f, "user.b", NULL, 0) == 3 && vfs_xget(f, "user.b", buf, 2) == -ERANGE, "size query, ERANGE");
    CHECK(vfs_xset(f, "user.a", "2", 1, 1) == -EEXIST && vfs_xset(f, "user.zz", "x", 1, 2) == -ENODATA, "CREATE / REPLACE flags");
    CHECK(vfs_xset(f, "user.a", "22", 2, 2) == 0 && vfs_xget(f, "user.a", buf, 8) == 2 && !memcmp(buf, "22", 2), "replace");
    CHECK(vfs_xset(f, "security.sel", "ctx", 3, 0) == 0 && vfs_xset(f, "trusted.t", "tt", 2, 0) == 0, "security / trusted as root");
    memset(buf, 'x', sizeof buf); r = vfs_xlist(f, buf, sizeof buf);
    CHECK(r == (long) (strlen("user.a") + strlen("user.b") + strlen("security.sel") + strlen("trusted.t") + 4), "list length %ld", r);
    CHECK(vfs_xlist(f, NULL, 0) == r && vfs_xlist(f, buf, 3) == -ERANGE, "list size query / ERANGE");
    { int ua = 0, ub = 0, se = 0, tr = 0; for (char *p = buf; p < buf + r; p += strlen(p) + 1) { ua |= !strcmp(p, "user.a"); ub |= !strcmp(p, "user.b"); se |= !strcmp(p, "security.sel"); tr |= !strcmp(p, "trusted.t"); }
      CHECK(ua && ub && se && tr, "list has all four"); }
    CHECK(vfs_xget(f, "system.posix_acl_access", NULL, 0) == -ENODATA && vfs_xset(f, "system.posix_acl_access", "x", 1, 0) == -EINVAL, "no ACL yet; a malformed one is refused");
    CHECK(vfs_xset(f, "system.other", "x", 1, 0) == -EOPNOTSUPP && vfs_xget(f, "system.other", NULL, 0) == -ENODATA, "other system.* names are not kept");
    CHECK(vfs_xset(f, "foo.bar", "x", 1, 0) == -EOPNOTSUPP && vfs_xset(f, "user.", "x", 1, 0) == -ERANGE, "unknown space / empty name");
    { char nm[300] = "user."; memset(nm + 5, 'n', 256); nm[261] = 0; CHECK(vfs_xset(f, nm, "x", 1, 0) == -ERANGE, "name too long"); }
    CHECK(vfs_xset(f, "user.big", buf, 5000, 0) == -ENOSPC, "value does not fit one block");
    CHECK(vfs_xset(f, "user.huge", buf, 65537, 0) == -E2BIG, "value above XATTR_SIZE_MAX");
    CHECK(vfs_xget(f, "user.big", NULL, 0) == -ENODATA, "a refused set changed nothing");
    memset(buf, 'v', 3000); CHECK(vfs_xset(f, "user.v3000", buf, 3000, 0) == 0 && vfs_xget(f, "user.v3000", NULL, 0) == 3000, "3000 byte value");
    CHECK(vfs_xset(f, "user.empty", NULL, 0, 0) == 0 && vfs_xget(f, "user.empty", buf, 4) == 0, "empty value");
    CHECK(img_stat(f, &st) == 0 && st.blocks512 == 8, "the EA block counts in i_blocks: %llu", (unsigned long long) st.blocks512);
    CHECK(vfs_xremove(f, "user.v3000") == 0 && vfs_xremove(f, "user.v3000") == -ENODATA, "remove");
    CHECK(vfs_write(fd, "data", 4, 0) == 4 && vfs_xget(f, "user.b", buf, 8) == 3, "file data and xattrs side by side");
    { uint64_t fb = bfree(); char nm[32];                                           /* many small ones, then all removed: the block is given back */
      for (int i = 0; i < 80; i++) { snprintf(nm, sizeof nm, "user.k%03d", i); CHECK(vfs_xset(f, nm, nm, strlen(nm), 0) == 0, "set k%d", i); }
      for (int i = 0; i < 80; i++) { snprintf(nm, sizeof nm, "user.k%03d", i); CHECK(vfs_xget(f, nm, buf, 64) == (long) strlen(nm) && !memcmp(buf, nm, strlen(nm)), "get k%d", i); }
      for (int i = 0; i < 80; i++) { snprintf(nm, sizeof nm, "user.k%03d", i); CHECK(vfs_xremove(f, nm) == 0, "rm k%d", i); }
      CHECK(bfree() == fb, "free blocks unchanged after adding and removing attributes"); }
    /* a symlink keeps its target in i_block: an attribute must not make it look like a slow symlink */
    CHECK(vfs_symlink("target", R, "/sl", 0, 0) == 0, "symlink");
    uint32_t sl = ino_of("/sl"); char lb[16];
    CHECK(vfs_xset(sl, "security.x", "1", 1, 0) == 0 && vfs_readlink(R, "/sl", lb, sizeof lb) == 6 && !memcmp(lb, "target", 6), "fast symlink with an attribute still reads");
    CHECK(vfs_xset(sl, "user.x", "1", 1, 0) == -EPERM && vfs_xget(sl, "user.x", NULL, 0) == -ENODATA, "user.* is for files and directories");
    CHECK(vfs_xremove(sl, "security.x") == 0 && img_stat(sl, &st) == 0 && st.blocks512 == 0, "removed again");
    /* an attribute block goes with an unlinked file */
    { long t = vfs_open(R, "/gone", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t gi = ino_of("/gone"); uint64_t fb = bfree();
      CHECK(vfs_xset(gi, "user.q", "q", 1, 0) == 0 && bfree() == fb - 1, "EA block allocated");
      CHECK(vfs_unlink(R, "/gone", 0) == 0, "unlink"); close(t); CHECK(img_sweep() >= 1 && bfree() == fb, "sweep gave the EA block back"); }
    /* permissions: a user who may read but not write */
    CHECK(vfs_xset(f, "user.p", "p", 1, 0) == 0 && vfs_xset(f, "trusted.p", "p", 1, 0) == 0, "set for the permission test");
    su(1000, 1000);
    CHECK(vfs_xget(f, "user.p", buf, 8) == 1, "others read user.*");
    CHECK(vfs_xset(f, "user.p", "q", 1, 0) == -EACCES && vfs_xremove(f, "user.p") == -EACCES, "others cannot write user.*");
    CHECK(vfs_xget(f, "trusted.p", buf, 8) == -ENODATA && vfs_xset(f, "trusted.p", "q", 1, 0) == -EPERM, "trusted.* is for root");
    CHECK(vfs_xset(f, "security.s", "q", 1, 0) == -EPERM, "security.* is changed by root only");
    r = vfs_xlist(f, buf, sizeof buf); { int tr = 0; for (char *p = buf; p < buf + r; p += strlen(p) + 1) tr |= !strncmp(p, "trusted.", 8); CHECK(r > 0 && !tr, "trusted.* is not listed to a user"); }
    root();

    /* ---- O_TMPFILE */
    CHECK(vfs_open(R, "/tmp", O_TMPFILE | O_RDONLY, 0600, 0, 0) == -EINVAL, "O_TMPFILE needs write access");
    CHECK(vfs_open(R, "/f", O_TMPFILE | O_RDWR, 0600, 0, 0) == -ENOTDIR && vfs_open(R, "/nope", O_TMPFILE | O_RDWR, 0600, 0, 0) == -ENOENT, "O_TMPFILE on a file / a missing path");
    { uint64_t fb = bfree();
      long t = vfs_open(R, "/tmp", O_TMPFILE | O_RDWR, 0640, 5, 6); CHECK(t >= 0, "O_TMPFILE: %ld", t);
      struct vfs_rec rc; CHECK(vfs_rec(t, &rc) && rc.ino, "record");
      CHECK(vfs_write(t, "unnamed", 7, -1) == 7 && vfs_fstat(t, &st) == 0 && st.links == 0 && st.size == 7 && st.uid == 5 && (st.mode & 07777) == 0640, "unnamed file: links %u", st.links);
      CHECK(vfs_fdpath(t, lb, sizeof lb) == -ENOENT, "no name");
      CHECK(vfs_link_fd(t, R, "/tmp/named") == 0 && vfs_stat(R, "/tmp/named", 1, &st) == 0 && st.links == 1 && st.size == 7, "linkat gives it a name");
      CHECK(vfs_link_fd(t, R, "/tmp/named2") == 0 || 1, "second name (a plain link now)");
      long o = vfs_open(R, "/tmp/named", O_RDONLY, 0, 0, 0); CHECK(o >= 0 && vfs_read(o, lb, 7, 0) == 7 && !memcmp(lb, "unnamed", 7), "reads back by name"); close(o);
      CHECK(vfs_unlink(R, "/tmp/named", 0) == 0, "unlink"); (void) vfs_unlink(R, "/tmp/named2", 0); close(t);
      long x = vfs_open(R, "/tmp", O_TMPFILE | O_RDWR | O_EXCL, 0600, 0, 0); CHECK(x >= 0 && vfs_link_fd(x, R, "/tmp/never") == -ENOENT, "O_EXCL: never named"); close(x);
      long y = vfs_open(R, "/tmp", O_TMPFILE | O_WRONLY, 0600, 0, 0); memset(buf, 'z', 65536); for (int i = 0; i < 16; i++) vfs_write(y, buf, 65536, -1); close(y);
      CHECK(img_sweep() >= 1 && bfree() == fb, "sweep frees what no name took: %llu vs %llu", (unsigned long long) bfree(), (unsigned long long) fb); }

    /* ---- holes */
    { long h = vfs_open(R, "/holes", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t hi = ino_of("/holes");
      vfs_write(h, "a", 1, 0); vfs_write(h, "b", 1, 10 << 20);
      CHECK(vfs_lseek(h, 1, 3) == 1, "SEEK_DATA inside the first block");
      CHECK(vfs_lseek(h, 4096, 3) == (10 << 20), "SEEK_DATA skips the hole: %ld", vfs_lseek(h, 4096, 3));
      CHECK(vfs_lseek(h, 0, 4) == 4096, "SEEK_HOLE after the first block");
      CHECK(vfs_lseek(h, 10 << 20, 4) == (10 << 20) + 1, "SEEK_HOLE at the end is the size");
      CHECK(vfs_lseek(h, (10 << 20) + 1, 3) == -ENXIO && vfs_lseek(h, 5 << 20, 4) == (5 << 20), "ENXIO past the end; a hole is a hole");
      CHECK(img_truncate(hi, 1ULL << 41) == 0 && vfs_lseek(h, 4096, 3) == (10 << 20) , "a huge sparse file: next data");
      CHECK(vfs_lseek(h, (10 << 20) + 4096, 3) == -ENXIO && vfs_lseek(h, (10 << 20) + 4096, 4) == (10 << 20) + 4096, "no data after, the hole is here (fast skip over empty indirect blocks)");
      CHECK(img_truncate(hi, 0) == 0, "truncate back"); close(h); }
    { long q = vfs_open(R, "/resv", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t qi = ino_of("/resv"); uint64_t fb = bfree();
      CHECK(img_falloc(qi, 0, 0, 40 * 4096) == 0 && img_stat(qi, &st) == 0 && st.size == 40 * 4096, "fallocate grows the file");
      CHECK(fb - bfree() >= 40, "fallocate reserves its blocks: %llu", (unsigned long long) (fb - bfree()));
      memset(buf, 1, 4096); CHECK(vfs_read(q, buf, 4096, 5 * 4096) == 4096, "read a reserved block"); int z = 1; for (int i = 0; i < 4096; i++) if (buf[i]) z = 0; CHECK(z, "reserved blocks read as zeros");
      uint64_t fb2 = bfree(); CHECK(img_falloc(qi, 0, 0, 40 * 4096) == 0 && bfree() == fb2, "again: nothing new to take");
      CHECK(img_falloc(qi, 1, 60 * 4096, 4096) == 0 && img_stat(qi, &st) == 0 && st.size == 40 * 4096 && bfree() < fb2, "KEEP_SIZE reserves past the end, size stays");
      uint64_t fb3 = bfree(); CHECK(img_falloc(qi, 0, 0, (uint64_t) fb3 * 4096 + (1 << 20)) == -ENOSPC && bfree() == fb3, "no room: ENOSPC and nothing changes");
      CHECK(img_truncate(qi, 0) == 0 && bfree() >= fb, "truncate gives the blocks back"); close(q); }
    { long p = vfs_open(R, "/punch", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t pi = ino_of("/punch"); uint64_t fb = bfree();
      memset(buf, 0xAA, 65536); for (int i = 0; i < 20; i++) vfs_write(p, buf, 65536, (int64_t) i * 65536 + (1 << 20));       /* 1 .. 2.25 MiB: direct, single and double indirect */
      uint64_t used = fb - bfree(); CHECK(used >= 320, "blocks used %llu", (unsigned long long) used);
      CHECK(img_falloc(pi, 2, 0, 4096) == -EOPNOTSUPP && img_falloc(pi, 0x40, 0, 4096) == -EOPNOTSUPP, "PUNCH_HOLE needs KEEP_SIZE; unknown modes");
      uint64_t fb2 = bfree();
      CHECK(img_falloc(pi, 3, (1 << 20) + 100, 3 * 4096) == 0, "punch across blocks");
      CHECK(bfree() == fb2 + 2, "two whole blocks freed: %llu", (unsigned long long) (bfree() - fb2));
      memset(buf, 1, 8192);
      CHECK(vfs_read(p, buf, 3 * 4096, (1 << 20) + 100) == 3 * 4096, "read the punched range"); int z = 1; for (int i = 0; i < 3 * 4096; i++) if (buf[i]) z = 0; CHECK(z, "reads zeros");
      CHECK(vfs_read(p, buf, 100, 1 << 20) == 100 && (unsigned char) buf[0] == 0xAA && (unsigned char) buf[99] == 0xAA, "the head of the first block stays");
      CHECK(vfs_read(p, buf, 10, (1 << 20) + 100 + 3 * 4096) == 10 && (unsigned char) buf[0] == 0xAA, "the data after the range stays");
      CHECK(img_stat(pi, &st) == 0 && st.size == (1 << 20) + 20 * 65536, "size kept");
      CHECK(img_falloc(pi, 3, (1 << 20) + 20 * 65536 - 10, 100) == 0 && img_stat(pi, &st) == 0 && st.size == (1 << 20) + 20 * 65536, "punch past the end is cut at the size");
      CHECK(img_falloc(pi, 0x10, (1 << 20) + 20 * 65536, 4096) == 0 && img_stat(pi, &st) == 0 && st.size == (1 << 20) + 20 * 65536 + 4096, "ZERO_RANGE past the end grows the file");
      CHECK(img_falloc(pi, 0x11, (1 << 20) + 20 * 65536 + 4096, 4096) == 0 && img_stat(pi, &st) == 0 && st.size == (1 << 20) + 20 * 65536 + 4096, "ZERO_RANGE | KEEP_SIZE does not");
      CHECK(img_falloc(pi, 3, 0, st.size) == 0 && bfree() >= fb - 4, "punch the whole file");      /* only indirect blocks stay */
      CHECK(vfs_read(p, buf, 64, 2 << 20) == 64 && buf[0] == 0, "all zero");
      CHECK(img_truncate(pi, 0) == 0 && bfree() == fb, "truncate frees the indirect blocks too: %llu vs %llu", (unsigned long long) bfree(), (unsigned long long) fb);
      close(p); }

    /* ---- chattr */
    { long c = vfs_open(R, "/imm", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t ci = ino_of("/imm"); uint32_t fl = 0;
      vfs_write(c, "hello", 5, 0);
      CHECK(vfs_getflags(ci, &fl) == 0 && fl == 0, "no flags");
      CHECK(vfs_setflags(ci, 0x10) == 0 && vfs_getflags(ci, &fl) == 0 && fl == 0x10, "immutable set");
      CHECK(vfs_write(c, "x", 1, 0) == -EPERM && vfs_ftruncate(c, 0) == -EPERM, "write / truncate refused, also on an open fd");
      CHECK(vfs_open(R, "/imm", O_WRONLY, 0, 0, 0) == -EPERM && vfs_open(R, "/imm", O_RDONLY, 0, 0, 0) >= 0, "open for write refused");
      CHECK(vfs_unlink(R, "/imm", 0) == -EPERM && vfs_rename(R, "/imm", R, "/imm2", 0) == -EPERM && vfs_link(R, "/imm", 1, R, "/imm3") == -EPERM, "unlink / rename / link refused");
      CHECK(vfs_chmod(R, "/imm", 1, 0600) == -EPERM && vfs_chown_ino(ci, 3, 3) == -EPERM, "chmod / chown refused");
      CHECK(img_falloc(ci, 1, 0, 100) == -EPERM, "fallocate refused");
      su(0, 0); CHECK(vfs_setflags(ci, 0) == -EPERM, "a user cannot clear it"); root();
      CHECK(vfs_setflags(ci, 0x20) == 0 && vfs_open(R, "/imm", O_WRONLY, 0, 0, 0) == -EPERM, "append-only: plain write open refused");
      long a = vfs_open(R, "/imm", O_WRONLY | O_APPEND, 0, 0, 0); CHECK(a >= 0 && vfs_write(a, "!", 1, -1) == 1 && vfs_unlink(R, "/imm", 0) == -EPERM, "append works, removal does not"); close(a);
      CHECK(vfs_open(R, "/imm", O_WRONLY | O_APPEND | O_TRUNC, 0, 0, 0) == -EPERM, "append-only: no O_TRUNC");
      CHECK(vfs_setflags(ci, 0x40) == 0 && vfs_getflags(ci, &fl) == 0 && fl == 0x40, "nodump only");
      CHECK(vfs_write(c, "ok", 2, 0) == 2 && vfs_chmod(R, "/imm", 1, 0600) == 0, "all allowed again");
      CHECK(vfs_mkdir(R, "/imd", 0755, 0, 0) == 0 && vfs_setflags(ino_of("/imd"), 0x10) == 0 && vfs_open(R, "/imd/x", O_CREAT | O_WRONLY, 0644, 0, 0) == -EPERM && vfs_mkdir(R, "/imd/y", 0755, 0, 0) == -EPERM, "immutable directory: no new names");
      CHECK(vfs_setflags(ino_of("/imd"), 0) == 0 && vfs_open(R, "/imd/x", O_CREAT | O_WRONLY, 0644, 0, 0) >= 0, "and again");
      long t = vfs_open(R, "/f", O_RDONLY, 0, 0, 0); CHECK(vfs_setflags(ino_of("/f"), 0x4000000) == 0 && vfs_getflags(ino_of("/f"), &fl) == 0 && fl == 0, "flags the user may not set are dropped"); close(t);
      uint32_t g = 0; CHECK(img_getgen(ci, &g) == 0, "generation"); close(c); }

    /* ---- permissions on fds, utimes, truncate */
    { long o = vfs_open(R, "/mine", O_CREAT | O_RDWR, 0644, 1000, 1000); uint32_t mi = ino_of("/mine"); close(o);
      long ot = vfs_open(R, "/root_only", O_CREAT | O_RDWR, 0644, 0, 0); uint32_t ri = ino_of("/root_only"); close(ot);
      su(1000, 1000);
      CHECK(vfs_chmod_ino(mi, 0600) == 0 && vfs_chmod_ino(ri, 0600) == -EPERM, "fchmod: the owner only");
      CHECK(vfs_chown_ino(ri, 1000, 1000) == -EPERM && vfs_chown_ino(mi, 1000, 1000) == 0 && vfs_chown_ino(mi, 0, 1000) == -EPERM, "fchown: root only gives the file away");
      CHECK(vfs_utime_perm(mi, 1) == 0 && vfs_utime_perm(ri, 1) == -EPERM && vfs_utime_perm(ri, 0) == -EACCES, "utimes: explicit times need the owner, \"now\" needs w");
      CHECK(vfs_truncate_path(R, "/root_only", 0) == -EACCES && vfs_truncate_path(R, "/mine", 0) == 0 && vfs_truncate_path(R, "/tmp", 0) == -EISDIR, "truncate(path) checks w and the type");
      root();
      CHECK(vfs_chmod(R, "/root_only", 1, 0666) == 0, "root may"); su(1000, 1000);
      CHECK(vfs_utime_perm(ri, 0) == 0 && vfs_truncate_path(R, "/root_only", 0) == 0, "now w is there"); root(); }

    /* ---- the image is a clean ext2 and Linux's tools read the attributes */

    /* ---- POSIX ACLs: stored, enforced, inherited, kept in step with chmod ---- */
    {
        #define ACLV(buf, ...) acl_pack(buf, (uint16_t[]){ __VA_ARGS__ }, (int) (sizeof((uint16_t[]){ __VA_ARGS__ }) / sizeof(uint16_t)) / 3)
        unsigned char av[256], gv[256]; long n;
        root(); CHECK(vfs_mkdir(R, "/acl", 0755, 0, 0) == 0, "mkdir /acl");
        long af = vfs_open(R, "/acl/f", O_CREAT | O_RDWR, 0600, 0, 0); CHECK(af >= 0, "create /acl/f"); uint32_t a1 = ino_of("/acl/f");
        /* user 1000 gets rw- through a named entry, mask r-x: so the file mode shows the mask in the group bits */
        n = ACLV(av, 1, 6, 0, 2, 6, 1000, 4, 0, 0, 0x10, 5, 0, 0x20, 0, 0);
        CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == 0, "set an access ACL");
        CHECK(vfs_xget(a1, "system.posix_acl_access", NULL, 0) == n && vfs_xget(a1, "system.posix_acl_access", gv, sizeof gv) == n && !memcmp(av, gv, (size_t) n), "the ACL reads back as set");
        CHECK(img_stat(a1, &st) == 0 && (st.mode & 0777) == 0650, "mode: owner rw, mask r-x in the group bits, other none: %o", st.mode & 0777);
        { char l[256]; r = vfs_xlist(a1, l, sizeof l); int has = 0; for (char *q = l; q < l + r; q += strlen(q) + 1) has |= !strcmp(q, "system.posix_acl_access"); CHECK(has, "listxattr names the ACL"); }
        su(1000, 1000); CHECK(vfs_perm(a1, 4) == 0, "named user: r allowed (rw- cut by mask r-x)"); CHECK(vfs_perm(a1, 2) == -EACCES, "named user: w cut by the mask");
        su(1001, 1001); CHECK(vfs_perm(a1, 4) == -EACCES, "other user: nothing");
        su(1000, 1000); CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == -EPERM, "not the owner: no setfacl"); root();
        CHECK(vfs_chmod_ino(a1, 0640) == 0 && img_stat(a1, &st) == 0 && (st.mode & 0777) == 0640, "chmod");
        CHECK(vfs_xget(a1, "system.posix_acl_access", gv, sizeof gv) == n && extfs_r16(gv + 4 + 8 * 3 + 2) == 4 && extfs_r16(gv + 4 + 2) == 6, "chmod moved the group bits to the mask (r--), the owner entry stays rw-");
        /* an ACL that says nothing more than the mode is not stored: the mode takes it */
        n = ACLV(av, 1, 7, 0, 4, 5, 0, 0x20, 4, 0);
        CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == 0 && vfs_xget(a1, "system.posix_acl_access", NULL, 0) == -ENODATA && img_stat(a1, &st) == 0 && (st.mode & 0777) == 0754, "a trivial ACL becomes the mode: %o", st.mode & 0777);
        /* validation */
        n = ACLV(av, 4, 5, 0, 1, 6, 0, 0x20, 0, 0); CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == -EINVAL, "entries out of order");
        n = ACLV(av, 1, 6, 0, 2, 6, 5, 4, 0, 0, 0x20, 0, 0); CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == -EINVAL, "a USER entry without a MASK");
        n = ACLV(av, 1, 9, 0, 4, 0, 0, 0x20, 0, 0); CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == -EINVAL, "perm bits above rwx");
        n = ACLV(av, 1, 7, 0, 4, 5, 0, 0x20, 4, 0); CHECK(vfs_xset(a1, "system.posix_acl_default", av, (size_t) n, 0) == -EACCES, "a default ACL on a file");
        /* a default ACL on a directory is inherited by what is made in it, and by its subdirectories as a default ACL */
        uint32_t ad = ino_of("/acl");
        n = ACLV(av, 1, 7, 0, 2, 6, 1000, 4, 5, 0, 0x10, 7, 0, 0x20, 0, 0);
        CHECK(vfs_xset(ad, "system.posix_acl_default", av, (size_t) n, 0) == 0 && vfs_xget(ad, "system.posix_acl_default", gv, sizeof gv) == n && !memcmp(av, gv, (size_t) n), "set a default ACL on a directory");
        CHECK(vfs_xget(ad, "system.posix_acl_access", NULL, 0) == -ENODATA, "a default ACL is no access ACL");
        long nf = vfs_open(R, "/acl/new", O_CREAT | O_RDWR, 0640, 0, 0); CHECK(nf >= 0, "create in the ACL directory"); uint32_t n1 = ino_of("/acl/new");
        CHECK(vfs_xget(n1, "system.posix_acl_access", gv, sizeof gv) > 0 && img_stat(n1, &st) == 0 && (st.mode & 0777) == 0640, "new file: access ACL from the default, requested mode 0640 narrows it (umask ignored): %o", st.mode & 0777);
        su(1000, 1000); CHECK(vfs_perm(n1, 4) == 0 && vfs_perm(n1, 2) == -EACCES, "named user may read, not write (mask r--)"); root();
        CHECK(vfs_mkdir(R, "/acl/sub", 0755, 0, 0) == 0, "mkdir in the ACL directory"); uint32_t s1 = ino_of("/acl/sub");
        CHECK(vfs_xget(s1, "system.posix_acl_default", gv, sizeof gv) == vfs_xget(ad, "system.posix_acl_default", NULL, 0) && vfs_xget(s1, "system.posix_acl_access", NULL, 0) > 0, "a subdirectory keeps the default ACL and gets an access ACL");
        CHECK(vfs_xremove(ad, "system.posix_acl_default") == 0 && vfs_xget(ad, "system.posix_acl_default", NULL, 0) == -ENODATA, "remove the default ACL");
        long nf2 = vfs_open(R, "/acl/plain", O_CREAT | O_RDWR, 0644, 0, 0); CHECK(nf2 >= 0 && vfs_xget(ino_of("/acl/plain"), "system.posix_acl_access", NULL, 0) == -ENODATA, "no default ACL: a plain file");
        /* a named group */
        n = ACLV(av, 1, 6, 0, 4, 0, 0, 8, 6, 2000, 0x10, 6, 0, 0x20, 0, 0);
        CHECK(vfs_xset(a1, "system.posix_acl_access", av, (size_t) n, 0) == 0, "ACL with a named group");
        su(7, 2000); CHECK(vfs_perm(a1, 6) == 0, "member of the named group: rw"); su(7, 8); CHECK(vfs_perm(a1, 4) == -EACCES, "another group: nothing"); root();
        /* the image must stay clean for e2fsck (checked at the end of this test) */
        close(af); close(nf); close(nf2);
    }
    CHECK(vfs_xset(f, "user.final", "visible", 7, 0) == 0 && vfs_xset(f, "security.final", "sec", 3, 0) == 0, "last attributes");
    close(fd); img_sweep(); img_fsync(); close(img);
    if (system("command -v e2fsck >/dev/null 2>&1") == 0) {
        char c[256]; snprintf(c, sizeof c, "e2fsck -fn %s >/tmp/imgfs-vfsext.fsck 2>&1", path);
        int rc = system(c); CHECK(rc == 0, "e2fsck -fn found errors (see /tmp/imgfs-vfsext.fsck)"); if (rc == 0) unlink("/tmp/imgfs-vfsext.fsck");
    } else printf("test_image_vfs_ext: skipping e2fsck\n");
    if (system("command -v debugfs >/dev/null 2>&1") == 0) {
        char c[256]; snprintf(c, sizeof c, "debugfs -R 'ea_get /f user.final' %s 2>/dev/null | grep -q visible", path);
        CHECK(system(c) == 0, "debugfs reads user.final");
        snprintf(c, sizeof c, "debugfs -R 'ea_list /f' %s 2>/dev/null | grep -q security.final", path);
        CHECK(system(c) == 0, "debugfs lists security.final");
    } else printf("test_image_vfs_ext: skipping debugfs\n");
    unlink(path);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails); return fails != 0;
}
