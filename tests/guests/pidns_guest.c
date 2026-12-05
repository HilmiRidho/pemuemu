/* PID namespaces as a program sees them. Runs the same on a real kernel (as root) and under pemu; tests/integration/pidns.sh. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/reboot.h>

#define CHECK(name, c) do { if (c) printf("ok %s\n", name); else printf("FAIL %s (line %d, errno %s)\n", name, __LINE__, strerror(errno)); } while (0)
static volatile sig_atomic_t got_pid, got;
static void on_sig(int s, siginfo_t *si, void *u) { (void) s; (void) u; got_pid = si->si_pid; got++; }
static void handle(int s) { struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = on_sig; a.sa_flags = SA_SIGINFO | SA_RESTART; sigaction(s, &a, NULL); }
static int code(pid_t p) { int st; if (waitpid(p, &st, 0) != p) return -1; return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st); }
static void nap(void) { usleep(50000); }
static void *thread(void *a) { *(long*) a = syscall(SYS_gettid); return NULL; }

static void init_main(pid_t outer_parent) {
    CHECK("init is pid 1", getpid() == 1 && syscall(SYS_gettid) == 1);
    CHECK("init has no visible parent", getppid() == 0);
    CHECK("group and session outside are 0", getpgrp() == 0 && getsid(0) == 0);
    CHECK("outer pid is not reachable", kill(outer_parent, 0) == -1 && errno == ESRCH);
    long tid = 0; pthread_t th; pthread_create(&th, NULL, thread, &tid); pthread_join(th, NULL);
    CHECK("thread id is numbered in the namespace", tid > 1 && tid < 300);

    int up[2]; if (pipe(up)) exit(1);
    pid_t c = fork();
    if (c == 0) { pid_t v[2] = { getpid(), getppid() }; if (write(up[1], v, sizeof v) != sizeof v) _exit(1); pause(); _exit(0); }
    pid_t v[2] = {0, 0}; if (read(up[0], v, sizeof v) != sizeof v) exit(1);
    CHECK("fork result is the child's own getpid", c > 1 && c < 300 && v[0] == c && v[1] == 1);
    CHECK("kill by namespace pid", kill(c, SIGTERM) == 0);
    int st; pid_t w = wait(&st);
    CHECK("wait returns the namespace pid", w == c && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM);

    c = fork(); if (c == 0) _exit(7);
    siginfo_t si; memset(&si, 0, sizeof si);
    CHECK("waitid", waitid(P_PID, c, &si, WEXITED) == 0 && si.si_pid == c && si.si_status == 7);

    handle(SIGUSR1);
    got = 0; c = fork(); if (c == 0) { kill(1, SIGUSR1); _exit(0); }
    while (!got) nap();
    CHECK("si_pid of a signal from a child", got_pid == c); code(c);

    got = 0; handle(SIGCHLD); c = fork(); if (c == 0) _exit(0); code(c);
    CHECK("si_pid of SIGCHLD", got_pid == c); signal(SIGCHLD, SIG_DFL);

    c = fork(); if (c == 0) { kill(1, SIGKILL); kill(1, SIGTERM); _exit(3); }
    CHECK("init ignores unhandled signals from inside", code(c) == 3);

    c = fork();                                            /* an orphan goes to init */
    if (c == 0) { pid_t g = fork(); if (g == 0) { nap(); nap(); _exit(getppid() == 1 ? 21 : 22); } _exit(0); }
    code(c); w = wait(&st);
    CHECK("orphan is re-parented to init", w > 1 && WIFEXITED(st) && WEXITSTATUS(st) == 21);

    c = fork(); if (c == 0) { setpgid(0, 0); pause(); _exit(0); }
    setpgid(c, c);
    CHECK("process group by namespace pid", getpgid(c) == c);
    CHECK("kill of a process group", kill(-c, SIGTERM) == 0 && code(c) == 1000 + SIGTERM);
    c = fork(); if (c == 0) { pid_t s = setsid(); _exit(s == getpid() && getsid(0) == s && getpgrp() == s ? 0 : 1); }
    CHECK("setsid", code(c) == 0);

    c = fork(); if (c == 0) { pause(); _exit(0); }
    pid_t c2 = fork(); if (c2 == 0) { pause(); _exit(0); }
    CHECK("kill(-1) spares init and reaches the rest", kill(-1, SIGKILL) == 0 && code(c) == 1000 + SIGKILL && code(c2) == 1000 + SIGKILL);

    int sv[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) exit(1);
    struct { pid_t pid; uid_t uid; gid_t gid; } cr = { 0, 0, 0 }; socklen_t cl = sizeof cr;
    getsockopt(sv[0], SOL_SOCKET, SO_PEERCRED, &cr, &cl);
    CHECK("SO_PEERCRED", cr.pid == 1);

    char l[64]; ssize_t n = readlink("/proc/self", l, sizeof l - 1); l[n > 0 ? n : 0] = 0;
    c = fork();
    if (c == 0) { pause(); _exit(0); }
    char path[64], buf[4096];
