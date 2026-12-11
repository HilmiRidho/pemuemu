/* host-side test of src/proot/image_vfs.inc.h: fd placeholders, shared offsets across dup / fork, path walk, getdents, stat.  SPDX-License-Identifier: Apache-2.0 */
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
#include <sys/wait.h>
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
#include "../../src/proot/extfs.inc.h"
#include "../../src/proot/tar.inc.h"
#include "../../src/proot/image_vfs.inc.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(int argc, char **argv) {
    char tmpimg[64] = "";
    if (argc < 2) { snprintf(tmpimg, sizeof tmpimg, "/tmp/imgfs-vfs-%d.img", (int) getpid()); }   /* run.sh gives no arguments: a private image, gone when the test ends */
    int img = open(argc < 2 ? tmpimg : argv[1], O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (*tmpimg) unlink(tmpimg);
    CHECK(img_mkfs(img, 64 << 20) == 0, "mkfs");
    uint32_t R = IMG_ROOT; long r;
    CHECK(vfs_mkdir(R, "/usr", 0755, 0, 0) == 0 && vfs_mkdir(R, "/usr/lib", 0755, 0, 0) == 0 && vfs_mkdir(R, "/tmp", 01777, 0, 0) == 0, "mkdir");
    CHECK(vfs_mkdir(R, "/usr", 0755, 0, 0) == -EEXIST, "mkdir exists");
    CHECK(vfs_symlink("usr/lib", R, "/lib", 0, 0) == 0 && vfs_symlink("/usr", R, "/abs", 0, 0) == 0 && vfs_symlink("../../../usr", R, "/usr/lib/up", 0, 0) == 0, "symlinks");
    long fd = vfs_open(R, "/lib/a.txt", O_CREAT | O_RDWR, 0644, 5, 6); CHECK(fd >= 0, "create through symlink: %ld", fd);
    CHECK(vfs_write(fd, "hello world", 11, -1) == 11, "write"); CHECK(vfs_lseek(fd, 0, 0) == 0, "lseek 0");
    char b[32] = {0}; CHECK(vfs_read(fd, b, 5, -1) == 5 && !memcmp(b, "hello", 5), "read 5");
    long fd2 = dup(fd); CHECK(vfs_read(fd2, b, 3, -1) == 3 && !memcmp(b, " wo", 3), "dup shares the offset");
    CHECK(vfs_lseek(fd, 0, 1) == 8, "offset seen via the first fd");
    pid_t pid = fork(); if (pid == 0) { char c[8]; long n = vfs_read(fd, c, 3, -1); _exit(n == 3 && !memcmp(c, "rld", 3) ? 0 : 1); }
    int st; waitpid(pid, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "child reads rld");
    CHECK(vfs_lseek(fd, 0, 1) == 11, "child's read moved the shared offset");
    CHECK(vfs_read(fd, b, 5, 6) == 5 && !memcmp(b, "world", 5), "pread"); CHECK(vfs_lseek(fd, 0, 1) == 11, "pread keeps the offset");
    CHECK(vfs_lseek(fd, 0, 2) == 11, "SEEK_END"); close(fd2);
    struct vfs_rec rc; CHECK(vfs_rec(fd, &rc) && rc.ino, "record"); int plain = open("/dev/null", O_RDONLY); CHECK(!vfs_rec(plain, &rc), "a host fd is not ours"); close(plain);
    long ro = vfs_open(R, "/usr/lib/a.txt", O_RDONLY, 0, 0, 0); CHECK(ro >= 0 && vfs_write(ro, "x", 1, -1) == -EBADF, "read-only fd refuses write");
    long ap = vfs_open(R, "/abs/lib/a.txt", O_WRONLY | O_APPEND, 0, 0, 0); CHECK(ap >= 0 && vfs_write(ap, "!", 1, -1) == 1, "append through absolute symlink");
    struct img_st s; CHECK(vfs_fstat(fd, &s) == 0 && s.size == 12 && s.uid == 5 && s.gid == 6 && (s.mode & 07777) == 0644, "fstat size %llu", (unsigned long long) s.size);
    CHECK(vfs_open(R, "/lib/a.txt", O_CREAT | O_EXCL | O_WRONLY, 0644, 0, 0) == -EEXIST, "O_EXCL");
    CHECK(vfs_open(R, "/usr", O_WRONLY, 0, 0, 0) == -EISDIR, "open dir for write");
    CHECK(vfs_open(R, "/lib/a.txt/", O_RDONLY, 0, 0, 0) == -ENOTDIR, "trailing slash on a file");
    CHECK(vfs_open(R, "/lib", O_RDONLY | O_NOFOLLOW, 0, 0, 0) == -ELOOP, "O_NOFOLLOW on a symlink");
    CHECK(vfs_open(R, "/nope", O_RDONLY, 0, 0, 0) == -ENOENT, "ENOENT");
    long t = vfs_open(R, "/lib/a.txt", O_WRONLY | O_TRUNC, 0, 0, 0); CHECK(t >= 0 && vfs_stat(R, "/lib/a.txt", 1, &s) == 0 && s.size == 0, "O_TRUNC");
    CHECK(vfs_stat(R, "/lib", 0, &s) == 0 && S_ISLNK(s.mode), "lstat of a symlink"); CHECK(vfs_stat(R, "/lib", 1, &s) == 0 && S_ISDIR(s.mode), "stat follows");
    CHECK(vfs_stat(R, "/usr/lib/up/lib/../lib/a.txt", 1, &s) == 0, "walk through .. and a relative link above the root");
    char lb[64]; CHECK(vfs_readlink(R, "/abs", lb, sizeof lb) == 4 && !memcmp(lb, "/usr", 4), "readlink");
    CHECK(vfs_chdir(R, "/usr/lib") == 0 && vfs_cwd != R, "chdir"); CHECK(vfs_stat(vfs_cwd, "a.txt", 1, &s) == 0 && vfs_stat(vfs_cwd, "../lib/a.txt", 1, &s) == 0, "relative to cwd");
    CHECK(vfs_getpath(vfs_cwd, lb, sizeof lb) == 9 && !strcmp(lb, "/usr/lib"), "getcwd '%s'", lb);
    /* directory listing through getdents64 */
    for (int i = 0; i < 100; i++) { char nm[64]; snprintf(nm, sizeof nm, "/tmp/file_with_a_name_%03d", i); long q = vfs_open(R, nm, O_CREAT | O_WRONLY, 0600, 0, 0); close(q); }
    long dfd = vfs_open(R, "/tmp", O_RDONLY | O_DIRECTORY, 0, 0, 0); CHECK(dfd >= 0, "open dir");
    int total = 0, sawdot = 0; unsigned char db[512];
    for (;;) { long n = vfs_getdents64(dfd, db, sizeof db); CHECK(n >= 0, "getdents %ld", n); if (n <= 0) break;
        for (long o = 0; o < n;) { uint16_t rl = extfs_r16(db + o + 16); if (!strcmp((char *) db + o + 19, ".")) sawdot = 1; total++; o += rl; } }
    CHECK(total == 102 && sawdot, "getdents total %d", total);
    CHECK(vfs_lseek(dfd, 0, 0) == 0 && vfs_getdents64(dfd, db, sizeof db) > 0, "rewinddir");
    /* names */
    CHECK(vfs_rename(R, "/tmp/file_with_a_name_000", R, "/usr/moved", 0) == 0 && vfs_stat(R, "/usr/moved", 1, &s) == 0, "rename");
    CHECK(vfs_link(R, "/usr/moved", 1, R, "/usr/hard") == 0 && vfs_stat(R, "/usr/hard", 1, &s) == 0 && s.links == 2, "link");
    CHECK(vfs_unlink(R, "/usr/moved", 0) == 0 && vfs_unlink(R, "/usr/hard", 0) == 0, "unlink");
    CHECK(vfs_unlink(R, "/usr", 0) == -EISDIR && vfs_unlink(R, "/usr", 0x200) == -ENOTEMPTY, "unlink a dir / rmdir non-empty");
    CHECK(vfs_chmod(R, "/lib/a.txt", 1, 0600) == 0 && vfs_chown(R, "/lib/a.txt", 1, 7, 0xffffffffu) == 0 && vfs_stat(R, "/lib/a.txt", 1, &s) == 0 && s.uid == 7 && s.gid == 6 && (s.mode & 07777) == 0600, "chmod/chown");
    /* an unlinked file stays readable through its open fd, and is swept later */
    CHECK(vfs_write(fd, "still here", 10, 0) == 10, "write before unlink"); CHECK(vfs_unlink(R, "/usr/lib/a.txt", 0) == 0, "unlink open file");
    CHECK(vfs_read(fd, b, 10, 0) == 10 && !memcmp(b, "still here", 10), "open unlinked file still reads");
    close(fd); close(ro); close(ap); close(t);
    r = img_sweep(); CHECK(r >= 1, "sweep released %ld", r);
    /* a snapshot for mmap / exec */
    long sf = vfs_open(R, "/usr/snap", O_CREAT | O_RDWR, 0644, 0, 0); vfs_write(sf, "abc", 3, -1); vfs_write(sf, "def", 3, 20000);
    long m = vfs_snapshot(sf, 1); CHECK(m >= 0, "snapshot"); char sb[8]; CHECK(m >= 0 && pread(m, sb, 3, 0) == 3 && !memcmp(sb, "abc", 3) && pread(m, sb, 3, 20000) == 3 && !memcmp(sb, "def", 3), "snapshot content");
    img_fsync(); close(img);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails); return fails != 0;
}
