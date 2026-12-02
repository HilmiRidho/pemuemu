/* guest for tests/integration/groups.sh: supplementary groups under a fake root (setgroups / getgroups, fork, execve, file permissions of an image rootfs)  SPDX-License-Identifier: Apache-2.0
 *   groups_guest                  setgroups({100,200}), print getgroups, in a fork child and after execve ("exec"), then drop to uid 1000: setgroups must fail with EPERM
 *   groups_guest read FILE [GID]  setgroups({GID}) (none without GID), drop to uid 1000 / gid 1000, open FILE for reading */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <sys/wait.h>
static void show(const char *who) {
    gid_t g[8]; int n = getgroups(0, NULL), m = n > 0 && n <= 8 ? getgroups(8, g) : -1;
    printf("%s: n=%d", who, n); for (int i = 0; i < m; i++) printf(" %d", (int) g[i]);
    errno = 0; if (n >= 1 && getgroups(n - 1, g) != -1) printf(" (short buffer accepted)"); else if (n >= 1 && errno != EINVAL) printf(" (short buffer: %d)", errno);
    putchar('\n'); fflush(stdout);
}
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "exec")) { show("exec"); return 0; }
    if (argc > 2 && !strcmp(argv[1], "read")) {
        gid_t g = argc > 3 ? (gid_t) atoi(argv[3]) : 0;
        if (setgroups(argc > 3 ? 1 : 0, &g)) { perror("setgroups"); return 1; }
        if (setgid(1000) || setuid(1000)) { perror("drop"); return 1; }
        int fd = open(argv[2], O_RDONLY); printf("read: %s\n", fd >= 0 ? "ok" : strerror(errno)); return 0;
    }
    gid_t l[2] = { 100, 200 };
    if (setgroups(2, l)) { perror("setgroups"); return 1; }
    show("parent");
    pid_t p = fork(); if (p == 0) { show("child"); _exit(0); } waitpid(p, NULL, 0);
    p = fork(); if (p == 0) { execl("/proc/self/exe", argv[0], "exec", (char *) NULL); perror("exec"); _exit(1); } waitpid(p, NULL, 0);
    if (setuid(1000)) { perror("setuid"); return 1; }
    errno = 0; int r = setgroups(0, NULL); printf("unprivileged setgroups: %s\n", r == -1 ? strerror(errno) : "accepted"); show("after");
    return 0;
}
