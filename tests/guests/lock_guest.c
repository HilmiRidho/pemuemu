/* Guest of tests/integration/locks.sh: flock, POSIX record locks and OFD locks on files of an image rootfs.  Static, glibc.  SPDX-License-Identifier: Apache-2.0
 * Everything it expects is what Linux does: locks.sh runs it natively first.
 * usage: lock_guest DIR          the checks, in DIR
 *        lock_guest hold DIR     take a flock and a record lock in DIR, print "held", wait for end of stdin   (for the two-session check)
 *        lock_guest probe DIR    print "busy" or "free" for each of them
 * (internal: "x-..." modes are what the checks execve) */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>

static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("FAIL line %d: %s (errno %d: %s)\n", __LINE__, #c, errno, strerror(errno)); fflush(stdout); } } while (0)

static char F[512], self[512];
static int op(int flags) { int fd = open(F, flags, 0600); if (fd < 0) { perror(F); exit(2); } return fd; }
static int rec(int fd, int cmd, int type, int whence, long start, long len) {
    struct flock l = { .l_type = type, .l_whence = whence, .l_start = start, .l_len = len };
    return fcntl(fd, cmd, &l);
}
/* would another process, with its own open(), be refused?  how: 'f' flock exclusive, 'p' write record lock on the whole file */
static int busy(char how) {
    pid_t p = fork();
    if (!p) {
        int fd = op(O_RDWR);
        int r = how == 'f' ? flock(fd, LOCK_EX | LOCK_NB) : rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 0, 0);
        _exit(r == 0 ? 0 : (errno == EAGAIN || errno == EACCES) ? 1 : 2);
    }
    int st; waitpid(p, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) > 1) { bad++; printf("FAIL the probe itself\n"); return -1; }
    return WEXITSTATUS(st);
}
static int wait_ok(pid_t p) { int st; return waitpid(p, &st, 0) == p && WIFEXITED(st) && WEXITSTATUS(st) == 0; }
static void on_alrm(int s) { (void) s; }

/* a process that locked something and then execve'd itself: it says it is there, and stays until told to go */
static pid_t start_x(const char *mode, int how, int cloexec, int *go, int *ready) {
    int a[2], b[2]; if (pipe(a) || pipe(b)) exit(2);
    pid_t p = fork();
    if (!p) {
        close(a[1]); close(b[0]);
        int fd = op(O_RDWR | (cloexec ? O_CLOEXEC : 0));
        if (how == 'f' ? flock(fd, LOCK_EX) : rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 0, 0)) _exit(3);
        char s1[16], s2[16], s3[16]; sprintf(s1, "%d", a[0]); sprintf(s2, "%d", b[1]); sprintf(s3, "%d", fd);
        execl(self, self, mode, s1, s2, s3, F, (char *) NULL);
        _exit(4);
    }
    close(a[0]); close(b[1]); *go = a[1]; *ready = b[0];
    return p;
}

