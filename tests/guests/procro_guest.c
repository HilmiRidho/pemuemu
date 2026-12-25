/* procro_guest.c - a /proc file that pemu serves itself is read-only like the kernel's: F_GETFL says O_RDONLY, write is EBADF, open takes the lowest fd. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
int main(void) {
    static const char *f[] = { "/proc/self/stat", "/proc/self/status", "/proc/1/stat", "/proc/1/cmdline", "/proc/self/cmdline", "/proc/self/auxv", "/proc/self/maps",
        "/proc/self/smaps", "/proc/loadavg", "/proc/self/mountinfo", "/proc/self/mounts", "/proc/cpuinfo", "/proc/sys/kernel/pid_max", "/proc/self/task/1/status" };
    int bad = 0;
    for (unsigned i = 0; i < sizeof f / sizeof *f; i++) {
        int want = open("/dev/null", O_RDONLY); close(want);
        int fd = open(f[i], O_RDONLY); char c;
        if (fd < 0) { printf("FAIL %s: open %d\n", f[i], errno); bad = 1; continue; }
        if (fd != want || (fcntl(fd, F_GETFL) & O_ACCMODE) != O_RDONLY || write(fd, "x", 1) != -1 || errno != EBADF || read(fd, &c, 1) < 0) { printf("FAIL %s\n", f[i]); bad = 1; }
        close(fd);
    }
    if (!bad) puts("procro: ok");
    return bad;
}