#ifdef UNDER_PEMU
    CHECK("/proc/self", !strcmp(l, "1"));                  /* a real kernel needs a new /proc mount for this */
    snprintf(path, sizeof path, "/proc/%d/stat", c);
    FILE *f = fopen(path, "r"); int a = 0, pp = -1; char nm[64], s;
    CHECK("/proc/<pid>/stat", f && fscanf(f, "%d %63s %c %d", &a, nm, &s, &pp) == 4 && a == c && pp == 1); if (f) fclose(f);
    snprintf(path, sizeof path, "/proc/%d/status", c);
    int fd = open(path, O_RDONLY); n = read(fd, buf, sizeof buf - 1); buf[n > 0 ? n : 0] = 0; close(fd);
    char want[64]; snprintf(want, sizeof want, "\nPid:\t%d\n", c);
    CHECK("/proc/<pid>/status", strstr(buf, want) && strstr(buf, "\nPPid:\t1\n"));
    DIR *d = opendir("/proc"); struct dirent *e; int seen1 = 0, seenc = 0, others = 0;
    while (d && (e = readdir(d))) { int p = atoi(e->d_name); if (!p) continue; if (p == 1) seen1 = 1; else if (p == c) seenc = 1; else others++; }
    if (d) closedir(d);
    CHECK("/proc lists only the namespace", seen1 && seenc && !others);
    int pd = open("/proc", O_RDONLY | O_DIRECTORY); snprintf(path, sizeof path, "%d/stat", c); fd = openat(pd, path, O_RDONLY);
    CHECK("openat relative to /proc", fd >= 0 && read(fd, buf, 32) > 0 && atoi(buf) == c); close(fd); close(pd);
    CHECK("pid outside is not in /proc", (snprintf(path, sizeof path, "/proc/%d/stat", outer_parent), access(path, F_OK) == -1));
#else
    (void) path; (void) buf;
#endif
    kill(c, SIGKILL); code(c);

    c = syscall(SYS_clone, (unsigned long) (CLONE_NEWPID | SIGCHLD), 0, 0, 0, 0);       /* nested */
    if (c == 0) _exit(getpid() == 1 && getppid() == 0 ? 0 : 1);
    CHECK("nested namespace", c > 1 && c < 300 && code(c) == 0);

    c = fork(); if (c == 0) { pause(); _exit(0); }         /* left running: init's exit takes it down */
    if (write(up[1], "x", 1) != 1) exit(1);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    pid_t me = getpid();
    char before[64], after[64]; ssize_t n = readlink("/proc/self/ns/pid", before, 63); before[n > 0 ? n : 0] = 0;

    int p[2]; if (pipe(p)) return 1;
    CHECK("unshare(CLONE_NEWPID)", unshare(CLONE_NEWPID) == 0);
    CHECK("the caller keeps its pid", getpid() == me);
    pid_t c = fork();
    if (c == 0) {
        close(p[0]);
        init_main(me);
        /* a grandchild still holding the write end must die with us */
        pid_t g = fork(); if (g == 0) { setsid(); pause(); _exit(0); }
        close(p[1]); _exit(42);
    }
    close(p[1]);
    CHECK("the parent sees an outer pid", c > 1 && kill(c, 0) == 0);
    CHECK("init's exit status", code(c) == 42);
    struct { char b[4]; } x; ssize_t r; int bytes = 0; while ((r = read(p[0], &x, sizeof x)) > 0) bytes += (int) r; close(p[0]);
    CHECK("init's exit killed every process of the namespace", r == 0);
    pid_t again = fork(); if (again == 0) _exit(0);
    CHECK("no new process after init is gone", again == -1 && errno == ENOMEM);
    if (again > 0) code(again);

    /* a second namespace, from a child so that this process can unshare again */
    c = fork();
    CHECK("this process can still not fork into the dead namespace", c == -1);
    _Exit(0);
}
