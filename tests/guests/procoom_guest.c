/* The fake /proc files for hosts that hide them (served here with PEMU_FAKE_PROC=1): the inotify / fanotify limits of fs/notify/ and /proc/<pid>/oom_score_adj, oom_adj, oom_score. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (errno %d)\n", m, errno); bad = 1; } } while (0)
static long rd(const char *p) { char b[64]; int fd = open(p, O_RDONLY); if (fd < 0) return -1000000 - errno; ssize_t n = read(fd, b, sizeof b - 1); close(fd); if (n <= 0) return -2000000; b[n] = 0; return strtol(b, 0, 10); }
int main(void) {
    long w = rd("/proc/sys/fs/inotify/max_user_watches");
    CHECK(w >= 8192 && w <= 1048576, "max_user_watches is within [8192, 1048576]");
    CHECK(rd("/proc/sys/fs/inotify/max_user_instances") == 128, "max_user_instances is 128");
    CHECK(rd("/proc/sys/fs/inotify/max_queued_events") == 16384, "inotify max_queued_events is 16384");
    CHECK(rd("/proc/sys/fs/fanotify/max_user_groups") == 128, "fanotify max_user_groups is 128");
    CHECK(rd("/proc/sys/fs/fanotify/max_queued_events") == 16384, "fanotify max_queued_events is 16384");
    char p[96]; snprintf(p, sizeof p, "/proc/%d/oom_score_adj", (int) getpid());
    CHECK(rd("/proc/self/oom_score_adj") == 0, "self/oom_score_adj reads 0");
    CHECK(rd(p) == 0, "<pid>/oom_score_adj reads 0");
    CHECK(rd("/proc/self/oom_adj") == 0, "oom_adj reads 0");
    CHECK(rd("/proc/self/oom_score") == 0, "oom_score reads 0");
    int fd = open(p, O_WRONLY); CHECK(fd >= 0, "oom_score_adj can be opened for writing");
    if (fd >= 0) { CHECK(write(fd, "300\n", 4) == 4, "a write to oom_score_adj is accepted"); close(fd); }
    fd = open("/proc/self/oom_adj", O_WRONLY); CHECK(fd >= 0, "oom_adj can be opened for writing"); if (fd >= 0) close(fd);
    fd = open("/proc/self/oom_score", O_WRONLY); CHECK(fd < 0 && errno == EACCES, "oom_score is read-only");
    if (fd >= 0) close(fd);
    snprintf(p, sizeof p, "/proc/self/task/%d/oom_score_adj", (int) getpid());
    CHECK(rd(p) == 0, "task/<tid>/oom_score_adj reads 0");
    {   /* another process, as Chromium does it for a renderer it has just started: stat (base::PathExists), then open and write */
        pid_t k = fork();
        if (k == 0) { pause(); _exit(0); }
        struct stat st; char q[64]; snprintf(q, sizeof q, "/proc/%d/oom_score_adj", (int) k);
        CHECK(stat(q, &st) == 0, "stat of another process's oom_score_adj");
        int f = open(q, O_WRONLY); CHECK(f >= 0, "open of another process's oom_score_adj for writing");
        if (f >= 0) { CHECK(write(f, "300", 3) == 3, "write to another process's oom_score_adj"); close(f); }
        snprintf(q, sizeof q, "/proc/%d/oom_score_adj", (int) k);
        CHECK(access(q, F_OK) == 0, "access(F_OK) of another process's oom_score_adj (Chromium's PathExists)");
        CHECK(access(q, W_OK) == 0, "access(W_OK) of oom_score_adj");
        CHECK(access(q, X_OK) < 0, "oom_score_adj is not executable");
        snprintf(q, sizeof q, "/proc/%d/oom_adj", (int) k); CHECK(access(q, F_OK) == 0, "access(F_OK) of oom_adj");
        snprintf(q, sizeof q, "/proc/%d/oom_score", (int) k); CHECK(access(q, F_OK) == 0 && access(q, W_OK) < 0, "oom_score exists and is read-only");
        CHECK(access("/proc/2147483000/oom_score_adj", F_OK) < 0 && errno == ENOENT, "a process nobody has stays ENOENT");
        CHECK(stat("/proc/2147483000/oom_score_adj", &st) < 0, "stat of a process nobody has fails");
        kill(k, SIGKILL); waitpid(k, 0, 0);
    }
    {   /* /proc/bus/pci/devices: readable, and empty when no PCI device is shown (libpci exits the process when it cannot open it) */
        int f = open("/proc/bus/pci/devices", O_RDONLY); CHECK(f >= 0, "/proc/bus/pci/devices can be opened");
        if (f >= 0) { char b[16]; CHECK(read(f, b, sizeof b) == 0, "/proc/bus/pci/devices is empty"); close(f); }
    }
    if (!bad) puts("procoom: ok");
    return bad;
}
