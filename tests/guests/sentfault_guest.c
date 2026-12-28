/* sentfault_guest.c - SIGSEGV / SIGBUS / SIGILL / SIGFPE that are SENT (kill, tgkill) to a process with a handler are ordinary signals, not CPU faults: a second one that
 * arrives while the first one's frame is being built must not kill the process, and a blocking read() is restarted (SA_RESTART) or ends with EINTR, as for any signal.
 * For tests/integration/sentfault.sh. */
#define _GNU_SOURCE
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static volatile sig_atomic_t got, bad;
static void on(int s, siginfo_t *si, void *u) { (void) u; got++; if (si->si_signo != s || si->si_code > 0) bad++; }
static sigjmp_buf jb; static volatile int fcode;
static void on_de(int s, siginfo_t *si, void *u) { (void) s; (void) u; fcode = si->si_code; siglongjmp(jb, 1); }
int main(void) {
    const int sigs[4] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE };
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = on; sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    for (int i = 0; i < 4; i++) sigaction(sigs[i], &sa, 0);
    pid_t me = getpid();
    for (int i = 0; i < 4; i++) {                              /* a storm of them from two senders */
        got = 0; pid_t c[2];
        for (int k = 0; k < 2; k++) if (!(c[k] = fork())) { for (int n = 0; n < 20000; n++) { kill(me, sigs[i]); syscall(SYS_tgkill, me, me, sigs[i]); } _exit(0); }
        for (int k = 0; k < 2; k++) while (waitpid(c[k], 0, 0) < 0 && errno == EINTR) ;
        if (!got || bad) { printf("FAIL storm %d got=%d bad=%d\n", sigs[i], (int) got, (int) bad); return 1; }
    }
    for (int restart = 0; restart < 2; restart++) {
        sa.sa_flags = SA_SIGINFO | (restart ? SA_RESTART : 0); sigaction(SIGSEGV, &sa, 0);
        int p[2]; if (pipe(p)) return 1;
        got = 0; pid_t c = fork();
        if (!c) { usleep(200000); kill(me, SIGSEGV); usleep(200000); if (write(p[1], "x", 1) != 1) _exit(1); _exit(0); }
        char b; errno = 0; ssize_t n = read(p[0], &b, 1); int e = errno;
        while (waitpid(c, 0, 0) < 0 && errno == EINTR) ;
        if (got != 1 || (restart ? n != 1 : n != -1 || e != EINTR)) { printf("FAIL read restart=%d n=%zd errno=%d got=%d\n", restart, n, e, (int) got); return 1; }
        close(p[0]); close(p[1]);
    }
    /* a real divide error is still a fault of the instruction itself: nothing after it runs, and the handler is told what it was */
    sa.sa_sigaction = on_de; sa.sa_flags = SA_SIGINFO; sigaction(SIGFPE, &sa, 0);
    for (volatile int i = 0; i < 1000; i++) {
        volatile int after = 0; fcode = 0;
        if (!sigsetjmp(jb, 1)) { unsigned a = 1, d = 0, z = 0; __asm__ volatile("divl %2" : "+a"(a), "+d"(d) : "r"(z) : "cc"); after = 1; }
        if (after || fcode != FPE_INTDIV) { printf("FAIL divide error after=%d code=%d\n", after, fcode); return 1; }
    }
    puts("sentfault: ok");
    return 0;
}
