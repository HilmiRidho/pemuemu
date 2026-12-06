/* tests/guests/ksys_guest.c - guest of tests/integration/ksys.sh: the calls pemu answers itself. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sched.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <sys/random.h>
#include <sys/wait.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d errno %d\n", __LINE__, errno); return 1; } } while (0)
#define ERR(x, e) CHECK((x) == -1 && errno == (e))
int main(void) {
    struct utsname u; CHECK(!uname(&u)); printf("uname %s %s %s %s\n", u.sysname, u.nodename, u.release, u.machine);
    ERR(syscall(SYS_uname, 8L), EFAULT);
    struct sysinfo si; CHECK(!sysinfo(&si)); printf("ram %lu MB\n", (unsigned long)(si.totalram * si.mem_unit >> 20));
    ERR(syscall(SYS_sysinfo, 8L), EFAULT);
    cpu_set_t s; CHECK(!sched_getaffinity(0, sizeof s, &s)); printf("cpus %d\n", CPU_COUNT(&s));
    ERR(syscall(SYS_sched_getaffinity, 0, 3, &s), EINVAL);
    ERR(syscall(SYS_sched_getaffinity, 0x7ffffff0, sizeof s, &s), ESRCH);
    CPU_ZERO(&s); CPU_SET(1, &s); CHECK(!sched_setaffinity(0, sizeof s, &s));
    unsigned c = 99; CHECK(!syscall(SYS_getcpu, &c, NULL, NULL)); printf("cpu %u\n", c);
    CPU_ZERO(&s); ERR(sched_setaffinity(0, sizeof s, &s), EINVAL);
    CHECK(sched_get_priority_max(SCHED_FIFO) == 99 && sched_get_priority_min(SCHED_RR) == 1 && sched_get_priority_max(SCHED_OTHER) == 0);
    ERR(sched_get_priority_max(1234), EINVAL);
    static unsigned char a[100000], b[100000];
    CHECK(getrandom(a, sizeof a, 0) == sizeof a); CHECK(getrandom(b, sizeof b, 0) == sizeof b); CHECK(memcmp(a, b, sizeof a));
    long bits = 0; for (size_t i = 0; i < sizeof a; i++) bits += __builtin_popcount(a[i]);
    CHECK(bits > 396000 && bits < 404000);
    ERR(syscall(SYS_getrandom, 8L, 16, 0), EFAULT); ERR(syscall(SYS_getrandom, a, 16, 8), EINVAL);
    int p[2]; CHECK(!pipe(p));
    pid_t k = fork(); CHECK(k >= 0);
    if (!k) { getrandom(a, 32, 0); write(p[1], a, 32); _exit(0); }
    CHECK(getrandom(a, 32, 0) == 32); CHECK(read(p[0], b, 32) == 32); CHECK(memcmp(a, b, 32)); waitpid(k, 0, 0);
    puts("ksys ok");
    return 0;
}
