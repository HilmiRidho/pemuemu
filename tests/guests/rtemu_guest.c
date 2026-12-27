/* virtual RT scheduling, mlockall, RLIMIT_NPROC and the PSI trigger (tests/integration/rtemu.sh) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { printf("line %d: errno %d\n", __LINE__, errno); return 1; } } while (0)
static void *thr(void *a) { return a; }
int main(void) {
    struct sched_param p = { 5 }, q = { 0 };
    CHECK(sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &p) == 0);
    CHECK(sched_getscheduler(0) == (SCHED_RR | SCHED_RESET_ON_FORK));
    CHECK(sched_getparam(0, &q) == 0 && q.sched_priority == 5);
    pid_t c = fork();
    if (!c) {                                   /* another user must not see this process as its own (rtkit checks the owner) */
        char own[32]; struct stat sb; snprintf(own, sizeof own, "/proc/%d", getppid());
        _exit(setresuid(101, 101, 101) != 0 || stat(own, &sb) != 0 || sb.st_uid != 0);
    }
    { int st0; CHECK(waitpid(c, &st0, 0) == c && WIFEXITED(st0) && !WEXITSTATUS(st0)); }
    c = fork();
    if (!c) _exit(sched_getscheduler(0) != SCHED_OTHER || sched_getscheduler(getppid()) != (SCHED_RR | SCHED_RESET_ON_FORK));
    int st; CHECK(waitpid(c, &st, 0) == c && WIFEXITED(st) && !WEXITSTATUS(st));
    p.sched_priority = 100; CHECK(sched_setscheduler(0, SCHED_FIFO, &p) == -1 && errno == EINVAL);
    p.sched_priority = 0; CHECK(sched_setscheduler(0, SCHED_OTHER, &p) == 0 && sched_getscheduler(0) == SCHED_OTHER);
    CHECK(setpriority(PRIO_PROCESS, 0, -11) == 0);
    errno = 0; CHECK(getpriority(PRIO_PROCESS, 0) == -11);
    CHECK(mlockall(MCL_CURRENT | MCL_FUTURE) == 0);
    struct rlimit rl = { 3, 3 }; pthread_t t;
    CHECK(setrlimit(RLIMIT_NPROC, &rl) == 0 && pthread_create(&t, 0, thr, 0) == 0 && pthread_join(t, 0) == 0);

    int fd = open("/proc/pressure/memory", O_RDWR | O_NONBLOCK); CHECK(fd >= 0);
    CHECK(write(fd, "some 0 1000000", 15) == -1 && errno == EINVAL);
    CHECK(write(fd, "some 2000000 1000000", 21) == -1 && errno == EINVAL);
    CHECK(write(fd, "some 70000 11000000", 20) == -1 && errno == EINVAL);
    CHECK(write(fd, "some 70000 1000000", 19) == 19);                  /* what low-memory-monitor writes */
    CHECK(write(fd, "some 70000 1000000", 19) == -1 && errno == EBUSY);
    int pp[2]; CHECK(pipe(pp) == 0);
    struct pollfd f[2] = { { fd, POLLPRI, 0 }, { pp[0], POLLIN, 0 } };
    int n = poll(f, 2, 1500);
    const char *a = getenv("PEMU_PSI_AVAIL");
    if (a && *a == '0') CHECK(n == 1 && (f[0].revents & POLLPRI) && !f[1].revents);
    else CHECK(n == 0);
    CHECK(f[0].fd == fd);
    CHECK(write(pp[1], "x", 1) == 1);
    CHECK(poll(f, 2, -1) >= 1 && (f[1].revents & POLLIN));
    /* the same trigger through epoll, as sd-event does */
    int ep = epoll_create1(0); CHECK(ep >= 0);
    struct epoll_event ev = { EPOLLPRI, { .u64 = 42 } }, got[4], pe = { EPOLLIN, { .u64 = 7 } };
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ev) == 0);
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ev) == -1 && errno == EEXIST);
    char ch; CHECK(read(pp[0], &ch, 1) == 1);
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, pp[0], &pe) == 0);
    usleep(1100000);                                            /* a new window */
    n = epoll_wait(ep, got, 4, 1500);
    if (a && *a == '0') CHECK(n == 1 && got[0].events == EPOLLPRI && got[0].data.u64 == 42);
    else CHECK(n == 0);
    CHECK(write(pp[1], "x", 1) == 1);
    n = epoll_wait(ep, got, 4, -1);
    CHECK(n >= 1);
    { int seen = 0; for (int i = 0; i < n; i++) seen |= got[i].data.u64 == 7; CHECK(seen); }
    CHECK(read(pp[0], &ch, 1) == 1);
    ev.events = EPOLLIN;                                        /* the kernel's DEFAULT_POLLMASK: always readable */
    CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, fd, &ev) == 0);
    CHECK(epoll_wait(ep, got, 4, 0) == 1 && got[0].events == EPOLLIN && got[0].data.u64 == 42);
    ev.events = EPOLLIN | EPOLLET;
    CHECK(epoll_ctl(ep, EPOLL_CTL_MOD, fd, &ev) == 0 && epoll_wait(ep, got, 4, 0) == 1);
    CHECK(epoll_wait(ep, got, 4, 200) == 0 || got[0].data.u64 == 42);
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, fd, 0) == 0 && epoll_wait(ep, got, 4, 0) == 0);
    CHECK(epoll_ctl(ep, EPOLL_CTL_DEL, fd, 0) == -1);
    /* added before the trigger is written: EPOLLERR | EPOLLPRI; closing the file takes it out of the set */
    int fd2 = open("/proc/pressure/memory", O_RDWR | O_NONBLOCK); CHECK(fd2 >= 0);
    ev.events = EPOLLPRI; CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, fd2, &ev) == 0);
    CHECK(epoll_wait(ep, got, 4, 0) == 1 && got[0].events == (EPOLLPRI | EPOLLERR));
    close(fd2); CHECK(epoll_wait(ep, got, 4, 0) == 0);

    /* last, as it changes the root: rtkit looks its clients up by PID below the new one */
    char path[64]; struct stat sb; snprintf(path, sizeof path, "//%d/stat", getpid());
    CHECK(chroot("/proc") == 0 && chdir("/") == 0);
    CHECK(stat(path, &sb) == 0);
    int sf = open(path, O_RDONLY); CHECK(sf >= 0);
    return 0;
}
