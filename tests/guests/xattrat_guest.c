/* setxattrat / getxattrat / listxattrat / removexattrat (Linux 6.13+, numbers 463-466): path form, AT_EMPTY_PATH form, AT_SYMLINK_NOFOLLOW,
 * dirfd-relative paths and the argument checks.  Static, freestanding-ish (plain syscall()); prints "ok" lines, exit 0 on success, 77 when the file
 * system of the temp directory has no user xattrs.  Run by tests/integration/xattrat.sh under pemu and natively is not needed (old hosts lack the calls). */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
struct xa { uint64_t value; uint32_t size; uint32_t flags; };
#define AT_EMPTY 0x1000
#define NOFOL 0x100
static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
static long sx(int d, const char *p, int af, const char *nm, void *v, uint32_t sz, uint32_t fl, unsigned long us) { struct xa a = { (uintptr_t) v, sz, fl }; return syscall(463, d, p, af, nm, &a, us); }
static long gx(int d, const char *p, int af, const char *nm, void *v, uint32_t sz, uint32_t fl) { struct xa a = { (uintptr_t) v, sz, fl }; return syscall(464, d, p, af, nm, &a, sizeof a); }
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp"; char f[512], l[512], buf[256];
    snprintf(f, sizeof f, "%s/xat_file", dir); snprintf(l, sizeof l, "%s/xat_link", dir);
    unlink(f); unlink(l);
    int fd = open(f, O_CREAT | O_RDWR, 0600); if (fd < 0) { perror("open"); return 1; } close(fd);
    if (symlink("xat_file", l)) { perror("symlink"); return 1; }
    int dfd = open(dir, O_RDONLY | O_DIRECTORY); if (dfd < 0) { perror("open dir"); return 1; }
    if (sx(AT_FDCWD, f, 0, "user.pemu_t", "v1", 2, 0, 16) < 0) { if (errno == ENOTSUP || errno == EOPNOTSUPP) { puts("skip: no user xattrs here"); return 77; } printf("FAIL: setxattrat errno %d\n", errno); return 1; }
    memset(buf, 0, sizeof buf);
    CHECK(gx(AT_FDCWD, f, 0, "user.pemu_t", buf, sizeof buf, 0) == 2 && !memcmp(buf, "v1", 2), "getxattrat absolute path");
    CHECK(gx(dfd, "xat_file", 0, "user.pemu_t", buf, sizeof buf, 0) == 2, "getxattrat dirfd-relative");
    CHECK(gx(dfd, "xat_link", 0, "user.pemu_t", buf, sizeof buf, 0) == 2, "getxattrat follows a symlink");
    CHECK(gx(dfd, "xat_link", NOFOL, "user.pemu_t", buf, sizeof buf, 0) < 0, "getxattrat NOFOLLOW sees the link itself, not the file");
    fd = open(f, O_RDONLY);
    CHECK(gx(fd, "", AT_EMPTY, "user.pemu_t", buf, sizeof buf, 0) == 2, "getxattrat AT_EMPTY_PATH");
    CHECK(sx(fd, "", AT_EMPTY, "user.pemu_t2", "abc", 3, 0, 16) == 0 || errno == EBADF, "setxattrat AT_EMPTY_PATH");
    CHECK(gx(fd, "", 0, "user.pemu_t", buf, sizeof buf, 0) < 0 && errno == ENOENT, "empty path without AT_EMPTY_PATH is ENOENT");
    close(fd);
    long n = syscall(465, dfd, "xat_file", 0, buf, sizeof buf);
    CHECK(n > 0 && memmem(buf, (size_t) n, "user.pemu_t", 12), "listxattrat lists the name");
    CHECK(syscall(465, dfd, "xat_file", 0, buf, 1) < 0 && errno == ERANGE, "listxattrat small buffer is ERANGE");
    CHECK(sx(AT_FDCWD, f, 0, "user.pemu_t", "v1", 2, 0, 16) == 0, "setxattrat again");
    CHECK(sx(AT_FDCWD, f, 0, "user.pemu_t", "v2", 2, 1, 16) < 0, "setxattrat XATTR_CREATE on an existing name fails");
    CHECK(syscall(466, dfd, "xat_file", 0, "user.pemu_t") == 0, "removexattrat");
    CHECK(gx(dfd, "xat_file", 0, "user.pemu_t", buf, sizeof buf, 0) < 0 && errno == ENODATA, "removed name is ENODATA");
    CHECK(syscall(466, dfd, "xat_file", 0, "user.pemu_t") < 0 && errno == ENODATA, "removexattrat twice is ENODATA");
    CHECK(syscall(466, dfd, "xat_file", 0x2000, "user.pemu_t") < 0 && errno == EINVAL, "unknown at_flags bit is EINVAL");
    CHECK(sx(dfd, "xat_file", 0, "user.pemu_t", "v", 1, 0, 8) < 0 && errno == EINVAL, "usize below VER0 is EINVAL");
    CHECK(gx(dfd, "xat_file", 0, "user.pemu_t", buf, sizeof buf, 1) < 0 && errno == EINVAL, "getxattrat with flags is EINVAL");
    CHECK(gx(dfd, "nothing_here", 0, "user.pemu_t", buf, sizeof buf, 0) < 0 && errno == ENOENT, "missing file is ENOENT");
    unlink(f); unlink(l);
    if (!bad) puts("xattrat: ok");
    return bad;
}
