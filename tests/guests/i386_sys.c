#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <sys/times.h>
#include <sys/sysinfo.h>
#include <sys/statvfs.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/inotify.h>
#include <sys/file.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <poll.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <sched.h>
#include <errno.h>
#include <stdlib.h>
int main() {
    int p[2]; pipe(p); fd_set rf; FD_ZERO(&rf); FD_SET(p[0], &rf); struct timeval tv = { 0, 50000 };
    printf("select empty %d\n", select(p[0] + 1, &rf, 0, 0, &tv)); write(p[1], "x", 1); FD_ZERO(&rf); FD_SET(p[0], &rf); tv.tv_sec = 1; printf("select ready %d set %d\n", select(p[0] + 1, &rf, 0, 0, &tv), FD_ISSET(p[0], &rf));
    struct timespec ts = { 0, 1000 }; FD_ZERO(&rf); FD_SET(p[0], &rf); printf("pselect %d\n", pselect(p[0] + 1, &rf, 0, 0, &ts, 0));
    struct pollfd pf = { p[0], POLLIN, 0 }; printf("poll %d ppoll %d\n", poll(&pf, 1, 100), ppoll(&pf, 1, &ts, 0));
    int ep = epoll_create1(EPOLL_CLOEXEC); struct epoll_event ev = { EPOLLIN, { .u64 = 0x1122334455667788ULL } }; printf("epoll_ctl %d\n", epoll_ctl(ep, EPOLL_CTL_ADD, p[0], &ev));
    struct epoll_event out[4]; int n = epoll_wait(ep, out, 4, 100); printf("epoll_wait %d ev %x data %llx\n", n, out[0].events, (unsigned long long)out[0].data.u64);
    n = epoll_pwait(ep, out, 4, 0, 0); printf("epoll_pwait %d\n", n);
    pid_t c = fork(); if (!c) { volatile long x = 0; for (long i = 0; i < 2000000; i++) x += i; _exit(5); }
    int st; struct rusage ru; pid_t w = wait4(c, &st, 0, &ru); printf("wait4 %d exit %d utime ok %d\n", w == c, WEXITSTATUS(st), ru.ru_utime.tv_sec >= 0);
    c = fork(); if (!c) _exit(9); siginfo_t si; memset(&si, 0, sizeof si); printf("waitid %d code %d status %d sig %d\n", waitid(P_PID, c, &si, WEXITED), si.si_code, si.si_status, si.si_signo);
    char *m = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); strcpy(m, "remap"); printf("mmap low %d\n", (unsigned long)m < 0xffffffffUL);
    char *m2 = mremap(m, 4096, 1 << 20, MREMAP_MAYMOVE); printf("mremap grow ok %d keep %s\n", m2 != MAP_FAILED, m2); m2[(1 << 20) - 1] = 1;
    char *m3 = mremap(m2, 1 << 20, 8192, 0); printf("mremap shrink %d same %d\n", m3 != MAP_FAILED, m3 == m2);
    char *blk = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); mmap(blk + 4096, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    char *m4 = mremap(blk, 4096, 65536, MREMAP_MAYMOVE); printf("mremap forced move %d low %d\n", m4 != MAP_FAILED, (unsigned long)m4 < 0xffffffffUL);
    struct tms t; printf("times %d\n", times(&t) != (clock_t)-1); struct sysinfo si2; printf("sysinfo %d ram>0 %d unit %u\n", sysinfo(&si2), si2.totalram > 0, si2.mem_unit >= 1);
    struct statvfs sv; printf("statvfs %d bsize>0 %d\n", statvfs("/", &sv), sv.f_bsize > 0); struct rusage r2; printf("getrusage %d\n", getrusage(RUSAGE_SELF, &r2));
    int efd = eventfd(3, 0); uint64_t v; read(efd, &v, 8); printf("eventfd %llu\n", (unsigned long long)v);
    int tfd = timerfd_create(CLOCK_MONOTONIC, 0); struct itimerspec its = { { 0, 0 }, { 0, 20000000 } }; timerfd_settime(tfd, 0, &its, 0); read(tfd, &v, 8); printf("timerfd %llu\n", (unsigned long long)v);
    struct itimerspec cur; printf("timerfd_gettime %d\n", timerfd_gettime(tfd, &cur));
    int in = inotify_init1(0); printf("inotify %d\n", in >= 0);
    char tmp[] = "/tmp/i386sysXXXXXX"; int fd = mkstemp(tmp); write(fd, "0123456789", 10); struct flock fl = { F_WRLCK, SEEK_SET, 2, 4, 0 }; printf("fcntl setlk %d\n", fcntl(fd, F_SETLK, &fl));
    struct flock g = { F_WRLCK, SEEK_SET, 0, 0, 0 }; printf("getlk %d type %d\n", fcntl(fd, F_GETLK, &g), g.l_type); printf("flock %d\n", flock(fd, LOCK_EX));
    int o = open(tmp, O_RDONLY); int o2 = open("/dev/null", O_WRONLY); off_t off = 2; printf("sendfile %zd off %ld\n", sendfile(o2, o, &off, 5), (long)off);
    struct iovec iv[2]; char b1[3], b2[4]; iv[0].iov_base = b1; iv[0].iov_len = 3; iv[1].iov_base = b2; iv[1].iov_len = 4; printf("preadv %zd %.3s%.4s\n", preadv(o, iv, 2, 1), b1, b2);
    printf("fallocate %d\n", posix_fallocate(fd, 0, 4096)); printf("fadvise %d\n", posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL));
    struct timespec tt[2] = { { 100, 0 }, { 200, 0 } }; printf("utimensat %d\n", utimensat(AT_FDCWD, tmp, tt, 0)); struct stat sb; stat(tmp, &sb); printf("mtime %ld\n", (long)sb.st_mtime);
    DIR *d = opendir("/tmp"); printf("readdir %d\n", readdir(d) != 0); closedir(d); unlink(tmp);
    cpu_set_t cs; printf("affinity %d count>0 %d\n", sched_getaffinity(0, sizeof cs, &cs), CPU_COUNT(&cs) > 0);
    struct timespec rem; printf("clock_nanosleep %d\n", clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, &rem)); struct timespec res; printf("clock_getres %d\n", clock_getres(CLOCK_REALTIME, &res));
    struct rlimit rl; getrlimit(RLIMIT_NOFILE, &rl); printf("rlimit %d\n", rl.rlim_cur > 0); rl.rlim_cur = 100; printf("setrlimit %d\n", setrlimit(RLIMIT_NOFILE, &rl));
    printf("getpriority %d\n", getpriority(PRIO_PROCESS, 0) >= -20);
    return 0;
}
