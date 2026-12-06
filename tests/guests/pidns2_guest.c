/* PID namespaces, the parts that need a parent of the initial namespace: clone, execve, setns, killing init, reboot. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/reboot.h>

#define CHECK(name, c) do { if (c) printf("ok %s\n", name); else printf("FAIL %s (line %d, errno %s)\n", name, __LINE__, strerror(errno)); } while (0)
static int code(pid_t p) { int st; if (waitpid(p, &st, 0) != p) return -1; return WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st); }
static pid_t newns(void) { return (pid_t) syscall(SYS_clone, (unsigned long) (CLONE_NEWPID | SIGCHLD), 0, 0, 0, 0); }

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1 && !strcmp(argv[1], "after-exec")) {      /* init, exec'd: still pid 1, and its children are numbered */
        pid_t c = fork(); if (c == 0) _exit(getppid() == 1 ? 0 : 1);
        return getpid() == 1 && c > 1 && c < 300 && code(c) == 0 ? 11 : 12;
    }
    pid_t c = newns();
    if (c == 0) { execl("/proc/self/exe", argv[0], "after-exec", (char*) NULL); _exit(99); }
    CHECK("execve keeps the namespace", c > 0 && code(c) == 11);

    int up[2], hold[2]; if (pipe(up) || pipe(hold)) return 1;
    c = newns();
    if (c == 0) {
        close(up[0]); close(hold[0]);
        if (fork() == 0) { pause(); _exit(0); }            /* keeps hold[1] open */
        if (write(up[1], "r", 1) != 1) _exit(1);
        close(hold[1]); pause(); _exit(0);
    }
    close(up[1]); close(hold[1]); char b; if (read(up[0], &b, 1) != 1) return 1;
    CHECK("SIGTERM from outside does not reach an init without handler", kill(c, SIGTERM) == 0 && (usleep(100000), waitpid(c, NULL, WNOHANG) == 0));

    /* setns: join through /proc/<pid>/ns/pid */
    char path[64], a[64], mine[64]; snprintf(path, sizeof path, "/proc/%d/ns/pid", c);
    ssize_t n = readlink(path, a, 63); a[n > 0 ? n : 0] = 0; n = readlink("/proc/self/ns/pid", mine, 63); mine[n > 0 ? n : 0] = 0;
    CHECK("namespace links differ", !strncmp(a, "pid:[", 5) && strcmp(a, mine));
    pid_t j = fork();
    if (j == 0) {
        int fd = open(path, O_RDONLY);
        if (fd < 0 || setns(fd, CLONE_NEWPID)) _exit(1);
        pid_t k = fork(); if (k == 0) _exit(getpid() > 1 && getpid() < 300 && getppid() == 0 ? 0 : 2);
        _exit(k > 0 ? code(k) : 3);
    }
    CHECK("setns into a child namespace", code(j) == 0);

    CHECK("SIGKILL of init from outside", kill(c, SIGKILL) == 0 && code(c) == 1000 + SIGKILL);
    CHECK("... takes the whole namespace with it", read(hold[0], &b, 1) == 0);
    close(up[0]); close(hold[0]);

    c = newns();
    if (c == 0) { if (fork() == 0) { reboot(RB_POWER_OFF); _exit(1); } pause(); _exit(0); }
    CHECK("reboot(2) inside ends init with SIGINT", code(c) == 1000 + SIGINT);

    for (int i = 0; i < 300; i++) { c = newns(); if (c == 0) _exit(0); if (c < 0 || code(c) != 0) { CHECK("many namespaces in a row", 0); return 0; } }
    CHECK("many namespaces in a row", 1);
    return 0;
}
