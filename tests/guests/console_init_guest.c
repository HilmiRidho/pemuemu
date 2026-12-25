/* What a getty under systemd needs from /dev/console when the guest command is an init (tests/integration/console_init.sh). */
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static int bad;
static void ok(int c, const char *what) { printf("%s %s\n", c ? "ok  " : "FAIL", what); bad |= !c; }
int main(void) {
    pid_t p = fork();
    if (p == 0) {
        setsid();
        int fd = open("/dev/console", O_RDWR | O_NOCTTY);
        ok(fd >= 0 && isatty(fd), "/dev/console is a terminal");
        int in = inotify_init1(IN_CLOEXEC);
        ok(inotify_add_watch(in, "/dev/console", IN_CLOSE) >= 0, "inotify watch on /dev/console");
        ok(ioctl(fd, TIOCSCTTY, 0) == 0, "TIOCSCTTY: it becomes the controlling terminal");
        ok(tcsetpgrp(fd, getpgrp()) == 0, "job control");
        struct { struct file_handle h; unsigned char pad[128]; } fh;
        int mnt, d = open("/etc", O_PATH | O_DIRECTORY);
        fh.h.handle_bytes = 128; int a = name_to_handle_at(d, "", &fh.h, &mnt, AT_EMPTY_PATH);
        fh.h.handle_bytes = 128; int b = name_to_handle_at(AT_FDCWD, "/etc", &fh.h, &mnt, 0);
        ok(a == b, "name_to_handle_at: the same answer by fd and by name");
        fflush(stdout); _exit(bad);
    }
    int st = 1; waitpid(p, &st, 0);
    /* a holder of the console that exits without close(): IN_CLOSE_WRITE, what systemd waits for before it tries TIOCSCTTY again */
    int in = inotify_init1(IN_CLOEXEC), wd = inotify_add_watch(in, "/dev/console", IN_CLOSE);
    pid_t h = fork();
    if (h == 0) { _exit(open("/dev/console", O_RDWR | O_NOCTTY) < 0); }
    waitpid(h, NULL, 0);
    struct pollfd pf = { in, POLLIN, 0 }; struct inotify_event ev = { 0 };
    ok(wd >= 0 && poll(&pf, 1, 10000) == 1 && read(in, &ev, sizeof ev) == sizeof ev && ev.wd == wd && (ev.mask & IN_CLOSE_WRITE), "IN_CLOSE_WRITE when the holder exits");
    st |= bad;
    if (st == 0) puts("console_init: all ok");
    return st != 0;
}
