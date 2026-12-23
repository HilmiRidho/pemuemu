/* `pemu login`: the command is the init of its PID namespace, with the kernel's rules for it (tests/integration/pidns_login.sh). */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>
static int bad;
#define CHECK(n, c) do { if (!(c)) { printf("FAIL %s\n", n); bad = 1; } } while (0)
static volatile int got;
static void on(int s) { got = s; }
static int sig_of(pid_t p) { int st = 0; waitpid(p, &st, 0); return WIFSIGNALED(st) ? WTERMSIG(st) : 0; }
static int child_dies(int sig) { pid_t c = fork(); if (!c) { raise(sig); _exit(0); } return sig_of(c) == sig; }
int main(int argc, char **argv) {
    CHECK("pid 1", getpid() == 1 && getppid() == 0);
    if (argc > 1 && !strcmp(argv[1], "reboot")) { reboot(RB_AUTOBOOT); return 1; }   /* ends the session: init "dies" of SIGHUP */
    if (argc > 1 && !strcmp(argv[1], "wait")) {                             /* a SIGTERM from the host arrives meanwhile: dropped, no EINTR */
        puts("up"); fflush(stdout);
        struct timespec t = {4, 0}; return nanosleep(&t, 0) == 0 ? 9 : 8;
    }
    struct stat a, b;                                                        /* systemd: "am I in a chroot?" */
    CHECK("/proc/1/root is /", stat("/", &a) == 0 && stat("/proc/1/root", &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino);
    CHECK("container=", getenv("container") && !strcmp(getenv("container"), "pemu"));
    kill(1, SIGTERM); raise(SIGINT); raise(SIGHUP); kill(1, SIGKILL);       /* all dropped */
    CHECK("child of init dies by SIGTERM", child_dies(SIGTERM));
    if (argc > 1) { if (!bad) puts("pid1: ok"); return bad; }               /* after execve */
    signal(SIGUSR1, on); raise(SIGUSR1); CHECK("handler runs", got == SIGUSR1);
    signal(SIGUSR1, SIG_DFL); raise(SIGUSR1);                              /* dropped again */
    CHECK("child after handler reset", child_dies(SIGUSR1));
    int p[2]; CHECK("pipe", pipe(p) == 0);
    pid_t m = fork();
    if (!m) {                                                               /* orphan: re-parents to 1 */
        if (!fork()) { struct timespec t = {0, 200000000}; nanosleep(&t, 0); pid_t pp = getppid(); write(p[1], &pp, sizeof pp); _exit(0); }
        _exit(0);
    }
    pid_t pp = -1; waitpid(m, 0, 0);
    CHECK("orphan re-parented", read(p[0], &pp, sizeof pp) == sizeof pp && pp == 1);
    CHECK("orphan reaped by init", wait(0) > 0);
    execl("/proc/self/exe", argv[0], "again", (char *) 0);
    puts("FAIL execve"); return 1;
}