static void checks(const char *dir) {
    char c; int fd, fd2, d, st, go, ready; pid_t p;
    snprintf(F, sizeof F, "%s/lockfile", dir);
    close(op(O_RDWR | O_CREAT));

    /* ---- flock */
    fd = op(O_RDWR); fd2 = op(O_RDONLY);
    CHECK(flock(fd, LOCK_EX) == 0);
    CHECK(flock(fd2, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);
    CHECK(flock(fd2, LOCK_SH | LOCK_NB) == -1 && errno == EWOULDBLOCK);
    CHECK(busy('f') == 1);
    CHECK(busy('p') == 0);                                      /* flock and record locks do not meet */
    CHECK(flock(fd, LOCK_SH) == 0 && flock(fd2, LOCK_SH | LOCK_NB) == 0);
    CHECK(flock(fd, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);
    CHECK(flock(fd2, LOCK_UN) == 0 && flock(fd, LOCK_EX | LOCK_NB) == 0);
    CHECK(flock(fd, 0x40) == -1 && errno == EINVAL);
    /* dup shares the lock; it goes with the last descriptor */
    d = dup(fd); CHECK(d >= 0);
    close(fd); CHECK(busy('f') == 1);
    close(d);  CHECK(busy('f') == 0);
    close(fd2);
    /* dup2 over the last descriptor */
    fd = op(O_RDWR); CHECK(flock(fd, LOCK_EX) == 0);
    d = open("/dev/null", O_RDONLY); CHECK(dup2(d, fd) == fd && busy('f') == 0);
    close(d); close(fd);
    fd = op(O_RDWR); CHECK(flock(fd, LOCK_EX) == 0);
    CHECK(dup2(-1, fd) == -1 && errno == EBADF && busy('f') == 1);              /* a failing dup2 releases nothing */
    CHECK(dup2(fd, fd) == fd && busy('f') == 1);
    /* close_range */
    CHECK(syscall(SYS_close_range, 3u, ~0u, 0) == 0 && busy('f') == 0);
    /* fork: the child shares the lock; closing or ending there does not release */
    fd = op(O_RDWR); CHECK(flock(fd, LOCK_EX) == 0);
    p = fork(); if (!p) { close(fd); _exit(0); } CHECK(wait_ok(p) && busy('f') == 1);
    p = fork(); if (!p) _exit(0); CHECK(wait_ok(p) && busy('f') == 1);
    p = fork(); if (!p) _exit(flock(fd, LOCK_UN) != 0); CHECK(wait_ok(p) && busy('f') == 0);       /* ... but unlocking does: one lock, shared */
    close(fd);
    /* the child takes the lock on an inherited descriptor and ends: the parent still holds it (`exec 9>f; flock -n 9`) */
    fd = op(O_RDWR);
    p = fork(); if (!p) _exit(flock(fd, LOCK_EX) != 0); CHECK(wait_ok(p) && busy('f') == 1);
    CHECK(flock(fd, LOCK_UN) == 0 && busy('f') == 0);
    /* the same with an execve in between */
    p = fork();
    if (!p) { char s[16]; sprintf(s, "%d", fd); execl(self, self, "x-flockfd", s, (char *) NULL); _exit(4); }
    CHECK(wait_ok(p) && busy('f') == 1);
    close(fd); CHECK(busy('f') == 0);
    /* a killed process leaves nothing behind */
    int pp[2]; CHECK(pipe(pp) == 0);
    p = fork();
    if (!p) { fd = op(O_RDWR); if (flock(fd, LOCK_EX) || rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 0, 0)) _exit(1); if (write(pp[1], "k", 1) != 1) _exit(1); pause(); _exit(0); }
    CHECK(read(pp[0], &c, 1) == 1 && busy('f') == 1 && busy('p') == 1);
    kill(p, SIGKILL); waitpid(p, &st, 0); CHECK(busy('f') == 0 && busy('p') == 0);
    /* a blocking flock waits for the holder, and a signal interrupts it */
    fd = op(O_RDWR); fd2 = op(O_RDWR); CHECK(flock(fd, LOCK_EX) == 0);
    struct sigaction sa = { 0 }; sa.sa_handler = on_alrm; sigaction(SIGALRM, &sa, NULL);
    alarm(1); CHECK(flock(fd2, LOCK_EX) == -1 && errno == EINTR); alarm(0);
    CHECK(rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 0, 0) == 0);
    p = fork();
    if (!p) { close(fd); close(fd2); int f = op(O_RDWR); _exit(flock(f, LOCK_EX) || rec(f, F_SETLKW, F_WRLCK, SEEK_SET, 0, 0)); }
    usleep(300000); CHECK(waitpid(p, &st, WNOHANG) == 0);
    CHECK(flock(fd, LOCK_UN) == 0);
    usleep(300000); CHECK(waitpid(p, &st, WNOHANG) == 0);                       /* still waits for the record lock */
    CHECK(rec(fd, F_SETLK, F_UNLCK, SEEK_SET, 0, 0) == 0 && wait_ok(p));
    close(fd); close(fd2);
    /* execve keeps the lock of a descriptor that stays, and releases that of a close-on-exec one */
    for (int cx = 0; cx < 2; cx++) for (const char *h = "fp"; *h; h++) {
        p = start_x("x-wait", *h, cx, &go, &ready);
        CHECK(read(ready, &c, 1) == 1);
        CHECK(busy(*h) == !cx);
        close(go); close(ready); CHECK(wait_ok(p) && busy(*h) == 0);
    }
    /* ... and after the execve a close still releases */
    for (const char *h = "fp"; *h; h++) {
        p = start_x("x-close", *h, 0, &go, &ready);
        CHECK(read(ready, &c, 1) == 1);                          /* it has closed the descriptor and is still alive */
        CHECK(busy(*h) == 0);
        close(go); close(ready); CHECK(wait_ok(p));
    }

    /* ---- POSIX record locks */
    fd = op(O_RDWR); CHECK(ftruncate(fd, 100) == 0);
    CHECK(rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 10, 20) == 0);
    p = fork();
    if (!p) {                                                    /* another process: not inherited */
        int f = op(O_RDWR);
        CHECK(rec(f, F_SETLK, F_WRLCK, SEEK_SET, 29, 1) == -1 && (errno == EAGAIN || errno == EACCES));
        CHECK(rec(fd, F_SETLK, F_RDLCK, SEEK_SET, 10, 1) == -1 && (errno == EAGAIN || errno == EACCES));
        CHECK(rec(f, F_SETLK, F_WRLCK, SEEK_SET, 30, 5) == 0);
        struct flock l = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 15 };
        CHECK(fcntl(f, F_GETLK, &l) == 0 && l.l_type == F_WRLCK && l.l_start == 10 && l.l_len == 20 && l.l_pid == getppid());
        struct flock n = { .l_type = F_WRLCK, .l_whence = SEEK_END, .l_start = -10, .l_len = 5 };
        CHECK(fcntl(f, F_GETLK, &n) == 0 && n.l_type == F_UNLCK && n.l_whence == SEEK_END && n.l_start == -10);
        _exit(bad != 0);
    }
    CHECK(wait_ok(p));
    CHECK(busy('p') == 1);                                       /* the forks above did not disturb it */
    CHECK(rec(fd, F_SETLK, F_UNLCK, SEEK_SET, 0, 0) == 0 && busy('p') == 0);
    /* l_whence */
    CHECK(lseek(fd, 50, SEEK_SET) == 50 && rec(fd, F_SETLK, F_WRLCK, SEEK_CUR, 0, 10) == 0 && rec(fd, F_SETLK, F_WRLCK, SEEK_END, -10, 10) == 0);
    p = fork();
    if (!p) {
        int f = op(O_RDWR); struct flock l = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 0, .l_len = 55 };
        CHECK(fcntl(f, F_GETLK, &l) == 0 && l.l_start == 50 && l.l_len == 10);
        struct flock m = { .l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 60, .l_len = 40 };
        CHECK(fcntl(f, F_GETLK, &m) == 0 && m.l_start == 90 && m.l_len == 10);
        _exit(bad != 0);
    }
    CHECK(wait_ok(p));
    CHECK(rec(fd, F_SETLK, F_WRLCK, 7, 0, 0) == -1 && errno == EINVAL);
    CHECK(rec(fd, F_SETLK, F_WRLCK, SEEK_SET, -1, 0) == -1 && errno == EINVAL);
    fd2 = op(O_RDONLY); CHECK(rec(fd2, F_SETLK, F_WRLCK, SEEK_SET, 0, 1) == -1 && errno == EBADF);
    d = op(O_WRONLY);   CHECK(rec(d, F_SETLK, F_RDLCK, SEEK_SET, 0, 1) == -1 && errno == EBADF);
    close(d);                                                    /* closing ANY descriptor of the file drops the process's record locks */
    CHECK(busy('p') == 0);
    CHECK(rec(fd, F_SETLK, F_WRLCK, SEEK_SET, 0, 0) == 0 && busy('p') == 1);
    close(fd2); CHECK(busy('p') == 0);
    close(fd);

    /* ---- open file description locks: two opens of one process exclude each other */
    fd = op(O_RDWR); fd2 = op(O_RDWR);
    CHECK(rec(fd, F_OFD_SETLK, F_WRLCK, SEEK_SET, 0, 0) == 0);
    CHECK(rec(fd2, F_OFD_SETLK, F_WRLCK, SEEK_SET, 0, 0) == -1 && errno == EAGAIN);
    struct flock o = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
    CHECK(fcntl(fd2, F_OFD_GETLK, &o) == 0 && o.l_type == F_WRLCK && o.l_pid == -1);
    CHECK(busy('p') == 1);                                       /* they meet POSIX record locks */
    d = dup(fd); close(fd); CHECK(busy('p') == 1);
    close(d); CHECK(busy('p') == 0 && rec(fd2, F_OFD_SETLK, F_WRLCK, SEEK_SET, 0, 0) == 0);
    close(fd2);

    /* ---- an OFD lock that a forked child takes on an inherited descriptor belongs to the open file description: it stays after the child ends */
    fd = op(O_RDWR);
    { pid_t c = fork(); if (!c) _exit(rec(fd, F_OFD_SETLK, F_WRLCK, SEEK_SET, 0, 0) == 0 ? 0 : 1); CHECK(wait_ok(c)); }
    CHECK(busy('p') == 1);                                       /* the parent still has the description */
    fd2 = op(O_RDWR); CHECK(rec(fd2, F_OFD_SETLK, F_WRLCK, SEEK_SET, 0, 0) == -1 && errno == EAGAIN);
    close(fd2); close(fd); CHECK(busy('p') == 0);

    /* ---- a directory can be flocked */
    fd = open(dir, O_RDONLY | O_DIRECTORY); fd2 = open(dir, O_RDONLY | O_DIRECTORY);
    CHECK(flock(fd, LOCK_EX) == 0 && flock(fd2, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK);
    close(fd); close(fd2);

    /* ---- what it is for: writers that would lose updates without the lock */
    for (const char *h = "fp"; *h; h++) {
        fd = op(O_RDWR); int n0 = 0; CHECK(pwrite(fd, &n0, 4, 0) == 4); close(fd);
        pid_t k[4];
        for (int i = 0; i < 4; i++) if (!(k[i] = fork())) {
            int f = op(O_RDWR);
            for (int j = 0; j < 100; j++) {
                if (*h == 'f' ? flock(f, LOCK_EX) : rec(f, F_SETLKW, F_WRLCK, SEEK_SET, 0, 1)) _exit(1);
                int v; if (pread(f, &v, 4, 0) != 4) _exit(1);
                sched_yield(); v++;
                if (pwrite(f, &v, 4, 0) != 4) _exit(1);
                if (*h == 'f' ? flock(f, LOCK_UN) : rec(f, F_SETLK, F_UNLCK, SEEK_SET, 0, 1)) _exit(1);
            }
            _exit(0);
        }
        for (int i = 0; i < 4; i++) CHECK(wait_ok(k[i]));
        int v = 0; fd = op(O_RDONLY); CHECK(pread(fd, &v, 4, 0) == 4 && v == 400); close(fd);
    }
}

