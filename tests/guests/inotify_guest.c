/* Guest of tests/integration/inotify.sh: inotify on an image rootfs.  Static, glibc.  SPDX-License-Identifier: Apache-2.0
 * usage: inotify_guest local        one process: watches and changes, every event is checked
 *        inotify_guest fork         the changes are made by a child process (an emitter is not the watcher: apt and the desktop)
 *        inotify_guest watch DIR N  print the first N events of DIR as "<flags> <name>" lines (the second session of the test makes the changes)
 *        inotify_guest change DIR   make a file in DIR, rename it, change its mode, write to it, remove it
 *        inotify_guest burst        a burst of 200 files must not lose the end of it (the socket queue is short) */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <sys/inotify.h>
#include <sys/epoll.h>
#include <sys/syscall.h>

#ifndef IN_OPEN_EXEC
#define IN_OPEN_EXEC 0x00001000        /* older glibc headers lack it */
#endif

static int bad;
#define CHECK(c) do { if (c) printf("ok   %s\n", #c); else { bad++; printf("FAIL %s (errno %d: %s)\n", #c, errno, strerror(errno)); } } while (0)

struct ev { int wd; uint32_t mask, cookie; char name[256]; };
/* next event, waiting up to ms; 1 = got one, 0 = none */
static int next_event(int fd, struct ev *e, int ms) {
    struct pollfd p = { fd, POLLIN, 0 };
    if (poll(&p, 1, ms) <= 0) return 0;
    char buf[sizeof(struct inotify_event) + 256];
    ssize_t n = read(fd, buf, sizeof buf);
    if (n < (ssize_t) sizeof(struct inotify_event)) return 0;
    struct inotify_event *ie = (struct inotify_event *) buf;
    e->wd = ie->wd; e->mask = ie->mask; e->cookie = ie->cookie; snprintf(e->name, sizeof e->name, "%s", ie->len ? ie->name : "");
    return 1;
}
/* the next event must have this mask and name */
static int expect(int fd, uint32_t mask, const char *name, int wd) {
    struct ev e; int ok = next_event(fd, &e, 3000);
    int good = ok && e.mask == mask && !strcmp(e.name, name) && (wd < 0 || e.wd == wd);
    if (!good) printf("     wanted mask %#x name '%s' wd %d, got %s mask %#x name '%s' wd %d\n", mask, name, wd, ok ? "event" : "nothing", ok ? e.mask : 0, ok ? e.name : "", ok ? e.wd : 0);
    return good;
}
#define EXPECT(fd, m, n, wd) CHECK(expect(fd, m, n, wd))
static void drain(int fd) { struct ev e; while (next_event(fd, &e, 50)) ; }
static void touch(const char *p) { int f = open(p, O_WRONLY | O_CREAT, 0644); if (f >= 0) close(f); }

