/* pid1_guest.c - what systemd as PID 1 needs of the kernel, in an image rootfs: the reopen of an O_PATH descriptor through /proc/self/fd, a FIFO of the image, epoll on
 * /proc/self/mountinfo, execve of /proc/self/fd/N, the file system type of a tmpfs, a mount that is listed, a cgroup2 of the guest's own (PEMU_FAKE_CGROUP=1).
 * Prints "name: ok" or "name: FAIL ..." per check. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
static void ok(const char *n, int c, int e) { if (c) printf("%s: ok\n", n); else printf("%s: FAIL (errno %d)\n", n, e); }
static int has(const char *file, const char *needle) { FILE *f = fopen(file, "r"); char l[512]; int r = 0; if (!f) return 0; while (fgets(l, sizeof l, f)) if (strstr(l, needle)) r = 1; fclose(f); return r; }
int main(void) {
    char p[64], b[16]; struct statfs sf; struct stat st;
    int o = open("/etc/hostname", O_PATH | O_CLOEXEC); snprintf(p, sizeof p, "/proc/self/fd/%d", o);
    int f = open(p, O_RDONLY | O_CLOEXEC); ok("reopen an O_PATH fd through /proc/self/fd, and read it", f >= 0 && read(f, b, sizeof b) >= 0, errno);
    unlink("/run/ff"); mkfifo("/run/ff", 0600);
    int ff = open("/run/ff", O_RDWR | O_CLOEXEC | O_NONBLOCK); ok("open a FIFO of the image O_RDWR|O_NONBLOCK", ff >= 0, errno);
    int w = open("/run/ff", O_WRONLY | O_NONBLOCK); ok("a FIFO with a reader opens for writing", w >= 0, errno); close(w); close(ff);
    errno = 0; w = open("/run/ff", O_WRONLY | O_NONBLOCK); ok("a FIFO without a reader: ENXIO", w < 0 && errno == ENXIO, errno);
    int ep = epoll_create1(EPOLL_CLOEXEC); struct epoll_event ev = { EPOLLPRI | EPOLLERR, { 0 } };
    int mi = open("/proc/self/mountinfo", O_RDONLY); ok("epoll_ctl ADD /proc/self/mountinfo", epoll_ctl(ep, EPOLL_CTL_ADD, mi, &ev) == 0, errno);
    ok("epoll_ctl DEL it", epoll_ctl(ep, EPOLL_CTL_DEL, mi, NULL) == 0, errno);
    errno = 0; int rf = open("/etc/hostname", O_RDONLY); ok("a regular file is still EPERM for epoll", epoll_ctl(ep, EPOLL_CTL_ADD, rf, &ev) < 0 && errno == EPERM, errno);
    pid_t c = fork(); if (c == 0) { char *av[] = { "true", NULL }, *ev2[] = { NULL }; int t = open("/usr/bin/true", O_PATH | O_CLOEXEC); char q[64]; snprintf(q, sizeof q, "/proc/self/fd/%d", t); execve(q, av, ev2); _exit(99); }
    int s; waitpid(c, &s, 0); ok("execve(/proc/self/fd/N) of a file of the image", WIFEXITED(s) && WEXITSTATUS(s) == 0, 0);
    mkdir("/mnt/t", 0755); ok("mount tmpfs", mount("tmpfs", "/mnt/t", "tmpfs", 0, "") == 0, errno);
    ok("statfs of a tmpfs says TMPFS_MAGIC", statfs("/mnt/t", &sf) == 0 && sf.f_type == 0x01021994, errno);
    mkdir("/dev/hugepages", 0755); ok("mount hugetlbfs", mount("hugetlbfs", "/dev/hugepages", "hugetlbfs", 0, "") == 0, errno);
    ok("the hugetlbfs mount is in mountinfo", has("/proc/self/mountinfo", " /dev/hugepages "), 0);
    ok("/proc/self/cgroup is the root of the guest's namespace", has("/proc/self/cgroup", "0::/"), 0);
    ok("/sys/fs/cgroup is cgroup2", statfs("/sys/fs/cgroup", &sf) == 0 && sf.f_type == 0x63677270, errno);
    ok("mkdir a cgroup", mkdir("/sys/fs/cgroup/init.scope", 0755) == 0, errno);
    ok("it has cgroup.procs and cgroup.events", stat("/sys/fs/cgroup/init.scope/cgroup.procs", &st) == 0 && has("/sys/fs/cgroup/init.scope/cgroup.events", "populated 0"), errno);
    ok("cgroup.stat.local, cpu.stat with nice_usec, cpu.stat.local", has("/sys/fs/cgroup/init.scope/cgroup.stat.local", "frozen_usec 0") && has("/sys/fs/cgroup/init.scope/cpu.stat", "nice_usec 0") && stat("/sys/fs/cgroup/cpu.stat.local", &st) == 0, errno);
    int cp = open("/sys/fs/cgroup/init.scope/cgroup.procs", O_WRONLY); ok("a process is moved into it (write to cgroup.procs)", cp >= 0 && write(cp, "0\n", 2) == 2, errno);
    {   /* what systemd's executor (posix_spawn_wrapper) does for every unit: clone3 with CLONE_INTO_CGROUP | CLONE_PIDFD, the cgroup being an fd of the unit's directory */
        struct { unsigned long long flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup; } ca;
        int cg = open("/sys/fs/cgroup/init.scope", O_RDONLY | O_DIRECTORY | O_CLOEXEC), pfd = -1, rf = open("/etc/hostname", O_RDONLY | O_CLOEXEC); long r; int ws = 0;
        memset(&ca, 0, sizeof ca); ca.flags = 0x1000ULL | (1ULL << 33); ca.pidfd = (unsigned long long) (unsigned long) &pfd; ca.exit_signal = SIGCHLD; ca.cgroup = (unsigned long long) cg;
        r = syscall(SYS_clone3, &ca, sizeof ca, 0);
        if (r == 0) _exit(7);
        ok("clone3 CLONE_INTO_CGROUP | CLONE_PIDFD with the fd of a cgroup", r > 0 && pfd >= 0, errno);
        ok("the child ran and exited", r > 0 && waitpid((pid_t) r, &ws, 0) == r && WIFEXITED(ws) && WEXITSTATUS(ws) == 7, errno);
        if (pfd >= 0) close(pfd);
        ca.cgroup = (unsigned long long) rf; errno = 0; ok("CLONE_INTO_CGROUP with a file is EBADF", syscall(SYS_clone3, &ca, sizeof ca, 0) < 0 && errno == EBADF, errno);
        ca.cgroup = 0x80000000ULL; errno = 0; ok("CLONE_INTO_CGROUP with a cgroup above INT_MAX is EINVAL", syscall(SYS_clone3, &ca, sizeof ca, 0) < 0 && errno == EINVAL, errno);
        ca.cgroup = (unsigned long long) cg; errno = 0; ok("CLONE_INTO_CGROUP with a struct below CLONE_ARGS_SIZE_VER2 is EINVAL", syscall(SYS_clone3, &ca, 80, 0) < 0 && errno == EINVAL, errno);
        close(cg); close(rf);
    }
    mkdir("/sys/fs/cgroup/init.scope/c", 0755); errno = 0; ok("rmdir of a cgroup with a child is EBUSY", rmdir("/sys/fs/cgroup/init.scope") < 0 && errno == EBUSY, errno);
    ok("rmdir the child, then the cgroup", rmdir("/sys/fs/cgroup/init.scope/c") == 0 && rmdir("/sys/fs/cgroup/init.scope") == 0, errno);
    return 0;
}