int main(int argc, char **argv) {
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1); if (n <= 0) return 2; self[n] = 0;
    if (argc == 3 && !strcmp(argv[1], "x-flockfd")) return flock(atoi(argv[2]), LOCK_EX | LOCK_NB) != 0;
    if (argc == 6 && !strncmp(argv[1], "x-", 2)) {               /* go ready lockfd file */
        char c; if (!strcmp(argv[1], "x-close")) close(atoi(argv[4]));
        if (write(atoi(argv[3]), "r", 1) != 1) return 1;
        return read(atoi(argv[2]), &c, 1) != 0;
    }
    if (argc == 3 && (!strcmp(argv[1], "hold") || !strcmp(argv[1], "probe"))) {
        snprintf(F, sizeof F, "%s/lockfile.f", argv[2]); char G[512]; snprintf(G, sizeof G, "%s/lockfile.p", argv[2]);
        int f = open(F, O_RDWR | O_CREAT, 0600), g = open(G, O_RDWR | O_CREAT, 0600); if (f < 0 || g < 0) return 2;
        int rf = flock(f, LOCK_EX | LOCK_NB), rp = rec(g, F_SETLK, F_WRLCK, SEEK_SET, 0, 0);
        if (argv[1][0] == 'p') { printf("flock %s, record %s\n", rf ? "busy" : "free", rp ? "busy" : "free"); return 0; }
        if (rf || rp) return 1;
        puts("held"); fflush(stdout);
        char c; while (read(0, &c, 1) > 0) { }
        return 0;
    }
    if (argc != 2) return 2;
    checks(argv[1]);
    puts(bad ? "lock_guest: FAILED" : "lock_guest: all ok");
    return bad != 0;
}