static void do_local(void) {
    CHECK(mkdir("/w", 0755) == 0);
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC); CHECK(fd >= 0);
    int wd = inotify_add_watch(fd, "/w", IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_DELETE_SELF);
    CHECK(wd > 0);
    CHECK(inotify_add_watch(fd, "/w", IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_DELETE_SELF) == wd);    /* the same object: the same wd */
    CHECK(inotify_add_watch(fd, "/nonexistent", IN_CREATE) < 0 && errno == ENOENT);
    CHECK(inotify_add_watch(fd, "/w", 0) < 0 && errno == EINVAL);
    CHECK(inotify_add_watch(fd, "/w", IN_CREATE | IN_MASK_CREATE) < 0 && errno == EEXIST);
    { int f2 = open("/w/file", O_WRONLY | O_CREAT | O_EXCL, 0600); (void) f2; CHECK(f2 >= 0);
      EXPECT(fd, IN_CREATE, "file", wd);
      CHECK(write(f2, "hello", 5) == 5);
      EXPECT(fd, IN_MODIFY, "file", wd);
      CHECK(close(f2) == 0);
      EXPECT(fd, IN_CLOSE_WRITE, "file", wd); }
    CHECK(chmod("/w/file", 0644) == 0);
    EXPECT(fd, IN_ATTRIB, "file", wd);
    CHECK(rename("/w/file", "/w/renamed") == 0);
    { struct ev a, b; CHECK(next_event(fd, &a, 3000) && next_event(fd, &b, 3000));
      CHECK(a.mask == IN_MOVED_FROM && !strcmp(a.name, "file") && b.mask == IN_MOVED_TO && !strcmp(b.name, "renamed") && a.cookie == b.cookie && a.cookie != 0); }
    CHECK(mkdir("/w/sub", 0755) == 0);
    EXPECT(fd, IN_CREATE | IN_ISDIR, "sub", wd);
    CHECK(symlink("renamed", "/w/lnk") == 0);
    EXPECT(fd, IN_CREATE, "lnk", wd);
    CHECK(link("/w/renamed", "/w/hard") == 0);
    EXPECT(fd, IN_CREATE, "hard", wd);
    CHECK(unlink("/w/lnk") == 0);
    EXPECT(fd, IN_DELETE, "lnk", wd);
    CHECK(rmdir("/w/sub") == 0);
    EXPECT(fd, IN_DELETE | IN_ISDIR, "sub", wd);
    drain(fd);
    /* dpkg: write NAME.dpkg-new, rename it over NAME: this is how a package puts a .desktop file into /usr/share/applications */
    { int f = open("/w/app.desktop.dpkg-new", O_WRONLY | O_CREAT, 0644); CHECK(f >= 0); CHECK(write(f, "x", 1) == 1); close(f); }
    drain(fd);
    CHECK(rename("/w/app.desktop.dpkg-new", "/w/app.desktop") == 0);
    { struct ev a, b; CHECK(next_event(fd, &a, 3000) && next_event(fd, &b, 3000) && a.mask == IN_MOVED_FROM && b.mask == IN_MOVED_TO && !strcmp(b.name, "app.desktop")); }
    /* a watch of a file: events about the file itself, no name */
    int fw = inotify_add_watch(fd, "/w/renamed", IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF);
    CHECK(fw > 0 && fw != wd);
    drain(fd);
    { int f = open("/w/renamed", O_WRONLY | O_APPEND); CHECK(f >= 0); CHECK(write(f, "!", 1) == 1); close(f); }
    { struct ev e; int seen = 0; while (next_event(fd, &e, 500)) if (e.wd == fw && e.mask == IN_MODIFY && !e.name[0]) seen = 1; CHECK(seen); }
    CHECK(inotify_rm_watch(fd, fw) == 0);
    EXPECT(fd, IN_IGNORED, "", fw);
    CHECK(inotify_rm_watch(fd, fw) < 0 && errno == EINVAL);
    /* epoll, FIONREAD: what a main loop uses */
    { int ep = epoll_create1(0); struct epoll_event ee = { EPOLLIN, { .fd = fd } }; CHECK(ep >= 0 && epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ee) == 0);
      drain(fd); struct epoll_event out; CHECK(epoll_wait(ep, &out, 1, 100) == 0);
      touch("/w/epoll");
      CHECK(epoll_wait(ep, &out, 1, 3000) == 1); int n = 0; CHECK(ioctl(fd, FIONREAD, &n) == 0 && n > 0); close(ep); }
    /* IN_ONESHOT: one event, then the watch is gone */
    drain(fd);
    { int o = inotify_add_watch(fd, "/w/sub2-none", IN_CREATE); (void) o; }
    CHECK(mkdir("/w/one", 0755) == 0);
    drain(fd);
    { int ow = inotify_add_watch(fd, "/w/one", IN_CREATE | IN_ONESHOT); CHECK(ow > 0);
      touch("/w/one/a"); touch("/w/one/b");
      EXPECT(fd, IN_CREATE, "a", ow); EXPECT(fd, IN_IGNORED, "", ow);
      struct ev e; CHECK(!next_event(fd, &e, 300)); }
    /* the watched directory is removed: IN_DELETE_SELF then IN_IGNORED */
    CHECK(mkdir("/w/gone", 0755) == 0);
    { drain(fd); int gw = inotify_add_watch(fd, "/w/gone", IN_DELETE_SELF | IN_ONLYDIR); CHECK(gw > 0);
      CHECK(inotify_add_watch(fd, "/w/renamed", IN_CREATE | IN_ONLYDIR) < 0 && errno == ENOTDIR);
      CHECK(rmdir("/w/gone") == 0);
      EXPECT(fd, IN_DELETE_SELF | IN_ISDIR, "", gw); EXPECT(fd, IN_IGNORED, "", gw); }
    /* a host path cannot be watched on this instance; an unrelated socket is not an instance */
    CHECK(inotify_add_watch(fd, "/proc/self", IN_CREATE) < 0);
    CHECK(inotify_add_watch(0, "/w", IN_CREATE) < 0);
    /* the reading end is a plain descriptor: a blocking instance blocks, a non-blocking one answers EAGAIN */
    { char b[512]; drain(fd); CHECK(read(fd, b, sizeof b) < 0 && errno == EAGAIN); }
    close(fd);
    /* IN_OPEN, IN_ACCESS, IN_CLOSE_NOWRITE: a file opened, read and closed; a directory opened, listed and closed; O_PATH sends nothing */
    CHECK(mkdir("/acc", 0755) == 0);
    { int wf = open("/acc/f", O_WRONLY | O_CREAT, 0644); CHECK(wf >= 0 && write(wf, "hello", 5) == 5); close(wf); }
    { int a = inotify_init1(IN_NONBLOCK | IN_CLOEXEC); CHECK(a >= 0);
      int aw = inotify_add_watch(a, "/acc", IN_OPEN | IN_ACCESS | IN_CLOSE_NOWRITE | IN_CLOSE_WRITE); CHECK(aw > 0);
      int rf = open("/acc/f", O_RDONLY); char c[8]; CHECK(rf >= 0 && read(rf, c, 5) == 5); close(rf);
      EXPECT(a, IN_OPEN, "f", aw); EXPECT(a, IN_ACCESS, "f", aw); EXPECT(a, IN_CLOSE_NOWRITE, "f", aw);
      int wf = open("/acc/f", O_WRONLY); CHECK(wf >= 0); close(wf);
      EXPECT(a, IN_OPEN, "f", aw); EXPECT(a, IN_CLOSE_WRITE, "f", aw);
      int pf = open("/acc/f", O_PATH); CHECK(pf >= 0); close(pf);
      { struct ev e; CHECK(!next_event(a, &e, 300)); }
      int df = open("/acc", O_RDONLY | O_DIRECTORY); char db[1024]; CHECK(df >= 0 && syscall(SYS_getdents64, df, db, sizeof db) > 0); close(df);
      EXPECT(a, IN_OPEN | IN_ISDIR, "", aw); EXPECT(a, IN_ACCESS | IN_ISDIR, "", aw); EXPECT(a, IN_CLOSE_NOWRITE | IN_ISDIR, "", aw);
      close(a); }
    /* IN_OPEN_EXEC: execve of a file of the image (the kernel sends it instead of IN_OPEN) */
    { int x = inotify_init1(IN_NONBLOCK | IN_CLOEXEC); CHECK(x >= 0);
      int xw = inotify_add_watch(x, "/bin", IN_OPEN_EXEC); CHECK(xw > 0);
      pid_t c = fork();
      if (c == 0) { char *av[] = { "inotify_guest", "noop", NULL }; execv("/bin/inotify_guest", av); _exit(127); }
      int st = 0; CHECK(c > 0 && waitpid(c, &st, 0) == c && WIFEXITED(st) && WEXITSTATUS(st) == 0);
      EXPECT(x, IN_OPEN_EXEC, "inotify_guest", xw);
      close(x); }
}

