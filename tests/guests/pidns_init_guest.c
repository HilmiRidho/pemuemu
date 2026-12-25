/* pidns_init_guest.c - the kernel's rules for a PID namespace's init, for tests/integration/pidns_login.sh (the command of `pemu login` is PID 1).
 *   (no argument)  pid 1, no parent, a signal without a handler is dropped, an orphan becomes its child: prints "pid1: ok" or "pid1: FAIL <what>"
 *   wait           prints "up", stays alive through a SIGTERM that nobody handles (dropped), then exits 9
 *   reboot         reboot(LINUX_REBOOT_CMD_RESTART): the fake root's init is ended by SIGHUP (exit status 129); returns only if that did not happen */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static void nap(int s) { struct timespec t = { s, 0 }; while (nanosleep(&t, &t) < 0) ; }
static int fail(const char *w) { printf("pid1: FAIL %s\n", w); return 1; }
static volatile int caught;
static void on_fault(int s) { (void) s; caught++; }
/* a child sends s to init */
static void from_child(int s) { pid_t c = fork(); if (c == 0) { kill(1, s); syscall(SYS_tgkill, 1, 1, s); _exit(0); } waitpid(c, 0, 0); }
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "wait")) { printf("up\n"); fflush(stdout); nap(3); return 9; }
    if (argc > 1 && !strcmp(argv[1], "reboot")) { syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0); nap(5); return 0; }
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
