/* PID 1 rules, printed line by line: tests/integration/pidns_diff.sh runs it under a real PID namespace (unshare) and under pemu and compares.
 * c_grp leaves the process group first: the kernel's kill(0) also reaches group members outside the namespace, pemu's does not. SPDX-License-Identifier: Apache-2.0 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static void R(const char *n, long r) { printf("%s=%ld e=%d\n", n, r < 0 ? -1L : r, r < 0 ? errno : 0); fflush(stdout); }
static int st(pid_t p) { int s = -1; waitpid(p, &s, __WALL); return s; }
static void h(int s) { (void) s; }
static char stk[65536];
static int ret0(void *a) { (void) a; return 0; }
static void wr(const char *f, const char *v) { int fd = open(f, O_WRONLY); long r = fd < 0 ? -1 : write(fd, v, strlen(v)); R(f, r); if (fd >= 0) close(fd); }
static void rd(const char *f) { char b[64] = ""; int fd = open(f, O_RDONLY); if (fd < 0) { R(f, -1); return; } if (read(fd, b, 63) < 0) b[0] = 0; close(fd); printf("%s:%s", f, b); fflush(stdout); }
static void child(const char *n, void (*f)(void)) { pid_t c = fork(); if (!c) { f(); _exit(0); } printf("%s status=%#x\n", n, st(c)); fflush(stdout); }
static void c_kill1(void) { R("c.kill1.KILL", kill(1, SIGKILL)); R("c.kill1.TERM", kill(1, SIGTERM)); R("c.kill1.STOP", kill(1, SIGSTOP)); R("c.kill1.0", kill(1, 0)); R("c.tgkill", syscall(SYS_tgkill, 1, 1, SIGKILL)); R("c.ppid", getppid()); }
static void c_grp(void) { setpgid(0, 0); kill(0, SIGKILL); }
static void c_all(void) { R("c.killall0", kill(-1, 0)); }
static void c_orph(void) { if (!fork()) { usleep(100000); printf("orphan ppid=%d\n", getppid()); fflush(stdout); _exit(0); } }
static void c_newns(void) {
    R("unshare", unshare(CLONE_NEWPID));
    R("unshare2", unshare(CLONE_NEWPID));
    pid_t c = fork();
    if (!c) { printf("nested pid=%d ppid=%d\n", getpid(), getppid()); rd("/proc/sys/kernel/pid_max"); rd("/proc/sys/kernel/ns_last_pid"); _exit(7); }
    printf("nested status=%#x\n", st(c)); R("fork_after_init_exit", fork());
}
static void c_reboot(void) { if (unshare(CLONE_NEWPID)) return; pid_t c = fork(); if (!c) { R("reboot.bad", syscall(SYS_reboot, 0xfee1dead, 672274793, 0x1234, 0)); reboot(RB_POWER_OFF); _exit(1); } printf("reboot status=%#x\n", st(c)); }
static void c_zap(void) {
    if (unshare(CLONE_NEWPID)) return; int p[2]; char x; if (pipe(p)) return;
    pid_t c = fork();
    if (!c) { if (!fork()) { close(p[0]); pause(); _exit(0); } _exit(0); }
    close(p[1]); st(c); fcntl(p[0], F_SETFL, O_NONBLOCK); R("zap_members_gone(read)", read(p[0], &x, 1));
}

static void ln(const char *p) { char b[128]; ssize_t k = readlink(p, b, 127); if (k < 0) { R(p, -1); return; } b[k] = 0; if (strchr(b, '[')) *strchr(b, '[') = 0; printf("%s->%s\n", p, b); fflush(stdout); }
static void status_lines(const char *p) { FILE *f = fopen(p, "r"); char l[256]; if (!f) { R(p, -1); return; } while (fgets(l, sizeof l, f)) if (!strncmp(l, "Pid:", 4) || !strncmp(l, "PPid:", 5) || !strncmp(l, "Tgid:", 5) || !strncmp(l, "NSpid:", 6)) printf("%s %s", p, l); fclose(f); fflush(stdout); }
static void *thr(void *a) { (void) a; R("thread.getpid", getpid()); R("thread.tid>1", syscall(SYS_gettid) > 1); return NULL; }
static void c_setns(void) {
    int me = open("/proc/self/ns/pid", O_RDONLY); R("open_ns", me >= 0); R("setns_self", setns(me, CLONE_NEWPID));
    if (unshare(CLONE_NEWPID)) return; int p[2]; if (pipe(p)) return;
    pid_t a = fork(); if (!a) { close(p[1]); char x; if (read(p[0], &x, 1) < 0) _exit(1); _exit(0); }
    char path[64]; snprintf(path, sizeof path, "/proc/%d/ns/pid", a); int fd = open(path, O_RDONLY); R("open_child_ns", fd >= 0);
    R("setns_child", setns(fd, CLONE_NEWPID)); pid_t b = fork(); if (!b) { printf("joined pid=%d ppid=%d\n", getpid(), getppid()); _exit(0); }
    R("joined_fork_ret>1", b > 1); st(b); R("setns_back", setns(me, CLONE_NEWPID)); close(p[1]); st(a);
}
static void c_wait(void) {
    pid_t c = fork(); if (!c) _exit(3); siginfo_t si; memset(&si, 0, sizeof si);
    R("waitid", waitid(P_PID, c, &si, WEXITED)); R("waitid.pid_match", si.si_pid == c); R("waitid.status", si.si_status);
    R("wait_gone", waitpid(c, NULL, 0)); R("kill_gone", kill(c, 0)); R("kill_nopid", kill(30000, 0)); R("getpgid_nopid", getpgid(30000));
    int fd = syscall(SYS_pidfd_open, 1, 0); R("pidfd_open1", fd >= 0); R("pidfd_kill1", syscall(SYS_pidfd_send_signal, fd, SIGKILL, 0, 0));
}
int main(int argc, char **argv) {
    if (argc > 1) { R("exec.pid", getpid()); R("exec.killTERM", kill(1, SIGTERM)); R("exec.raise", raise(SIGUSR2)); puts("exec survived"); return 0; }
    R("getpid", getpid()); R("getppid", getppid()); R("gettid", syscall(SYS_gettid)); R("getpgid1", getpgid(1) >= 0);
    int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGUSR1, SIGKILL, SIGSTOP, SIGTSTP, SIGALRM, SIGPIPE, SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE, 34 };
    for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++) { char n[32]; snprintf(n, sizeof n, "self.kill%d", sigs[i]); R(n, kill(1, sigs[i])); }
    R("raise", raise(SIGTERM)); alarm(1); sleep(2); puts("alive after alarm"); fflush(stdout);
    child("c_kill1", c_kill1);
    child("c_grp", c_grp);
    child("c_all", c_all);
    R("clone_parent", clone(ret0, stk + sizeof stk, CLONE_PARENT | SIGCHLD, 0));
    R("clone_newpid_parent", clone(ret0, stk + sizeof stk, CLONE_PARENT | CLONE_NEWPID | SIGCHLD, 0));
    child("c_orph", c_orph); R("wait_orphan", wait(NULL) > 1);
    child("c_newns", c_newns); child("c_reboot", c_reboot); child("c_zap", c_zap);
    signal(SIGUSR1, h); R("handled", kill(1, SIGUSR1));
    int v = -1; R("set_subreaper0", prctl(PR_SET_CHILD_SUBREAPER, 0)); prctl(PR_GET_CHILD_SUBREAPER, &v); R("get_subreaper", v);
    wr("/proc/sys/kernel/ns_last_pid", "500"); pid_t c = fork(); if (!c) _exit(0); R("after_last_pid", c); st(c);
    R("wait_none", wait(NULL));
    ln("/proc/self"); ln("/proc/1/ns/pid"); status_lines("/proc/self/status"); status_lines("/proc/1/status"); R("proc_hostpid_hidden", access("/proc/30000", F_OK));
    pthread_t t; pthread_create(&t, NULL, thr, NULL); pthread_join(t, NULL);
    child("c_setns", c_setns); child("c_wait", c_wait);
    fflush(stdout); execl("/proc/self/exe", "d", "x", NULL); R("execl", -1);
    return 0;
}