static void do_fork(void) {
    CHECK(mkdir("/applications", 0755) == 0);
    int fd = inotify_init1(IN_CLOEXEC); CHECK(fd >= 0);                       /* blocking */
    int wd = inotify_add_watch(fd, "/applications", IN_CREATE | IN_MOVED_TO | IN_DELETE);
    CHECK(wd > 0);
    pid_t c = fork();
    if (c == 0) {                                                             /* "apt install": a file, written under another name, then moved into place */
        usleep(200000);
        int f = open("/applications/new.desktop.tmp", O_WRONLY | O_CREAT, 0644); write(f, "[Desktop Entry]\n", 16); close(f);
        rename("/applications/new.desktop.tmp", "/applications/new.desktop");
        unlink("/applications/new.desktop");
        _exit(0);
    }
    EXPECT(fd, IN_CREATE, "new.desktop.tmp", wd);
    EXPECT(fd, IN_MOVED_TO, "new.desktop", wd);
    EXPECT(fd, IN_DELETE, "new.desktop", wd);
    int st; waitpid(c, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    /* a dead watcher must not hurt the emitters: close the instance, change the directory, everything still works */
    close(fd);
    touch("/applications/after-close");
    CHECK(unlink("/applications/after-close") == 0);
    /* the trash: a file is moved into Trash/files and its .trashinfo is written */
    CHECK(mkdir("/trash", 0755) == 0 && mkdir("/trash/files", 0755) == 0 && mkdir("/trash/info", 0755) == 0);
    touch("/doc.txt");
    int t = inotify_init1(0); int w1 = inotify_add_watch(t, "/trash/files", IN_CREATE | IN_MOVED_TO | IN_DELETE), w2 = inotify_add_watch(t, "/trash/info", IN_CREATE | IN_MOVED_TO | IN_DELETE | IN_CLOSE_WRITE);
    CHECK(w1 > 0 && w2 > 0 && w1 != w2);
    CHECK(rename("/doc.txt", "/trash/files/doc.txt") == 0);
    EXPECT(t, IN_MOVED_TO, "doc.txt", w1);
    { int f = open("/trash/info/doc.txt.trashinfo", O_WRONLY | O_CREAT, 0600); CHECK(f >= 0); write(f, "[Trash Info]\n", 13); close(f); }
    EXPECT(t, IN_CREATE, "doc.txt.trashinfo", w2);
    EXPECT(t, IN_CLOSE_WRITE, "doc.txt.trashinfo", w2);
    CHECK(unlink("/trash/files/doc.txt") == 0);                               /* "empty trash" */
    EXPECT(t, IN_DELETE, "doc.txt", w1);
}

static void do_watch(const char *dir, int n) {
    int fd = inotify_init1(0);
    int wd = inotify_add_watch(fd, dir, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_MODIFY | IN_CLOSE_WRITE);
    if (fd < 0 || wd < 0) { printf("watch failed: %s\n", strerror(errno)); exit(1); }
    printf("watching\n"); fflush(stdout);
    struct ev e;
    for (int i = 0; i < n; i++) {
        if (!next_event(fd, &e, 15000)) { printf("timeout\n"); exit(1); }
        printf("%#x %s\n", e.mask, e.name); fflush(stdout);
    }
}
static void do_change(const char *dir) {
    char a[300], b[300];
    snprintf(a, sizeof a, "%s/one", dir); snprintf(b, sizeof b, "%s/two", dir);
    int f = open(a, O_WRONLY | O_CREAT, 0644); write(f, "x", 1); close(f);
    rename(a, b); chmod(b, 0600); unlink(b);
}
static void do_burst(void) {
    CHECK(mkdir("/burst", 0755) == 0);
    int fd = inotify_init1(0); int wd = inotify_add_watch(fd, "/burst", IN_CREATE | IN_DELETE); CHECK(wd > 0);
    pid_t c = fork();
    if (c == 0) {                                                             /* faster than the reader: the queue of the socket is short */
        char p[64];
        for (int i = 0; i < 200; i++) { snprintf(p, sizeof p, "/burst/f%03d", i); touch(p); }
        for (int i = 0; i < 200; i++) { snprintf(p, sizeof p, "/burst/f%03d", i); unlink(p); }
        _exit(0);
    }
    usleep(300000);                                                           /* the reader is slow to start: the queue fills at once */
    int creates = 0, deletes = 0, overflow = 0; struct ev e;
    while (next_event(fd, &e, 3000)) { if (e.mask == IN_CREATE) creates++; else if (e.mask == IN_DELETE) deletes++; else if (e.mask & IN_Q_OVERFLOW) overflow++; if (deletes == 200) break; }
    int st; waitpid(c, &st, 0);
    printf("creates %d deletes %d overflow %d\n", creates, deletes, overflow);
    CHECK(deletes == 200 || overflow > 0);                                    /* all of it, or an honest IN_Q_OVERFLOW; never silence */
    CHECK(deletes + overflow > 0 && creates > 0);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: inotify_guest local|fork|watch DIR N|change DIR|burst\n"); return 2; }
    if (!strcmp(argv[1], "local")) do_local();
    else if (!strcmp(argv[1], "fork")) do_fork();
    else if (!strcmp(argv[1], "watch") && argc >= 4) { do_watch(argv[2], atoi(argv[3])); return 0; }
    else if (!strcmp(argv[1], "change") && argc >= 3) { do_change(argv[2]); return 0; }
    else if (!strcmp(argv[1], "burst")) do_burst();
    else if (!strcmp(argv[1], "noop")) return 0;                                  /* what the IN_OPEN_EXEC check runs */
    else return 2;
    printf(bad ? "inotify_guest: %d FAILED\n" : "inotify_guest: all ok\n", bad);
    return bad ? 1 : 0;
}
