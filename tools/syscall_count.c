/* tools/syscall_count.c - ground truth for PEMU_HOST_STATS: counts the syscalls a command (and its children) really makes, with ptrace.
 * SPDX-License-Identifier: Apache-2.0
 * Not part of pemu (it uses the system's libc).  tests/manual/host_stats_truth.sh builds it and compares it with PEMU_HOST_STATS.
 * usage: syscall_count CMD [ARGS...]     stderr: "TOTAL <calls> KINDS <kinds>" then one "<syscall number> <count>" line per kind (x86_64). */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>

#define NR_MAX 1024
static unsigned long cnt[NR_MAX];
static unsigned char in_call[1 << 22 >> 3 << 3];   /* pid -> inside a syscall (entry stop seen); pids above the table are folded */

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s CMD [ARGS...]\n", argv[0]); return 2; }
    pid_t p = fork();
    if (p < 0) return 2;
    if (!p) { ptrace(PTRACE_TRACEME, 0, 0, 0); raise(SIGSTOP); execvp(argv[1], argv + 1); _exit(127); }
    int st;
    waitpid(p, &st, 0);
    ptrace(PTRACE_SETOPTIONS, p, 0, PTRACE_O_TRACESYSGOOD | PTRACE_O_TRACEFORK | PTRACE_O_TRACEVFORK | PTRACE_O_TRACECLONE | PTRACE_O_EXITKILL);
    ptrace(PTRACE_SYSCALL, p, 0, 0);
    unsigned long total = 0;
    for (;;) {
        pid_t q = waitpid(-1, &st, __WALL);
        if (q < 0) break;
        if (WIFEXITED(st) || WIFSIGNALED(st)) { if (q == p) break; continue; }
        int sig = 0;
        if (WIFSTOPPED(st)) {
            if (WSTOPSIG(st) == (SIGTRAP | 0x80)) {
                size_t i = (size_t) q % sizeof in_call;
                in_call[i] ^= 1;
                if (!in_call[i]) {                         /* the exit stop: count once per call */
                    struct user_regs_struct r;
                    ptrace(PTRACE_GETREGS, q, 0, &r);
                    if (r.orig_rax < NR_MAX) { cnt[r.orig_rax]++; total++; }
                }
            } else if (WSTOPSIG(st) != SIGTRAP && WSTOPSIG(st) != SIGSTOP) sig = WSTOPSIG(st);
        }
        ptrace(PTRACE_SYSCALL, q, 0, sig);
    }
    unsigned long kinds = 0;
    for (int i = 0; i < NR_MAX; i++) kinds += cnt[i] != 0;
    fprintf(stderr, "TOTAL %lu KINDS %lu\n", total, kinds);
    for (int i = 0; i < NR_MAX; i++) if (cnt[i]) fprintf(stderr, "%d %lu\n", i, cnt[i]);
    return 0;
}
