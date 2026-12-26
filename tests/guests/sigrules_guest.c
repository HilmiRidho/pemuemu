/* sigrules_guest.c - kernel rules around init's end and signal actions, for tests/integration/sigrules.sh.  Needs (fake) root.  Every line must be "ok". */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static int rc;
static void check(int ok, const char *w) { printf("%s %s\n", ok ? "ok" : "FAIL", w); fflush(stdout); if (!ok) rc = 1; }
/* a namespace init ends while 20 members live: once it is waited for, all of them are gone (the pipe they hold is at EOF).
 * how: 0 init exits, 1 init calls reboot(), 2 a member calls reboot() */
static int zapped(int how) {
    int bad = 0;
    for (int r = 0; r < 30; r++) {
        int p[2]; if (pipe(p)) return 0;
        long i = syscall(SYS_clone, CLONE_NEWPID | SIGCHLD, 0, 0, 0, 0);
        if (i == 0) {
            close(p[0]);
            for (int k = 0; k < 20; k++) if (fork() == 0) { pause(); _exit(0); }
            if (how == 2 && fork() == 0) syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0);
            if (how == 1) syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0);
            if (how == 2) pause();
            _exit(0);
        }
        close(p[1]); if (i < 0 || waitpid((pid_t) i, 0, 0) != i) return 0;
        fcntl(p[0], F_SETFL, O_NONBLOCK); char c; if (read(p[0], &c, 1) != 0) bad++; close(p[0]);
    }
    return !bad;
}
static volatile sig_atomic_t got;
static void on_chld(int s) { (void) s; got = 1; }
static int autoreaped(void) { pid_t c = fork(); if (c == 0) _exit(0); return waitpid(c, 0, 0) == -1 && errno == ECHILD; }
int main(void) {
    check(zapped(0), "init exit: no member left after wait");
    check(zapped(1), "reboot by init: no member left after wait");
    check(zapped(2), "reboot by a member: no member left after wait");
    struct { unsigned long h, f, r, m; } k = { 0 }; unsigned long set = 0;
    check(syscall(SYS_rt_sigaction, SIGUSR1, &k, 0, 4) == -1 && errno == EINVAL, "rt_sigaction with a bad sigsetsize");
    check(syscall(SYS_rt_sigprocmask, SIG_BLOCK, &set, 0, 4) == -1 && errno == EINVAL, "rt_sigprocmask with a bad sigsetsize");
    struct sigaction sa = { 0 }; sa.sa_handler = SIG_DFL; sa.sa_flags = SA_NOCLDWAIT; sigaction(SIGCHLD, &sa, 0);
    check(autoreaped(), "SA_NOCLDWAIT with SIG_DFL");
    sa.sa_handler = on_chld; sigaction(SIGCHLD, &sa, 0);
    check(autoreaped() && got, "SA_NOCLDWAIT with a handler");
    sa.sa_flags = SA_NOCLDSTOP; sigaction(SIGCHLD, &sa, 0); got = 0;
    pid_t c = fork(); if (c == 0) { raise(SIGSTOP); _exit(0); }
    int st; waitpid(c, &st, WUNTRACED); usleep(100000); check(WIFSTOPPED(st) && !got, "SA_NOCLDSTOP");
    kill(c, SIGKILL); waitpid(c, 0, 0);
    return rc;
}
