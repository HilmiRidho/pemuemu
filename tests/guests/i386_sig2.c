#define _GNU_SOURCE
#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <pthread.h>
static volatile int n, nested;
static void old(int s) { n += 10 + s; }
struct oldsa { void *h; unsigned long mask; unsigned long flags; void *rest; };
static void nest(int s) { if (nested++ < 3) raise(SIGUSR2); n++; }
static void eintr(int s) { n += 100; }
static volatile double fpv;
static void fph(int s) { volatile double t = 1.5; fpv = t * 2; }
static void *th(void *a) { kill(getpid(), SIGUSR1); usleep(10000); return 0; }
static volatile pthread_t sigthr; static void who(int s) { sigthr = pthread_self(); }
int main() {
    long r = syscall(SYS_signal, SIGUSR1, old); printf("signal() old=%ld\n", r); raise(SIGUSR1); printf("old-frame n=%d\n", n);
    struct oldsa a = { old, 0, 0x10000000, 0 }, o; r = syscall(SYS_sigaction, SIGUSR1, &a, &o); printf("sigaction %ld oldh %d\n", r, o.h == (void*)old); n = 0; raise(SIGUSR1); printf("n=%d\n", n);
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = nest; sa.sa_flags = SA_NODEFER; sigaction(SIGUSR2, &sa, 0); raise(SIGUSR2); printf("nested n=%d nested=%d\n", n, nested);
    sa.sa_handler = eintr; sa.sa_flags = 0; sigaction(SIGALRM, &sa, 0); int p[2]; pipe(p); alarm(1); char b; ssize_t x = read(p[0], &b, 1); printf("read eintr %zd %s n=%d\n", x, strerror(errno), n);
    sa.sa_handler = fph; sigaction(SIGUSR1, &sa, 0); volatile double keep = 3.25; raise(SIGUSR1); printf("fp keep=%g fpv=%g\n", keep, fpv);
    sigset_t m, om; sigemptyset(&m); sigaddset(&m, SIGUSR1); sigprocmask(SIG_BLOCK, &m, &om); pid_t c = fork();
    if (!c) { usleep(100000); kill(getppid(), SIGUSR1); _exit(0); }
    n = 0; sa.sa_handler = old; sigaction(SIGUSR1, &sa, 0); sigsuspend(&om); printf("sigsuspend n=%d\n", n); waitpid(c, 0, 0);
    sa.sa_handler = who; sigaction(SIGUSR1, &sa, 0); sigprocmask(SIG_UNBLOCK, &m, 0); pthread_t t; pthread_create(&t, 0, th, 0); pthread_join(t, 0); printf("process signal handled %d\n", sigthr != 0);
    return 0;
}
