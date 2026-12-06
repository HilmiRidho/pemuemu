/* clone3 with set_tid in an emulated PID namespace (needs fake root: pemu --root-id).  SPDX-License-Identifier: Apache-2.0
 * Prints "ok NAME" / "FAIL NAME ..."; 10 ok lines expected. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/syscall.h>

#define CHECK(name, c) do { if (c) printf("ok %s\n", name); else { printf("FAIL %s (line %d, errno %s)\n", name, __LINE__, strerror(errno)); fails++; } } while (0)
static int fails;
struct ca { uint64_t flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup; };
static int code(pid_t p) { int st; if (waitpid(p, &st, 0) != p) return -1; return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st); }
static long c3(struct ca *a) { return syscall(435, a, sizeof *a); }
/* a thread made by clone3: the child has no usable return address on its new stack, so it exits right here (x86_64) */
static long thread_c3(struct ca *a) {
    long ret;
    __asm__ volatile("syscall\n\t" "test %%rax, %%rax\n\t" "jnz 1f\n\t" "mov $60, %%eax\n\t" "xor %%edi, %%edi\n\t" "syscall\n" "1:"
                     : "=a"(ret) : "0"(435L), "D"(a), "S"(sizeof *a) : "rcx", "r11", "cc", "memory");
    return ret;
}

static void in_namespace(void) {                 /* we are number 1 of a new namespace */
    CHECK("set_tid=1 makes init", getpid() == 1);
    int blk[2]; if (pipe(blk)) _exit(2);
    int tids[1] = { 77 };
    struct ca a; memset(&a, 0, sizeof a); a.exit_signal = SIGCHLD; a.set_tid = (uint64_t) (uintptr_t) tids; a.set_tid_size = 1;
    long k = c3(&a);
    if (k == 0) { char b; close(blk[1]); if (read(blk[0], &b, 1) < 0) _exit(3); _exit(getpid() == 77 ? 0 : 1); }
    CHECK("set_tid=77 in a namespace: the parent sees 77", k == 77);
    errno = 0; long k2 = c3(&a);
    CHECK("number in use: EEXIST", k2 < 0 && errno == EEXIST);
    tids[0] = 0; errno = 0; k2 = c3(&a);
    CHECK("number 0: EINVAL", k2 < 0 && errno == EINVAL);
    if (write(blk[1], "x", 1) != 1) _exit(4);
    CHECK("the child had number 77", k > 0 && code((pid_t) k) == 0);
    {                                                    /* set_tid for a thread */
        static volatile int ctid; static volatile int ptid; int t88[1] = { 88 };
        size_t ss = 1 << 16; char *stk = malloc(ss);
        struct ca t; memset(&t, 0, sizeof t);
        t.flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM | CLONE_CHILD_SETTID | CLONE_PARENT_SETTID;
        t.child_tid = (uint64_t) (uintptr_t) &ctid; t.parent_tid = (uint64_t) (uintptr_t) &ptid;
        t.stack = (uint64_t) (uintptr_t) stk; t.stack_size = ss; t.set_tid = (uint64_t) (uintptr_t) t88; t.set_tid_size = 1;
        long r = thread_c3(&t);
        for (int i = 0; i < 200 && !ctid; i++) usleep(10000);
        CHECK("set_tid=88 for a thread", r == 88 && ptid == 88 && ctid == 88);
    }
    _exit(fails ? 1 : 0);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    int tids[1] = { 1 };
    struct ca a; memset(&a, 0, sizeof a); a.exit_signal = SIGCHLD; a.flags = CLONE_NEWPID; a.set_tid = (uint64_t) (uintptr_t) tids; a.set_tid_size = 1;
    long c = c3(&a);
    if (c == 0) in_namespace();
    CHECK("clone3 NEWPID with set_tid=1", c > 0 && code((pid_t) c) == 0);
    tids[0] = 5; errno = 0; c = c3(&a);
    if (c == 0) _exit(0);
    CHECK("the first task of a namespace must be 1: EINVAL", c < 0 && errno == EINVAL);
    a.flags = 0; tids[0] = 1; errno = 0; c = c3(&a);
    if (c == 0) _exit(0);
    CHECK("set_tid in the initial namespace: EINVAL", c < 0 && errno == EINVAL);
    a.flags = CLONE_NEWPID; a.set_tid = 0; errno = 0; c = c3(&a);
    if (c == 0) _exit(0);
    CHECK("set_tid_size without set_tid: EINVAL", c < 0 && errno == EINVAL);
    return fails ? 1 : 0;
}
