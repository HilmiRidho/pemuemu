/* file_getattr / file_setattr (Linux 6.17+, numbers 468 / 469) against FS_IOC_FSGETXATTR / FS_IOC_FSSETXATTR of the same file: path form, AT_EMPTY_PATH,
 * dirfd-relative path, a larger user struct, argument checks, and a set / get round trip of the NODUMP flag.  Exit 77: the directory's file system has no such ioctl. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <linux/fs.h>
struct fa { uint64_t xflags; uint32_t extsize, nextents, projid, cowextsize; };
static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp"; char f[512];
    snprintf(f, sizeof f, "%s/fa_file", dir); unlink(f);
    int fd = open(f, O_CREAT | O_RDWR, 0600); if (fd < 0) { perror("open"); return 1; }
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    struct fsxattr x; memset(&x, 0, sizeof x);
    if (ioctl(fd, FS_IOC_FSGETXATTR, &x) < 0) { puts("skip: no FS_IOC_FSGETXATTR here"); unlink(f); return 77; }
    struct fa a; memset(&a, 0xAA, sizeof a);
    CHECK(syscall(468, AT_FDCWD, f, &a, sizeof a, 0) == 0, "file_getattr by path");
    CHECK(a.xflags == x.fsx_xflags && a.extsize == x.fsx_extsize && a.projid == x.fsx_projid, "same values as the ioctl");
    memset(&a, 0xAA, sizeof a);
    CHECK(syscall(468, dfd, "fa_file", &a, sizeof a, 0) == 0 && a.xflags == x.fsx_xflags, "file_getattr dirfd-relative");
    memset(&a, 0xAA, sizeof a);
    CHECK(syscall(468, fd, "", &a, sizeof a, 0x1000) == 0 && a.xflags == x.fsx_xflags, "file_getattr AT_EMPTY_PATH");
    CHECK(syscall(468, fd, "", &a, sizeof a, 0) < 0 && errno == ENOENT, "empty path without AT_EMPTY_PATH is ENOENT");
    uint8_t big[64]; memset(big, 0xAA, sizeof big);
    CHECK(syscall(468, AT_FDCWD, f, big, sizeof big, 0) == 0 && big[24] == 0 && big[63] == 0, "a larger struct is zero-filled behind VER0");
    CHECK(syscall(468, AT_FDCWD, f, &a, 16, 0) < 0 && errno == EINVAL, "usize below VER0 is EINVAL");
    CHECK(syscall(468, AT_FDCWD, f, &a, sizeof a, 0x2000) < 0 && errno == EINVAL, "unknown at_flags bit is EINVAL");
    CHECK(syscall(468, AT_FDCWD, "/nonexistent_pemu", &a, sizeof a, 0) < 0 && errno == ENOENT, "missing file is ENOENT");
    a.xflags |= FS_XFLAG_NODUMP; a.extsize = x.fsx_extsize; a.projid = x.fsx_projid; a.cowextsize = x.fsx_cowextsize;
    if (syscall(469, AT_FDCWD, f, &a, sizeof a, 0) == 0) {
        struct fa b; memset(&b, 0, sizeof b);
        CHECK(syscall(468, AT_FDCWD, f, &b, sizeof b, 0) == 0 && (b.xflags & FS_XFLAG_NODUMP), "set then get: NODUMP is there");
        a.xflags &= ~(uint64_t) FS_XFLAG_NODUMP; CHECK(syscall(469, AT_FDCWD, f, &a, sizeof a, 0) == 0, "file_setattr clears it");
    } else printf("note: file_setattr answered errno %d here (file system refuses), not checked further\n", errno);
    a.xflags = 1ULL << 40; CHECK(syscall(469, AT_FDCWD, f, &a, sizeof a, 0) < 0 && errno == EINVAL, "xflags above 32 bits is EINVAL");
    unlink(f);
    if (!bad) puts("fileattr: ok");
    return bad;
}
