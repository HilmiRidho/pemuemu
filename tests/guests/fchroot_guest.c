/* fchroot(fd, flags) of Linux 7.3.6 (fs/open.c), emulated like chroot(2) (src/proot/mount.inc.h core_fchroot): flags must be 0 (EINVAL), a bad fd is EBADF, a file
 * ENOTDIR, a directory fd (also an O_PATH one) becomes the root when the caller has CAP_SYS_CHROOT (a fake root), EPERM otherwise.  Used by tests/integration/fchroot.sh. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
static long fchroot(long fd, unsigned long flags) { return syscall(472, fd, flags); }
#define SHOW(name, expr) do { errno = 0; long r_ = (long) (expr); printf("%s: %ld %d\n", name, r_, r_ < 0 ? errno : 0); } while (0)
int main(int argc, char **argv) {
    struct stat st;
    int dir = open("/sub", O_RDONLY | O_DIRECTORY), file = open("/f", O_RDONLY), path = open("/sub/inner", O_PATH | O_DIRECTORY);
    SHOW("bad fd", fchroot(-1, 0));
    SHOW("closed fd", fchroot(1000, 0));
    SHOW("flags", fchroot(dir, 1));
    SHOW("a file", fchroot(file, 0));
    SHOW("fchroot", fchroot(argc > 1 ? path : dir, 0));
    SHOW("marker", stat(argc > 1 ? "/m2" : "/marker", &st));
    SHOW("the old root is gone", stat(argc > 1 ? "/sub" : "/sub", &st));
    char cwd[64]; SHOW("cwd", getcwd(cwd, sizeof cwd) ? 0 : -1); printf("cwd=%s\n", cwd);
    return 0;
}
