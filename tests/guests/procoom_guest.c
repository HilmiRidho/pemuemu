/* The fake /proc files for hosts that hide them (served here with PEMU_FAKE_PROC=1): the inotify / fanotify limits of fs/notify/ and /proc/<pid>/oom_score_adj, oom_adj, oom_score. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    if (!bad) puts("procoom: ok");
    return bad;
}
