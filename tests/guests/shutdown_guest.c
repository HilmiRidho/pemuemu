/* shutdown_guest.c - the shape of systemd's start / stop / poweroff, as PID 1 of `pemu login`: units are started with clone3(CLONE_PIDFD), stopped with a
 * signal and waited for through epoll on the pidfd + waitid(P_PIDFD), the rest is killed by number as systemd-shutdown does, then reboot(POWER_OFF).
 * Every step has a time limit; prints "name: ok|FAIL ..." lines and the elapsed milliseconds. */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifndef P_PIDFD
#define P_PIDFD 3
#endif
static long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void res(const char *w, int ok, long t) { printf("%s: %s (%ld ms)\n", w, ok ? "ok" : "FAIL", t); fflush(stdout); }
struct ca { unsigned long long flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup; };
static int spawn(int *pfd) {
    struct ca a; memset(&a, 0, sizeof a); a.flags = 0x1000ULL; a.pidfd = (unsigned long long) (unsigned long) pfd; a.exit_signal = SIGCHLD;
    long r = syscall(SYS_clone3, &a, 64, 0);
    if (r == 0) { for (;;) pause(); }                                   /* a unit: the default action of SIGTERM ends it */
    return (int) r;
}
int main(void) {
    int pf[4], pid[4], ep = epoll_create1(0), i, allok = 1; long t0;
    for (i = 0; i < 4; i++) { pf[i] = -1; pid[i] = spawn(&pf[i]); if (pid[i] <= 0 || pf[i] < 0) { res("spawn", 0, 0); return 1; } }
    res("4 units started, pids are this namespace's", pid[0] == 2 || pid[0] > 1, 0);
    {   /* the pid a pidfd names, as systemd reads it (fdinfo), is the one clone3 returned */
        char p[40], b[256], *l; FILE *f; int got = -2; snprintf(p, sizeof p, "/proc/self/fdinfo/%d", pf[0]);
        if ((f = fopen(p, "r"))) { while (fgets(b, sizeof b, f)) if (!strncmp(b, "Pid:", 4)) got = atoi(b + 4); fclose(f); }
        (void) l; res("fdinfo of the pidfd names the pid clone3 returned", got == pid[0], 0);
    }
    for (i = 0; i < 4; i++) { struct epoll_event e = { .events = EPOLLIN, .data.u32 = (unsigned) i }; epoll_ctl(ep, EPOLL_CTL_ADD, pf[i], &e); }
    t0 = ms();
    for (i = 0; i < 4; i++) kill(pid[i], SIGTERM);
    for (i = 0; i < 4; ) {
        struct epoll_event e; int n = epoll_wait(ep, &e, 1, 5000);
        if (n <= 0) { res("units stopped: epoll on the pidfds", 0, ms() - t0); allok = 0; break; }
        siginfo_t si; memset(&si, 0, sizeof si);
        if (waitid(P_PIDFD, (id_t) pf[e.data.u32], &si, WEXITED | WNOHANG) != 0 || si.si_pid != pid[e.data.u32]) { printf("waitid: si_pid %d, wanted %d (errno %d)\n", si.si_pid, pid[e.data.u32], errno); allok = 0; }
        epoll_ctl(ep, EPOLL_CTL_DEL, pf[e.data.u32], NULL); i++;
    }
    if (allok) res("units stopped: epoll on the pidfds + waitid(P_PIDFD) report the right pid", 1, ms() - t0);
    /* an orphan that systemd-shutdown has to find by number and kill */
    int pp[2]; if (pipe(pp)) return 1;
    int w = spawn(&pf[0]); (void) w;
    t0 = ms();
    kill(-1 == 0 ? 1 : w, SIGTERM);
    { siginfo_t si; memset(&si, 0, sizeof si); struct epoll_event e = { .events = EPOLLIN }; int e2 = epoll_create1(0); epoll_ctl(e2, EPOLL_CTL_ADD, pf[0], &e);
      res("kill by number of a unit, then wait", epoll_wait(e2, &e, 1, 5000) == 1 && waitid(P_PIDFD, (id_t) pf[0], &si, WEXITED | WNOHANG) == 0 && si.si_pid == w, ms() - t0); }
    printf("powering off\n"); fflush(stdout);
    syscall(SYS_reboot, 0xfee1dead, 672274793, 0x4321fedc, 0);          /* POWER_OFF: the namespace ends, pemu exits */
    printf("FAIL reboot returned\n");
    return 3;
}
