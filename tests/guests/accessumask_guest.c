/* tests/guests/accessumask_guest.c - two regressions of the image rootfs (tests/integration/accessumask.sh).  SPDX-License-Identifier: Apache-2.0
 *  1. access() / faccessat() must give the answer open() and mkdir() give.  A fake non-root user was told "yes" for W_OK / R_OK / X_OK on what it may not
 *     touch, so apt believed /var/cache/apt was writable and stopped with "mkstemp (13: Permission denied)" on srcpkgcache.bin.
 *  2. bind() of an AF_UNIX socket in a directory of the image under a umask that clears the owner bits (ssh-agent: umask(0177)):
 *     "unix_listener: cannot bind to path /tmp/ssh-XXXXXX/agent.N: Permission denied".
 * usage: accessumask_guest user   (a fake non-root user: pemu login -i 1000:1000)
 *        accessumask_guest root   (fake root: every access() below succeeds)
 *        accessumask_guest bind   (only part 2; the directory may exist already) */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int bad;
static void chk(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad = 1; }

static void part_bind(void) {
    mkdir("/tmp/ssh-AAAA", 0700);                                        /* ssh-agent: mkdtemp() ... */
    mode_t old = umask(0177);                                            /* ... umask(0177) ... */
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, "/tmp/ssh-AAAA/agent.1");
    errno = 0; int r = bind(s, (struct sockaddr *) &a, sizeof a);        /* ... bind() */
    int e = errno;
    chk("bind AF_UNIX in a fresh 0700 directory under umask 0177", r == 0);
    if (r) printf("     bind: %s\n", strerror(e));
    else { chk("listen on it", listen(s, 1) == 0); unlink("/tmp/ssh-AAAA/agent.1"); }
    close(s);
    umask(old);
}

int main(int argc, char **argv) {
    int root = argc > 1 && !strcmp(argv[1], "root");
    int only_bind = argc > 1 && !strcmp(argv[1], "bind");
    part_bind();
    if (!only_bind) {
        int r;
#define ACC(what, call, deny) do { errno = 0; r = (call); chk(what, (deny) && !root ? (r < 0 && errno == EACCES) : r == 0); } while (0)
        ACC("access(W_OK) on a 0755 root directory",       access("/wd", W_OK), 1);
        ACC("access(R_OK) on a 0600 root file",            access("/etc/secret", R_OK), 1);
        ACC("access(W_OK) on a 0644 root file",            access("/etc/pub", W_OK), 1);
        ACC("access(X_OK) on a 0700 root directory",       access("/priv", X_OK), 1);
        ACC("faccessat(W_OK) on a 0755 root directory",    faccessat(AT_FDCWD, "/wd", W_OK, 0), 1);
        ACC("access(R_OK) on a 0644 root file",            access("/etc/pub", R_OK), 0);
        ACC("access(R_OK|X_OK) on a 0755 root directory",  access("/wd", R_OK | X_OK), 0);
        ACC("access(W_OK) on a 1777 directory",            access("/tmp", W_OK), 0);
        ACC("access(F_OK) on a 0600 root file",            access("/etc/secret", F_OK), 0);
        errno = 0; int fd = open("/wd/x", O_WRONLY | O_CREAT | O_EXCL, 0600);        /* what access(W_OK) promised */
        chk("open(O_CREAT) agrees with access(W_OK)", root ? fd >= 0 : (fd < 0 && errno == EACCES));
        if (fd >= 0) { close(fd); unlink("/wd/x"); }
    }
    printf("accessumask_guest: %s\n", bad ? "FAILED" : "all ok");
    return bad;
}
