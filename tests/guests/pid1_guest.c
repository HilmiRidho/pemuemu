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
#include <sys/inotify.h>
#include <time.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
static void ok(const char *n, int c, int e) { if (c) printf("%s: ok\n", n); else printf("%s: FAIL (errno %d)\n", n, e); }
static int has(const char *file, const char *needle) { FILE *f = fopen(file, "r"); char l[512]; int r = 0; if (!f) return 0; while (fgets(l, sizeof l, f)) if (strstr(l, needle)) r = 1; fclose(f); return r; }
/* 0 or the errno of open + write */
static int put(const char *p, const char *v) { int fd = open(p, O_WRONLY | O_TRUNC), e = 0; if (fd < 0) return errno; if (write(fd, v, strlen(v)) != (ssize_t) strlen(v)) e = errno; close(fd); return e; }
int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "w")) return write(1, "7\n", 2) != 2;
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
    { int r = open("/sys/fs/cgroup/cgroup.procs", O_WRONLY); if (write(r, "0\n", 2) != 2) perror("back to the root"); close(r); }
    ok("rmdir the child, then the cgroup", rmdir("/sys/fs/cgroup/init.scope/c") == 0 && rmdir("/sys/fs/cgroup/init.scope") == 0, errno);
    {   /* the ->write of the attribute files (kernel/cgroup/cgroup.c) */
        #define CG "/sys/fs/cgroup/t"
        mkdir(CG, 0755); mkdir(CG "/c", 0755);
        ok("the pressure files", access(CG "/memory.pressure", F_OK) == 0 && access(CG "/irq.pressure", F_OK) == 0 && has(CG "/cgroup.pressure", "1"), errno);
        ok("max.depth takes a number", put(CG "/cgroup.max.depth", " 0x1\n") == 0 && has(CG "/cgroup.max.depth", "1"), errno);
        ok("max.depth: junk is EINVAL, negative is ERANGE", put(CG "/cgroup.max.depth", "x") == EINVAL && put(CG "/cgroup.max.depth", "-1") == ERANGE, errno);
        errno = 0; ok("mkdir below max.depth is EAGAIN", mkdir(CG "/c/d", 0755) < 0 && errno == EAGAIN, errno);
        ok("subtree_control: ENOENT, EINVAL, disable is a no-op", put(CG "/cgroup.subtree_control", "+memory") == ENOENT && put(CG "/cgroup.subtree_control", "+nope") == EINVAL && put(CG "/cgroup.subtree_control", "-memory -cpu") == 0, errno);
        ok("freeze reaches the child", put(CG "/cgroup.freeze", "1") == 0 && has(CG "/cgroup.events", "frozen 1") && has(CG "/c/cgroup.events", "frozen 1") && has(CG "/c/cgroup.freeze", "0"), errno);
        ok("thaw", put(CG "/cgroup.freeze", "0") == 0 && has(CG "/c/cgroup.events", "frozen 0"), errno);
        ok("freeze 2 and kill 0 are ERANGE, kill 1 is taken", put(CG "/cgroup.freeze", "2") == ERANGE && put(CG "/cgroup.kill", "0") == ERANGE && put(CG "/cgroup.kill", "1") == 0, errno);
        ok("a read-only file does not open for writing", put(CG "/cgroup.events", "1") == EACCES, errno);
        ok("cgroup.pressure hides and shows the pressure files", put(CG "/cgroup.pressure", "0") == 0 && access(CG "/io.pressure", F_OK) != 0 && put(CG "/cgroup.pressure", "1") == 0 && access(CG "/io.pressure", F_OK) == 0, errno);
        int pf = open(CG "/memory.pressure", O_RDWR | O_CLOEXEC), pe = epoll_create1(0); struct epoll_event pv = { EPOLLPRI, { 0 } };
        ok("a pressure trigger can be written and polled", pf >= 0 && write(pf, "some 200000 2000000", 20) == 20 && epoll_ctl(pe, EPOLL_CTL_ADD, pf, &pv) == 0, errno);
        close(pf); close(pe);
        int fd = open(CG "/cgroup.max.descendants", O_WRONLY), ws = -1; pid_t k = fork();
        if (k == 0) { char *av[] = { "g", "w", NULL }, *env[] = { NULL }; dup2(fd, 1); close(fd); execve("/bin/g", av, env); _exit(99); }
        waitpid(k, &ws, 0); close(fd);
        ok("a write through an fd inherited across execve", WIFEXITED(ws) && WEXITSTATUS(ws) == 0 && has(CG "/cgroup.max.descendants", "7"), errno);
        ok("remove them", rmdir(CG "/c") == 0 && rmdir(CG) == 0, errno);
    }
    {   /* processes: membership, the freezer, cgroup.kill, CPU time, threaded subtrees */
        #define M "/sys/fs/cgroup/m"
        mkdir(M, 0755); mkdir(M "/a", 0755);
        int in = inotify_init1(IN_NONBLOCK); inotify_add_watch(in, M "/cgroup.events", IN_MODIFY);
        pid_t k = fork(); if (k == 0) { for (;;) pause(); }
        char n[32], path[64], st[64]; snprintf(n, sizeof n, "%d\n", (int) k); snprintf(path, sizeof path, "/proc/%d/cgroup", (int) k); snprintf(st, sizeof st, "/proc/%d/stat", (int) k);
        ok("move a child", put(M "/a/cgroup.procs", n) == 0 && has(M "/a/cgroup.procs", n) && has(path, "0::/m/a"), errno);
        char ib[512]; ok("the parent is populated and its watcher hears it", has(M "/cgroup.events", "populated 1") && read(in, ib, sizeof ib) > 0, errno);
        errno = 0; ok("rmdir of a populated cgroup is EBUSY", rmdir(M "/a") < 0 && errno == EBUSY, errno);
        ok("cgroup.procs: no such process is ESRCH, junk is EINVAL", put(M "/cgroup.procs", "999999999") == ESRCH && put(M "/cgroup.procs", "x") == EINVAL, errno);
        int ws = 0;
        ok("freeze stops the process", put(M "/cgroup.freeze", "1") == 0 && waitpid(k, &ws, WUNTRACED) == k && WIFSTOPPED(ws), errno);
        ok("thaw continues it", put(M "/cgroup.freeze", "0") == 0 && waitpid(k, &ws, WCONTINUED) == k && WIFCONTINUED(ws), errno);
        pid_t g = fork(); if (g == 0) { put(M "/a/cgroup.procs", "0"); if (fork() == 0) for (;;) pause(); for (;;) pause(); }
        usleep(300000);
        ok("cgroup.kill kills the subtree", put(M "/cgroup.kill", "1") == 0 && waitpid(k, &ws, 0) == k && WIFSIGNALED(ws) && WTERMSIG(ws) == SIGKILL && waitpid(g, &ws, 0) == g && WIFSIGNALED(ws), errno);
        ok("then it is empty", has(M "/cgroup.events", "populated 0") && !has(M "/a/cgroup.procs", "\n"), errno);
        k = fork(); if (k == 0) { put(M "/a/cgroup.procs", "0"); volatile unsigned long x = 0; time_t t = time(NULL); while (time(NULL) - t < 2) x++; _exit(0); }
        waitpid(k, &ws, 0);
        ok("cpu.stat counts what an exited process used", !has(M "/cpu.stat", "usage_usec 0\n"), errno);
        mkdir(M "/a/t", 0755);
        ok("threaded: type and the thread root", put(M "/a/t/cgroup.type", "threaded") == 0 && has(M "/a/t/cgroup.type", "threaded") && has(M "/a/cgroup.type", "domain threaded"), errno);
        mkdir(M "/a/t/u", 0755);
        ok("a child of a threaded cgroup is domain invalid", has(M "/a/t/u/cgroup.type", "domain invalid") && put(M "/a/t/u/cgroup.procs", "0") == EOPNOTSUPP, errno);
        ok("cgroup.kill of a threaded cgroup is EOPNOTSUPP", put(M "/a/t/cgroup.kill", "1") == EOPNOTSUPP, errno);
        ok("move a process and then one thread", put(M "/a/cgroup.procs", "0") == 0 && put(M "/a/t/cgroup.threads", "0") == 0 && has("/proc/thread-self/cgroup", "0::/m/a/t"), errno);
        ok("back to the root and remove", put("/sys/fs/cgroup/cgroup.procs", "0") == 0 && rmdir(M "/a/t/u") == 0 && rmdir(M "/a/t") == 0 && rmdir(M "/a") == 0 && rmdir(M) == 0, errno);
    }
    return 0;
}
