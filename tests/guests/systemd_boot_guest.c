/* What systemd needs at boot from an image rootfs (pemu login NAME, fake root, PID namespace), one mode per run: every line must be "ok ", the last "systemd_boot: all ok".
 *   pidfd : the "Pid:" / "NSpid:" lines of /proc/self/fdinfo/<pidfd> carry the number fork() returned (systemd's pidref_verify / pidref_is_my_child)
 *   bind  : mount --bind FILE FILE inside the image (/run/machine-id over /etc/machine-id), the read-only remount, a directory stays EPERM
 *   sock  : bind() of an AF_UNIX socket under /run and leave it behind (the next session must find the path free); "sock2" binds the same path again */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/xattr.h>
static int bad;
#define CHECK(what, cond) do { if (cond) printf("ok %s\n", what); else { printf("FAIL %s (errno %d)\n", what, errno); bad = 1; } } while (0)
static int slurp(const char *p, char *b, size_t n) { int f = open(p, O_RDONLY); if (f < 0) return -1; ssize_t k = read(f, b, n - 1); close(f); if (k < 0) return -1; b[k] = 0; return (int) k; }
static int wr(const char *p, const char *s) { int f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return -1; int r = write(f, s, strlen(s)) == (ssize_t) strlen(s) ? 0 : -1; close(f); return r; }
static int sock_bind(const char *path) {
    int s = socket(AF_UNIX, SOCK_STREAM, 0); struct sockaddr_un a; memset(&a, 0, sizeof a); a.sun_family = AF_UNIX; strcpy(a.sun_path, path);
    if (s < 0) return -1;
    int r = bind(s, (struct sockaddr*) &a, sizeof a) == 0 ? 0 : -errno;
    if (r == 0) listen(s, 1);
    return r;                                  /* the socket stays open until exit, the file stays for ever */
}
int main(int argc, char **argv) {
    const char *m = argc > 1 ? argv[1] : "";
    if (!strcmp(m, "pidfd")) {
        pid_t k = fork(); if (k == 0) { pause(); _exit(0); }
        int pfd = (int) syscall(SYS_pidfd_open, k, 0); CHECK("pidfd_open", pfd >= 0);
        char p[64], b[1024]; snprintf(p, sizeof p, "/proc/self/fdinfo/%d", pfd);
        CHECK("read fdinfo", slurp(p, b, sizeof b) > 0);
        char *l = strstr(b, "\nPid:"); CHECK("fdinfo has Pid:", l != NULL);
        CHECK("Pid: is the number fork() returned", l && strtol(l + 5, NULL, 10) == k);
        l = strstr(b, "\nNSpid:"); CHECK("NSpid: starts with that number", l && strtol(l + 7, NULL, 10) == k);
        int self = (int) syscall(SYS_pidfd_open, getpid(), 0);
        snprintf(p, sizeof p, "/proc/self/fdinfo/%d", self); slurp(p, b, sizeof b); l = strstr(b, "\nPid:");
        CHECK("own pidfd: Pid: is getpid()", l && strtol(l + 5, NULL, 10) == getpid());
        snprintf(p, sizeof p, "/proc/self/fdinfo/%d", 0); CHECK("fdinfo of an ordinary fd still reads", slurp(p, b, sizeof b) > 0 && strstr(b, "flags:"));
        kill(k, SIGKILL); waitpid(k, NULL, 0);
    } else if (!strcmp(m, "bind")) {
        mkdir("/run", 0755); mkdir("/etc", 0755); mkdir("/d1", 0755); mkdir("/d2", 0755);
        CHECK("write /run/mid", wr("/run/mid", "0123456789abcdef\n") == 0);
        CHECK("write /etc/mid", wr("/etc/mid", "") == 0);
        CHECK("mount --bind file over file", mount("/run/mid", "/etc/mid", NULL, MS_BIND, NULL) == 0);
        char b[64]; int n = slurp("/etc/mid", b, sizeof b); CHECK("target shows the source", n == 17 && !strcmp(b, "0123456789abcdef\n"));
        CHECK("remount read-only", mount(NULL, "/etc/mid", NULL, MS_BIND | MS_REMOUNT | MS_RDONLY, NULL) == 0);
        errno = 0; CHECK("directory of the image over another is refused", mount("/d1", "/d2", NULL, MS_BIND, NULL) < 0 && errno == EPERM);
        errno = 0; CHECK("file over a missing target", mount("/run/mid", "/etc/none", NULL, MS_BIND, NULL) < 0 && errno == ENOENT);
    } else if (!strcmp(m, "xattr")) {
        mkdir("/run", 0755); mkdir("/run/x", 0755);
        CHECK("setxattr by path", setxattr("/run/x", "user.t", "v", 1, 0) == 0);
        int f = open("/run/x", O_PATH | O_DIRECTORY); char p[64], b[8]; snprintf(p, sizeof p, "/proc/self/fd/%d", f);
        CHECK("getxattr through /proc/self/fd reaches the image", getxattr(p, "user.t", b, sizeof b) == 1 && b[0] == 'v');
        CHECK("removexattr through /proc/self/fd", removexattr(p, "user.t") == 0);
        CHECK("it is gone", getxattr("/run/x", "user.t", b, sizeof b) < 0 && errno == ENODATA);
        CHECK("removing an absent ACL succeeds (systemd RuntimeDirectory=)", removexattr(p, "system.posix_acl_default") == 0);
    } else if (!strcmp(m, "sock") || !strcmp(m, "sock2")) {
        mkdir("/run", 0755); mkdir("/run/systemd", 0755);
        int r = sock_bind("/run/systemd/private"); errno = -r; CHECK("bind /run/systemd/private", r == 0);
    } else { printf("usage: systemd_boot_guest pidfd|bind|xattr|sock|sock2\n"); return 2; }
    if (bad) return 1;
    puts("systemd_boot: all ok"); return 0;
}
