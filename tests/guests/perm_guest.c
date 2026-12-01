/* tests/guests/perm_guest.c - file permissions of the image rootfs as a fake non-root user (tests/integration/perm.sh).  SPDX-License-Identifier: Apache-2.0
 * usage: perm_guest user   (already a non-root fake user: pemu login -i 1000:1000)
 *        perm_guest drop   (starts as fake root, setuid(1000) / setgid(1000) first)
 *        perm_guest root   (fake root: every call below must succeed) */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int bad;
static void want(const char *what, long r, int err) {          /* err 0: success expected, else that errno */
    int ok = err == 0 ? r >= 0 : (r < 0 && errno == err);
    printf("%s %s%s\n", ok ? "ok  " : "FAIL", what, ok ? "" : (r >= 0 ? " (succeeded)" : strerror(errno)));
    if (!ok) bad = 1;
}
int main(int argc, char **argv) {
    int root = argc > 1 && !strcmp(argv[1], "root");
    if (argc > 1 && !strcmp(argv[1], "drop")) { if (setgid(1000) || setuid(1000)) { perror("setuid"); return 2; } }
#define X(what, call, e) do { errno = 0; long r_ = (long) (call); want(what, r_, root ? 0 : (e)); } while (0)
    int fd;
    fd = open("/etc/pub", O_RDONLY);            want("read a 0644 root file", fd, 0); if (fd >= 0) close(fd);
    errno = 0; fd = open("/etc/secret", O_RDONLY);  want("read a 0600 root file", fd, root ? 0 : EACCES); if (fd >= 0) close(fd);
    errno = 0; fd = open("/etc/pub", O_WRONLY);     want("write a 0644 root file", fd, root ? 0 : EACCES); if (fd >= 0) close(fd);
    errno = 0; fd = open("/etc/pub", O_RDONLY | O_TRUNC); want("O_TRUNC a 0644 root file", fd, root ? 0 : EACCES); if (fd >= 0) close(fd);
    errno = 0; fd = open("/priv/f", O_RDONLY);      want("walk through a 0700 root directory", fd, root ? 0 : EACCES); if (fd >= 0) close(fd);
    errno = 0; X("chdir into a 0700 root directory", chdir("/priv"), EACCES);
    errno = 0; fd = open("/wd/new", O_WRONLY | O_CREAT, 0644); want("create in a 0755 root directory", fd, root ? 0 : EACCES); if (fd >= 0) { close(fd); unlink("/wd/new"); }
    errno = 0; X("mkdir in a 0755 root directory", mkdir("/wd/d", 0755), EACCES); if (root) rmdir("/wd/d");
    errno = 0; X("unlink in a 0755 root directory", unlink("/wd/victim"), EACCES);
    errno = 0; X("rename out of a 0755 root directory", rename("/wd/mv", "/wd/mv2"), EACCES); if (root) rename("/wd/mv2", "/wd/mv");
    errno = 0; X("symlink in a 0755 root directory", symlink("x", "/wd/ln"), EACCES); if (root) unlink("/wd/ln");
    errno = 0; X("chmod a root file", chmod("/etc/pub", 0666), EPERM); if (root) chmod("/etc/pub", 0644);
    errno = 0; X("chown a root file", chown("/etc/pub", 1000, 1000), EPERM); if (root && chown("/etc/pub", 0, 0)) bad = 1;
    errno = 0; fd = open("/tmp/mine", O_WRONLY | O_CREAT, 0600); want("create in a 1777 directory", fd, 0); if (fd >= 0) close(fd);
    errno = 0; X("chmod an own file", chmod("/tmp/mine", 0644), 0);
    errno = 0; X("chown own file to own ids", chown("/tmp/mine", root ? 0 : 1000, root ? 0 : 1000), 0);
    errno = 0; X("unlink an own file in a sticky directory", unlink("/tmp/mine"), 0);
    errno = 0; X("unlink a root file in a sticky directory", unlink("/tmp/rootfile"), EPERM);
    errno = 0; fd = open("/etc/world", O_WRONLY); want("write a 0666 root file", fd, 0); if (fd >= 0) close(fd);
    printf("perm_guest: %s\n", bad ? "FAILED" : "all ok");
    return bad;
}
