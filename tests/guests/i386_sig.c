#define _GNU_SOURCE
#include <stdio.h>
#include <signal.h>
#include <setjmp.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <ucontext.h>
static volatile int got, gsig; static volatile int infocode, infopid;
static void h1(int s) { got++; gsig = s; }
static void h2(int s, siginfo_t *si, void *u) { got++; gsig = s; infocode = si->si_code; infopid = si->si_pid == getpid(); ucontext_t *uc = u; if (!uc->uc_mcontext.gregs[REG_EIP]) puts("noeip"); }
static sigjmp_buf jb;
static void segv(int s, siginfo_t *si, void *u) { printf("segv addr=%p code=%d\n", si->si_addr, si->si_code); siglongjmp(jb, 1); }
static volatile int alarmed; static void al(int s) { alarmed = 1; }
static char altst[65536]; static volatile int onalt;
static void ah(int s) { char x; onalt = (&x >= altst && &x < altst + sizeof altst); }
static volatile int fpe; static void fh(int s) { fpe = 1; siglongjmp(jb, 2); }
int main() {
    signal(SIGUSR1, h1); raise(SIGUSR1); printf("signal: got=%d sig=%d\n", got, gsig);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = h2; sa.sa_flags = SA_SIGINFO; sigaction(SIGUSR2, &sa, 0);
    kill(getpid(), SIGUSR2); printf("siginfo: got=%d sig=%d code=%d pid=%d\n", got, gsig, infocode, infopid);
    sa.sa_sigaction = segv; sigaction(SIGSEGV, &sa, 0);
    if (!sigsetjmp(jb, 1)) { *(volatile int *)0x10 = 1; } printf("recovered\n");
    sa.sa_sigaction = (void*)fh; sa.sa_flags = 0; sigaction(SIGFPE, &sa, 0);
    if (!sigsetjmp(jb, 1)) { volatile int z = 0; volatile int q = 5 / z; (void)q; } printf("fpe=%d\n", fpe);
    signal(SIGALRM, al); alarm(1); pause(); printf("alarm=%d\n", alarmed);
    stack_t ss = { altst, 0, sizeof altst }; sigaltstack(&ss, 0);
    memset(&sa, 0, sizeof sa); sa.sa_handler = ah; sa.sa_flags = SA_ONSTACK; sigaction(SIGUSR1, &sa, 0); raise(SIGUSR1); printf("onalt=%d\n", onalt);
    sigset_t m, o, p; sigemptyset(&m); sigaddset(&m, SIGUSR1); sigprocmask(SIG_BLOCK, &m, &o); got = 0; raise(SIGUSR1);
    sigpending(&p); printf("blocked got=%d pending=%d\n", got, sigismember(&p, SIGUSR1)); sigprocmask(SIG_SETMASK, &o, 0); printf("unblocked got=%d\n", got);
    signal(SIGCHLD, h1); got = 0; pid_t c = fork(); if (!c) _exit(7); int st; waitpid(c, &st, 0); printf("child %d got=%d\n", WEXITSTATUS(st), got);
    struct itimerval it = { {0, 0}, {0, 100000} }; signal(SIGALRM, al); alarmed = 0; setitimer(ITIMER_REAL, &it, 0); while (!alarmed) ; printf("itimer ok\n");
    sigemptyset(&m); sigaddset(&m, SIGUSR2); sigprocmask(SIG_BLOCK, &m, 0); kill(getpid(), SIGUSR2);
    siginfo_t si; struct timespec ts = {1, 0}; int r = sigtimedwait(&m, &si, &ts); printf("sigtimedwait=%d\n", r);
    sa.sa_handler = h1; sa.sa_flags = SA_RESETHAND | SA_NODEFER; sigaction(SIGUSR1, &sa, 0); got = 0; raise(SIGUSR1); printf("oneshot got=%d\n", got);
    return 0;
}
