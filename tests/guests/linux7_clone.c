/* linux7_clone.c - the clone3 flags of Linux 7.x (CLONE_NNP, CLONE_AUTOREAP, CLONE_PIDFD_AUTOKILL, CLONE_EMPTY_MNTNS) and what copy_process() checks about
 * them.  Expected answers: tests/data/linux7_clone.expected (from kernel/fork.c of 7.3). */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
struct ca { uint64_t flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup; };
#define NNP (1ULL << 35)
#define AUTOREAP (1ULL << 34)
#define AUTOKILL (1ULL << 36)
#define EMPTY_MNTNS (1ULL << 37)
static void say(const char *w, long r) { if (r < 0) printf("%s: errno %d\n", w, errno); else printf("%s: ok\n", w); }
static long c3(uint64_t flags, uint64_t sig) {
    struct ca a; memset(&a, 0, sizeof a); a.flags = flags; a.exit_signal = sig;
    return syscall(435, &a, sizeof a);
}
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    long r = c3(NNP, SIGCHLD);
    if (r == 0) _exit(prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 1 ? 0 : 3);
    if (r > 0) { int st = 0; waitpid((pid_t) r, &st, 0); printf("nnp child: %d\n", WIFEXITED(st) ? WEXITSTATUS(st) : 99); } else say("nnp child", r);
    r = c3(0, SIGCHLD);
    if (r == 0) _exit(prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) == 0 ? 0 : 3);
    if (r > 0) { int st = 0; waitpid((pid_t) r, &st, 0); printf("plain child: %d\n", WIFEXITED(st) ? WEXITSTATUS(st) : 99); } else say("plain child", r);
    say("nnp with thread", c3(NNP | 0x10000 | 0x800 | 0x100 | 0x200 | 0x400, 0));
    say("autoreap with exit signal", c3(AUTOREAP, SIGCHLD));
    say("autoreap with parent", c3(AUTOREAP | 0x8000, 0));
    say("autokill without pidfd", c3(AUTOKILL | AUTOREAP | NNP, 0));
    say("autokill without autoreap", c3(AUTOKILL | 0x1000 | NNP, 0));
    say("unknown flag", c3(1ULL << 40, SIGCHLD));
    say("unshare empty mntns", unshare(0x00100000));
    return 0;
}
