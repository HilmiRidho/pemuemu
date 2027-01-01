/* A tmpfs, execve (the host pid stays the same), then another tmpfs: the second mount must not fail with EEXIST.
 * systemd reported "Failed to mount tmpfs (type tmpfs) on /dev/shm ...: File exists". */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc, char **argv) {
    (void) argv;
    if (argc < 2) {
        mkdir("/mnt", 0755); mkdir("/mnt/a", 0755);
        if (mount("tmpfs", "/mnt/a", "tmpfs", 0, "mode=0755")) { printf("first mount: %s\n", strerror(errno)); return 1; }
        execl("/proc/self/exe", "g", "again", (char*) 0);
        printf("execve: %s\n", strerror(errno)); return 1;
    }
    mkdir("/dev/shm", 01777);
    int fd = open("/dev/shm", O_PATH | O_NOFOLLOW | O_CLOEXEC); char p[64]; snprintf(p, sizeof p, "/proc/self/fd/%d", fd);   /* as systemd does */
    if (mount("tmpfs", p, "tmpfs", MS_NOSUID | MS_NODEV | MS_STRICTATIME, "mode=01777")) { printf("/dev/shm: %s\n", strerror(errno)); return 1; }
    puts("ok");
    return 0;
}
