/* pidns_init_guest.c - the kernel's rules for a PID namespace's init, for tests/integration/pidns_login.sh (the command of `pemu login` is PID 1).
 *   (no argument)  pid 1, no parent, a signal without a handler is dropped, an orphan becomes its child: prints "pid1: ok" or "pid1: FAIL <what>"
 *   wait           prints "up", stays alive through a SIGTERM that nobody handles (dropped), then exits 9
 *   reboot         reboot(LINUX_REBOOT_CMD_RESTART): the fake root's init is ended by SIGHUP (exit status 129); returns only if that did not happen */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static void nap(int s) { struct timespec t = { s, 0 }; while (nanosleep(&t, &t) < 0) ; }
/* fork() from a thread that is not the main one: the child's only thread ends the child with its own status */
static void *forker(void *st) { pid_t c = fork(); if (c == 0) syscall(SYS_exit, 7); if (waitpid(c, st, 0) != c) *(int *) st = -1; return 0; }
/* init's main thread exits first: group = the other one ends the process (11), else it only exits itself and the status is main's (5) */
static void *late(void *group) { nap(1); if (getpid() != 1) _exit(1); if (group) _exit(11); syscall(SYS_exit, 0); return 0; }
/* a thread of init blocks SIGUSR2 and waits for it; the main thread does not block it */
static volatile int wtid, sent, got;
static void *waiter(void *a) {
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIGUSR2); pthread_sigmask(SIG_BLOCK, &s, 0);
    wtid = (int) syscall(SYS_gettid); while (!sent) nap(1);
    struct timespec t = { 1, 0 }; got = sigtimedwait(&s, 0, &t); return a;
}
static int fail(const char *w) { printf("pid1: FAIL %s\n", w); return 1; }
static volatile int caught;
static void on_fault(int s) { (void) s; caught++; }
/* a child sends s to init */
static void from_child(int s) { pid_t c = fork(); if (c == 0) { kill(1, s); syscall(SYS_tgkill, 1, 1, s); _exit(0); } waitpid(c, 0, 0); }
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "wait")) { printf("up\n"); fflush(stdout); nap(3); return 9; }
    if (argc > 1 && !strcmp(argv[1], "reboot")) { syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0); nap(5); return 0; }
    if (argc > 1 && (!strcmp(argv[1], "mainexit") || !strcmp(argv[1], "lastexit"))) {
        pthread_t t; if (pthread_create(&t, 0, late, argv[1][0] == 'm' ? argv : 0)) return 1;
        syscall(SYS_exit, 5);
    }
    if (getpid() != 1) return fail("getpid is not 1");
    if (getppid() != 0) return fail("getppid is not 0");
    if (kill(1, SIGUSR1) != 0) return fail("kill(1, SIGUSR1)");               /* no handler: dropped, we are still here */
    nap(1);
    const int fs[2] = { SIGSEGV, SIGBUS };
    for (int i = 0; i < 2; i++) {                                              /* sent, not a CPU fault: dropped at SIG_DFL, delivered to a handler */
        from_child(fs[i]); raise(fs[i]);
        signal(fs[i], on_fault); caught = 0; from_child(fs[i]); raise(fs[i]); if (!caught) return fail("a sent SIGSEGV / SIGBUS does not reach init's handler");
        signal(fs[i], SIG_DFL); from_child(fs[i]); raise(fs[i]);
    }
    struct sigaction rh = { 0 }; rh.sa_handler = on_fault; rh.sa_flags = SA_RESETHAND;     /* init's one-shot handler: the next one is dropped again */
    if (sigaction(SIGUSR1, &rh, 0)) return fail("sigaction SA_RESETHAND");
    caught = 0; raise(SIGUSR1); from_child(SIGUSR1); raise(SIGUSR1); nap(1);
    if (caught != 1) return fail("SA_RESETHAND of init");
    errno = 0;                                                                 /* CLONE_PARENT | SIGCHLD: init makes no siblings */
    long cp = syscall(SYS_clone, 0x8000 | SIGCHLD, 0, 0, 0, 0);
    if (cp == 0) _exit(0);
    if (cp != -1 || errno != EINVAL) return fail("init's CLONE_PARENT is not EINVAL");
    errno = 0;                                                                 /* a bad second magic must not end init */
    if (syscall(SYS_reboot, 0xfee1dead, 0, 0x01234567, 0) != -1 || errno != EINVAL) return fail("reboot with a bad magic2 is not EINVAL");
    setpgid(0, 0);                                                             /* SIGKILL to init's own group through a pidfd: init stays */
    pid_t k = fork();
    if (k == 0) { int fd = (int) syscall(SYS_pidfd_open, 1, 0); syscall(SYS_pidfd_send_signal, fd, SIGKILL, 0, 4); _exit(3); }
    int ks; if (waitpid(k, &ks, 0) != k || !WIFSIGNALED(ks) || WTERMSIG(ks) != SIGKILL) return fail("pidfd group SIGKILL does not reach the sender");
    pthread_t ft; int fst = -1;
    if (pthread_create(&ft, 0, forker, &fst) || pthread_join(ft, 0)) return fail("forking thread");
    if (!WIFEXITED(fst) || WEXITSTATUS(fst) != 7) return fail("exit(2) in a child forked by a thread loses its status");
    int sr = -1;                                                               /* init reaps orphans whatever its subreaper flag says */
    if (prctl(PR_GET_CHILD_SUBREAPER, &sr) || sr != 0) return fail("init starts as a child subreaper");
    if (prctl(PR_SET_CHILD_SUBREAPER, 1) || prctl(PR_GET_CHILD_SUBREAPER, &sr) || sr != 1) return fail("PR_SET_CHILD_SUBREAPER 1 is not read back");
    if (prctl(PR_SET_CHILD_SUBREAPER, 0) || prctl(PR_GET_CHILD_SUBREAPER, &sr) || sr != 0) return fail("PR_SET_CHILD_SUBREAPER 0 is not read back");
    pthread_t wt; if (pthread_create(&wt, 0, waiter, 0)) return fail("waiter thread");
    while (!wtid) sched_yield();
    pid_t sc = fork(); if (sc == 0) _exit(syscall(SYS_tgkill, 1, wtid, SIGUSR2) != 0);
    waitpid(sc, 0, 0); sent = 1; pthread_join(wt, 0);
    if (got != SIGUSR2) return fail("a signal blocked by the target thread of init is dropped");
    long ni = syscall(SYS_clone, 0x20000000 /*CLONE_NEWPID*/ | SIGCHLD, 0, 0, 0, 0);    /* a nested init reboots: waitid sees SIGHUP */
    if (ni == 0) { syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0); _exit(1); }
    siginfo_t si;
    if (ni < 0 || waitid(P_PID, (id_t) ni, &si, WEXITED | WNOWAIT) || si.si_code != CLD_KILLED || si.si_status != SIGHUP) return fail("waitid WNOWAIT after reboot");
    if (waitid(P_PID, (id_t) ni, &si, WEXITED) || si.si_code != CLD_KILLED || si.si_status != SIGHUP) return fail("waitid after reboot");
    int pf[2]; if (pipe(pf)) return fail("pipe");
    pid_t c = fork();
    if (c == 0) {                                                              /* child: forks a grandchild and exits at once */
        pid_t g = fork();
        if (g == 0) { nap(1); int pp = getppid(); if (write(pf[1], &pp, sizeof pp) < 0) _exit(2); _exit(0); }
        _exit(0);
    }
    int st; if (waitpid(c, &st, 0) != c) return fail("waitpid of the child");
    int pp = -1; close(pf[1]);
    if (read(pf[0], &pp, sizeof pp) != sizeof pp || pp != 1) return fail("an orphan is not the child of init");
    pid_t w = wait(&st); if (w < 0) return fail("the orphan was not reaped by init");
    puts("pid1: ok");
    return 0;
}
