/* pidns_reboot_guest.c - reboot(2) by a nested PID namespace init: every SIGCHLD siginfo says CLD_KILLED by SIGHUP, as wait does, before and after the
 * child is reaped.  Needs (fake) root.  Prints "ok reboot siginfo" or "FAIL <what>"; for tests/integration/pidns.sh and pidns_login.sh. */
#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static volatile sig_atomic_t seen, code, status;
static void on_chld(int s, siginfo_t *si, void *u) { (void) s; (void) u; code = si->si_code; status = si->si_status; seen = 1; }
static pid_t rebooter(void) {
    long p = syscall(SYS_clone, CLONE_NEWPID | SIGCHLD, 0, 0, 0, 0);
    if (p == 0) { syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0); _exit(1); }
    return (pid_t) p;
}
static int reap(pid_t p) { int st; return waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGHUP; }
static int fail(const char *w, int after) { printf("FAIL %s %s wait\n", w, after ? "after" : "before"); return 1; }
int main(void) {
    struct sigaction sa = { 0 }; sa.sa_sigaction = on_chld; sa.sa_flags = SA_SIGINFO; sigaction(SIGCHLD, &sa, 0);
    sigset_t m, old; sigemptyset(&m); sigaddset(&m, SIGCHLD); sigprocmask(SIG_BLOCK, &m, &old);
    for (int after = 0; after < 2; after++) {
        siginfo_t si; pid_t p;
        p = rebooter(); if (p < 0) return fail("clone", after);
        if (after && !reap(p)) return fail("wait status", after);
        seen = 0; if (!after) { while (!seen) sigsuspend(&old); } else { sigprocmask(SIG_SETMASK, &old, 0); while (!seen) usleep(1000); sigprocmask(SIG_BLOCK, &m, 0); }
        if (code != CLD_KILLED || status != SIGHUP) return fail("handler", after);
        if (!after && !reap(p)) return fail("wait status", after);
        p = rebooter();
        if (after && !reap(p)) return fail("wait status", after);
        if (sigwaitinfo(&m, &si) != SIGCHLD || si.si_code != CLD_KILLED || si.si_status != SIGHUP) return fail("sigwaitinfo", after);
        if (!after && !reap(p)) return fail("wait status", after);
        int fd = signalfd(-1, &m, SFD_CLOEXEC); struct signalfd_siginfo ss;
        p = rebooter();
        if (after && !reap(p)) return fail("wait status", after);
        if (read(fd, &ss, sizeof ss) != sizeof ss || ss.ssi_code != CLD_KILLED || ss.ssi_status != SIGHUP) return fail("signalfd", after);
        if (!after && !reap(p)) return fail("wait status", after);
        close(fd);
    }
    puts("ok reboot siginfo");
    return 0;
}
